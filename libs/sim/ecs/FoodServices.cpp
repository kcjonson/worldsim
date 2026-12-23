#include "FoodServices.h"

#include "InventoryMass.h"
#include "StoreOrDrop.h"
#include "components/Inventory.h"
#include "components/Needs.h"
#include "components/Task.h"
#include "systems/ChainClaims.h"

#include "assets/AssetRegistry.h"

#include <cedar/utils/Log.h>

#include <cmath>
#include <cstddef>
#include <iterator>

namespace ecs {

	uint32_t mealUnits(const assets::AssetRegistry& registry, uint32_t item, float shortfall) {
		const auto* def = registry.getDefinitionById(item);
		const float restore = def != nullptr && def->itemProperties.has_value() && def->itemProperties->edible.has_value()
								  ? def->itemProperties->edible->nutrition * 100.0F
								  : 0.0F;
		return restore > 0.0F && shortfall > restore ? static_cast<uint32_t>(std::ceil(shortfall / restore)) : 1U;
	}

	float mealShortfall(const NeedsComponent& needs, uint8_t slot, float upTo) {
		return slot != kNoNeedSlot ? std::max(upTo - needs.at(slot).value, 0.0F) : 0.0F;
	}

	void makeRoomToEat(
		World&						world,
		Inventory&					inventory,
		const Task&					task,
		const std::string&			food,
		uint32_t					meal,
		world::WorldPoint			position,
		const DropResourceCallback& drop
	) {
		auto&		   registry = assets::AssetRegistry::Get();
		const uint32_t claimedItem = task.suspended ? task.suspended->itemDefNameId : 0U;
		const bool	   twoHandFood = ecs::itemIsTwoHand(registry, food);
		const float	   foodMassKg = registry.getItemMassKg(food);
		const auto*	   foodDef = registry.getDefinition(food);
		const uint32_t foodStackCap =
			foodDef != nullptr && foodDef->itemProperties.has_value() ? foodDef->itemProperties->stackSize : UINT32_MAX;

		const auto isTool = [&](const std::string& defName) {
			const auto* def = registry.getDefinition(defName);
			return def != nullptr && def->category == assets::ItemCategory::Tool;
		};
		// Tools are equipment and never go; food is not in the way of food.
		const auto mayGo = [&](const std::string& defName) {
			const auto* def = registry.getDefinition(defName);
			return def == nullptr || (!isTool(defName) && !def->isEdible());
		};
		// Goods a suspended record carries are under claims, and go only once nothing else is left.
		const auto underClaim = [&](const std::string& defName) {
			return claimedItem != 0 && registry.getDefNameId(defName) == claimedItem;
		};
		const auto putAway = [&](const std::string& defName, uint32_t quantity) {
			ecs::storeOrDrop(world, defName, quantity, position, drop);
			LOG_DEBUG(Engine, "[Action] Put away %u x %s to make room to eat", quantity, defName.c_str());
		};
		// The last pack stack that may go, under no claim first.
		const auto packStackToGo = [&]() -> std::optional<size_t> {
			for (const bool claimed : {false, true}) {
				for (size_t index = inventory.items.size(); index-- > 0;) {
					const ItemStack& stack = inventory.items[index];
					if (mayGo(stack.defName) && underClaim(stack.defName) == claimed) {
						return index;
					}
				}
			}
			return std::nullopt;
		};

		for (;;) {
			const float carriedKg = ecs::carriedCargoMassKg(inventory, registry);
			if (ecs::pickupUnitsThatFit(inventory, registry, food, carriedKg) >= meal) {
				return;
			}

			// A slot: a pack stack for one-hand food, or the hands another armful holds for a two-hand one.
			uint32_t slotRoom = 0;
			if (twoHandFood) {
				const std::optional<ItemStack>& held = inventory.leftHand.has_value() ? inventory.leftHand : inventory.rightHand;
				if (held.has_value() && held->defName != food && ecs::itemIsTwoHand(registry, held->defName)) {
					if (!mayGo(held->defName)) {
						return;
					}
					const ItemStack armful = *held;
					ecs::removeFromHands(inventory, armful.defName, armful.quantity);
					putAway(armful.defName, armful.quantity);
					continue;
				}
				const uint32_t heldFood = ecs::handHeldQuantity(inventory, food);
				slotRoom = heldFood < foodStackCap ? foodStackCap - heldFood : 0U;
			} else {
				slotRoom = inventory.addableCount(food);
				if (slotRoom < meal) {
					if (const auto index = packStackToGo()) {
						const ItemStack stack = inventory.items[*index];
						inventory.items.erase(inventory.items.begin() + static_cast<std::ptrdiff_t>(*index));
						putAway(stack.defName, stack.quantity);
						continue;
					}
					// Only tools hold the pack's slots: one moved to the belt or a free hand frees a slot
					// and keeps the tool. A tool a suspended record carries goes only when no other will do,
					// and then to a free hand and never the belt: carried goods are counted in the hands and the
					// pack, so there it would be lost to its record and pass for his own. With no hand free it is
					// set down, since eating comes before the delivery.
					const auto movable = [&](const ItemStack& stack) {
						return stack.quantity == 1 && isTool(stack.defName) && !ecs::itemIsTwoHand(registry, stack.defName);
					};
					auto tool = std::find_if(inventory.items.rbegin(), inventory.items.rend(), [&](const ItemStack& stack) {
						return movable(stack) && !underClaim(stack.defName);
					});
					if (tool == inventory.items.rend()) {
						tool = std::find_if(inventory.items.rbegin(), inventory.items.rend(), movable);
					}
					const bool handFree = inventory.freeHandCount() > 0;
					const bool goods =
						tool != inventory.items.rend() && underClaim(tool->defName) &&
						ecs::availableQuantity(inventory, tool->defName) <= cargoClaimed(task, claimedItem);
					if (tool != inventory.items.rend() && (inventory.beltHasFreeSlot() || handFree || goods)) {
						const std::string name = tool->defName;
						const bool		  toHand = handFree && (underClaim(name) || !inventory.beltHasFreeSlot());
						inventory.items.erase(std::next(tool).base());
						if (goods && !toHand) {
							putAway(name, 1);
						} else if (toHand || !inventory.stowToBelt(name)) {
							(inventory.rightHand.has_value() ? inventory.leftHand : inventory.rightHand) = ItemStack{name, 1};
						}
						continue;
					}
				}
			}

			// Weight: free what the meal (or what the slots let in) needs, and no more.
			const uint32_t target = std::min(meal, slotRoom);
			const uint32_t byWeight = ecs::massUnitsThatFit(inventory.carryCapacityKg - carriedKg, foodMassKg, UINT32_MAX);
			if (target == 0 || byWeight >= target) {
				return;
			}
			const float needKg = static_cast<float>(target) * foodMassKg - (inventory.carryCapacityKg - carriedKg);
			const auto	unitsFor = [&](const ItemStack& stack) {
				 const float mass = registry.getItemMassKg(stack.defName);
				 return std::min(stack.quantity, std::max(1U, static_cast<uint32_t>(std::ceil(needKg / mass))));
			};
			bool freed = false;
			for (const bool claimed : {false, true}) {
				for (size_t index = inventory.items.size(); !freed && index-- > 0;) {
					ItemStack& stack = inventory.items[index];
					if (!mayGo(stack.defName) || underClaim(stack.defName) != claimed || registry.getItemMassKg(stack.defName) <= 0.0F) {
						continue;
					}
					const std::string name = stack.defName;
					const uint32_t	  units = unitsFor(stack);
					stack.quantity -= units;
					if (stack.quantity == 0) {
						inventory.items.erase(inventory.items.begin() + static_cast<std::ptrdiff_t>(index));
					}
					putAway(name, units);
					freed = true;
				}
				for (std::optional<ItemStack>* hand : {&inventory.leftHand, &inventory.rightHand}) {
					if (freed || !hand->has_value() || !mayGo((*hand)->defName) || underClaim((*hand)->defName) != claimed ||
						registry.getItemMassKg((*hand)->defName) <= 0.0F) {
						continue;
					}
					const std::string name = (*hand)->defName;
					const uint32_t	  units = unitsFor(**hand);
					if (ecs::itemIsTwoHand(registry, name)) {
						ecs::removeFromHands(inventory, name, units); // keeps the two hands' mirror
					} else if (((*hand)->quantity -= units) == 0) {
						hand->reset();
					}
					putAway(name, units);
					freed = true;
				}
				if (freed) {
					break;
				}
			}
			if (!freed) {
				return;
			}
		}
	}

} // namespace ecs
