#include "../ActionSystem.h"

#include "../../FoodServices.h"
#include "../../InventoryMass.h"
#include "../../StoreOrDrop.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/Appearance.h"
#include "../../components/Inventory.h"
#include "../../components/Memory.h"
#include "../../components/Needs.h"
#include "../../components/Packaged.h"
#include "../../components/Task.h"
#include "../../components/Transform.h"

#include "assets/AssetRegistry.h"
#include "assets/ItemProperties.h"

#include <utils/Log.h>

#include <random>

namespace ecs {

	float ActionSystem::nutritionOf(const std::string& food) {
		const auto edible = assets::getEdibleItemInfo(food);
		return edible ? edible->nutrition : 0.3F;
	}

	void ActionSystem::startNeedAction(
		Task&				  task,
		Action&				  action,
		const Position&		  position,
		Memory&				  memory,
		const NeedsComponent& needs,
		Inventory&	  inventory
	) {
		auto& registry = assets::AssetRegistry::Get();

		// Handle FulfillNeed tasks
		switch (task.needToFulfill) {
			case NeedType::Hunger: {
				// Priority 1: food already held, the unit the eat's `<consume>` will use up.
				if (const std::string* food = heldEdibleUnit(inventory)) {
					const float nutrition = nutritionOf(*food);
					action = Action::Eat(actionEntries, registry.getDefNameId(*food), nutrition);
					LOG_DEBUG(
						Engine,
						"[Action] Creating Eat action for %s (nutrition %.2f, qty %u)",
						food->c_str(),
						nutrition,
						inventory.getQuantity(*food)
					);
				}

				// If we already created an eat action from inventory, we're done
				if (action.type == ActionType::Eat) {
					break;
				}

				// Priority 2: one meal from the storage box or loose pile the decision chose. The pickup or
				// withdraw puts it in the pack, the task ends, and the next decision eats it from there, as
				// after a harvest. The effect lifts only what is there and what fits; an emptied box or a
				// pile gone since it was seen lifts nothing, and the colonist decides again.
				if (task.needItemDefNameId != 0) {
					const std::string& food = registry.getDefName(task.needItemDefNameId);
					if (task.needSourceStorageId != 0) {
						const auto box = static_cast<EntityID>(task.needSourceStorageId);
						if (world->getComponent<Inventory>(box) == nullptr || world->hasComponent<Packaged>(box)) {
							LOG_DEBUG(Engine, "[Action] Food box %llu is gone or being moved", static_cast<unsigned long long>(task.needSourceStorageId));
							action.clear();
							break;
						}
						makeRoomToEat(*world, inventory, task, food, task.needQuantity, position.value, m_onDropResource);
						action = Action::Withdraw(actionEntries, food, task.needQuantity, task.needSourceStorageId, task.workTarget());
					} else {
						makeRoomToEat(*world, inventory, task, food, task.needQuantity, position.value, m_onDropResource);
						action = Action::Pickup(actionEntries, food, task.needQuantity, task.workTarget(), food);
					}
					LOG_DEBUG(Engine, "[Action] Taking %u x %s to eat", task.needQuantity, food.c_str());
					break;
				}

				// Priority 3: harvest the food source the decision chose (a bush to eat from, or to gather
				// food from), by its Memory key, so two sources at one spot can't swap places by memory's
				// hash order.
				if (const KnownWorldEntity* entity = memory.getWorldEntity(task.needSourceKey);
					entity != nullptr && registry.hasCapability(entity->defNameId, assets::CapabilityType::Harvestable)) {
					const auto& defName = registry.getDefName(entity->defNameId);
					const auto* def = registry.getDefinition(defName);
					if (def != nullptr && def->capabilities.harvestable.has_value() &&
						assets::isItemEdible(def->capabilities.harvestable->yieldDefName)) {
						const auto& harvestCap = def->capabilities.harvestable.value();

						// The decision passes over a regrowing bush, but one another colonist cut while this
						// one walked over still pays nothing at completion (takeFromSource).

						// An eater makes room for its meal as at a pile or box; a pack that could take none of
						// the yield would leave the bush standing ready and bring him back to it. Gathering
						// food sizes no meal and makes no room.
						if (task.needQuantity > 0) {
							makeRoomToEat(
								*world, inventory, task, harvestCap.yieldDefName, task.needQuantity, position.value, m_onDropResource
							);
						}

						// Calculate random yield within range using proper RNG
						uint32_t yield = harvestCap.amountMin;
						if (harvestCap.amountMax > harvestCap.amountMin) {
							std::uniform_int_distribution<uint32_t> yieldDist(harvestCap.amountMin, harvestCap.amountMax);
							yield = yieldDist(m_rng);
						}

						action = Action::Harvest(
							actionEntries,
							harvestCap.yieldDefName,
							yield,
							harvestCap.durability,
							entity->position,
							def->defName,
							harvestCap.destructive,
							harvestCap.regrowthTime
						);
						action.collectionEffect().dropAt = task.targetPosition;
						LOG_DEBUG(
							Engine,
							"[Action] Creating Harvest action for %s → %u x %s",
							def->defName.c_str(),
							yield,
							harvestCap.yieldDefName.c_str()
						);
					}
				}

				// If we created a harvest action, we're done
				if (action.type == ActionType::Harvest) {
					break;
				}

				// No food in inventory and no harvestable at target
				// This indicates a desync between AI decision and world state.
				// Possible causes: entity was harvested by another colonist, or memory is stale.
				LOG_WARNING(
					Engine,
					"[Action] Hunger action failed at (%.1f, %.1f) - no food in inventory and no "
					"harvestable food source at target. Colonist will re-evaluate next tick.",
					task.targetPosition.x,
					task.targetPosition.y
				);
				action.clear();
				break;
			}

			case NeedType::Thirst: {
				// Water tiles are inexhaustible - drinking fully restores thirst
				action = Action::Drink(actionEntries);
				break;
			}

			case NeedType::Energy: {
				// Check if at current position (ground fallback) or at a bed
				bool  isGroundFallback = (task.targetPosition == position.value);
				float quality = isGroundFallback ? actionEntries.groundSleepQuality : 1.0F;
				action = Action::Sleep(actionEntries, quality);
				break;
			}

			case NeedType::Bladder:
			case NeedType::Digestion: {
				// Smart Toilet: check both bladder and digestion needs
				// If both need attention, handle both efficiently
				bool needsPee = needs.bladder().needsAttention();
				bool needsPoop = needs.digestion().needsAttention();

				// Honor the committed task even if need value fluctuated above threshold.
				// The colonist traveled to this location for a reason; complete the action.
				// Also opportunistically handle the other need if it also needs attention.
				if (task.needToFulfill == NeedType::Bladder) {
					needsPee = true; // Always do what we came for
				}
				if (task.needToFulfill == NeedType::Digestion) {
					needsPoop = true; // Always do what we came for
				}

				action = Action::Toilet(actionEntries, position.value, needsPee, needsPoop);
				break;
			}

			case NeedType::Count:
				// Invalid need type - shouldn't happen
				LOG_ERROR(Engine, "[Action] Invalid need type in task: %d", static_cast<int>(task.needToFulfill));
				break;
		}
	}

	const std::string* ActionSystem::heldEdibleUnit(const Inventory& inventory) {
		for (const std::string& food : assets::AssetRegistry::Get().edibleItemNames()) {
			if (inventory.hasItem(food)) {
				return &food;
			}
		}
		return nullptr;
	}

	bool ActionSystem::applyConsume(const ConsumeRow& row, Action& action, Inventory& inventory) {
		const std::string* unit = heldEdibleUnit(inventory);
		if (unit == nullptr) {
			LOG_WARNING(Engine, "[Action] Failed to consume: no %s unit held", assets::capabilityName(row.capability));
			return false;
		}
		const uint32_t removed = inventory.removeItem(*unit, row.count);
		action.context.consumedDefNameId = assets::AssetRegistry::Get().getDefNameId(*unit);
		action.context.nutrition = nutritionOf(*unit);
		LOG_INFO(Engine, "[Action] Consumed %u x %s from inventory", removed, unit->c_str());
		return true;
	}

	bool ActionSystem::applySpawn(const SpawnRow& row, glm::vec2 standing, Inventory& inventory) {
		auto&		registry = assets::AssetRegistry::Get();
		const auto* def = registry.getDefinition(row.def);
		const char* name = def != nullptr ? def->label.c_str() : row.def.c_str();
		if (row.intoHands) {
			giveItemToColonist(inventory, registry, row.def, 1, [&](const std::string& defName, uint32_t quantity) {
				storeOrDrop(*world, defName, quantity, standing, m_onDropResource);
			});
			LOG_INFO(Engine, "[Action] Spawned %s into the hands", name);
			return true;
		}
		auto spawned = world->createEntity();
		world->addComponent<Position>(spawned, Position{standing});
		world->addComponent<Rotation>(spawned, Rotation{0.0F});
		world->addComponent<Appearance>(spawned, Appearance{row.def, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		LOG_INFO(Engine, "[Action] Spawned %s at (%.1f, %.1f)", name, standing.x, standing.y);
		return true;
	}

} // namespace ecs
