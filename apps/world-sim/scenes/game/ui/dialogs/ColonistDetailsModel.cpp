#include "ColonistDetailsModel.h"

#include "scenes/game/ui/adapters/ColonistAdapter.h"
#include "scenes/game/ui/adapters/GlobalTaskAdapter.h"
#include "scenes/game/ui/models/GlobalTaskListModel.h"

#include <assets/AssetRegistry.h>
#include <assets/MoodConfig.h>
#include <assets/RecipeRegistry.h>
#include <cassert>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Task.h>
#include <ecs/components/Traits.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>

#include <ecs/InventoryMass.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	namespace {
		/// The label of the need a task serves: a FulfillNeed task's, or the first a need chain serves; none for any other.
		std::optional<std::string> servedNeedLabel(const ecs::World& world, ecs::EntityID colonist, const ecs::Task& task) {
			const auto* needs = world.getComponent<ecs::NeedsComponent>(colonist);
			if (needs == nullptr) {
				return std::nullopt;
			}
			if (task.type == ecs::TaskType::Chain && task.chain.needs != 0) {
				const auto slot = static_cast<std::size_t>(std::countr_zero(task.chain.needs));
				return slot < needs->all().size() ? std::optional<std::string>(needs->labelOf(slot)) : std::nullopt;
			}
			if (task.needToFulfill == ecs::NeedType::Count) {
				return std::nullopt;
			}
			const std::optional<std::size_t> slot = needs->slotOf(task.needToFulfill);
			return slot ? std::optional<std::string>(needs->labelOf(*slot)) : std::nullopt;
		}
	} // namespace

	ColonistDetailsModel::UpdateType ColonistDetailsModel::refresh(ecs::World& world, ecs::EntityID colonistId, float deltaTime) {
		// Check if colonist changed
		bool colonistChanged = (colonistId != currentColonistId);
		currentColonistId = colonistId;

		// Validate colonist exists
		const auto* colonist = world.getComponent<ecs::Colonist>(colonistId);
		if (colonist == nullptr) {
			valid = false;
			return colonistChanged ? UpdateType::Structure : UpdateType::None;
		}

		valid = true;

		// Extract all data
		extractBioData(world, colonistId);
		extractNeedsData(world, colonistId);
		extractSocialData();
		extractGearData(world, colonistId);
		extractMemoryData(world, colonistId);
		const bool tasksChanged = extractTasksData(world, colonistId, deltaTime, colonistChanged);

		// Gear signature: hands, belt, and pack contents. Catches quantity-only
		// changes (a growing armful) that a stack-count diff would miss.
		std::string gearSig;
		auto		appendSlot = [&gearSig](const std::optional<GearItem>& item) {
			   gearSig += item.has_value() ? item->name + ":" + std::to_string(item->quantity) : "-";
			   gearSig += "|";
		};
		appendSlot(gearData.leftHand);
		appendSlot(gearData.rightHand);
		appendSlot(gearData.belt[0]);
		appendSlot(gearData.belt[1]);
		for (const auto& item : gearData.items) {
			gearSig += item.name + ":" + std::to_string(item.quantity) + "|";
		}

		// Detect what changed
		if (colonistChanged) {
			// Save current values for next comparison
			prevNeeds = needsData.needs;
			prevMood = needsData.mood;
			prevMoodBreakdown = needsData.moodBreakdown;
			prevGearSig = std::move(gearSig);
			prevMemoryCount = memoryData.totalKnown;
			prevBioTask = bioData.currentTask;
			prevCurrentProgress = tasksData.currentProgress;
			return UpdateType::Structure;
		}

		// Check for value changes
		bool valuesChanged = needsData.needs.size() != prevNeeds.size();

		// Check needs
		for (size_t slot = 0; !valuesChanged && slot < needsData.needs.size(); ++slot) {
			valuesChanged = std::abs(needsData.needs[slot].value - prevNeeds[slot].value) > 0.1F;
		}

		// Check mood
		if (std::abs(needsData.mood - prevMood) > 0.5F) {
			valuesChanged = true;
		}

		if (needsData.moodBreakdown != prevMoodBreakdown) {
			valuesChanged = true;
		}

		// Check carried gear
		if (gearSig != prevGearSig) {
			valuesChanged = true;
		}

		// Check memory count
		if (memoryData.totalKnown != prevMemoryCount) {
			valuesChanged = true;
		}

		// Check the Known work rows
		if (tasksChanged) {
			valuesChanged = true;
		}

		// Check the rendered bio task line (driven by task type/state/navState + labels).
		// extractBioData ran above, so bioData.currentTask reflects this frame's task.
		if (bioData.currentTask != prevBioTask) {
			valuesChanged = true;
		}

		// Check the running action's progress so the "Currently" meter animates as it fills.
		if (std::abs(tasksData.currentProgress - prevCurrentProgress) > 0.01F) {
			valuesChanged = true;
		}

		// Update previous values
		prevNeeds = needsData.needs;
		prevMood = needsData.mood;
		prevMoodBreakdown = needsData.moodBreakdown;
		prevGearSig = std::move(gearSig);
		prevMemoryCount = memoryData.totalKnown;
		prevBioTask = bioData.currentTask;
		prevCurrentProgress = tasksData.currentProgress;

		return valuesChanged ? UpdateType::Values : UpdateType::None;
	}

	void ColonistDetailsModel::extractBioData(const ecs::World& world, ecs::EntityID colonistId) {
		const auto* colonist = world.getComponent<ecs::Colonist>(colonistId);
		if (colonist != nullptr) {
			bioData.name = colonist->name;
		} else {
			bioData.name = "Unknown";
		}

		// Placeholder data
		bioData.age = "--";
		bioData.traits.clear();
		if (const auto* colonistTraits = world.getComponent<ecs::Traits>(colonistId)) {
			for (const std::string& id : colonistTraits->ids) {
				const assets::TraitDef* trait = traits.find(id);
				assert(trait != nullptr && "Every colonist's traits are rolled from the registry the model is given");
				bioData.traits.push_back(trait->name);
			}
		}
		bioData.background = "No background";

		const auto* mood = world.getComponent<ecs::Mood>(colonistId);
		assert(mood != nullptr && "Every colonist is given a Mood at spawn");
		bioData.mood = mood->value;
		bioData.moodLabel = assets::MoodConfig::Get().bandFor(bioData.mood).name;

		// Get current task
		const auto*		   task = world.getComponent<ecs::Task>(colonistId);
		const std::string* order = task != nullptr ? world.getSystem<ecs::AIDecisionSystem>().orderLabelOf(*task) : nullptr;
		if (task != nullptr && task->isActive()) {
			// For moving tasks, prefer the nav-state vocabulary so the player understands
			// belief-driven navigation ("Re-routing", "Can't find a way") as intent, not bug.
			if (task->state == ecs::TaskState::Moving) {
				const bool briefWait = task->navState == ecs::NavState::AwaitingRoute && task->routeWaitTicks < ecs::Task::kFindingWayTicks;
				switch (briefWait ? ecs::NavState::Traveling : task->navState) {
					case ecs::NavState::AwaitingRoute:
						bioData.currentTask = "Finding a way";
						break;
					case ecs::NavState::Rerouting:
						bioData.currentTask = "Re-routing";
						break;
					case ecs::NavState::CantFindWayTo:
						bioData.currentTask = "Can't find a way to target";
						break;
					case ecs::NavState::AwaitingMesh:
						bioData.currentTask = "Waiting for the area to settle";
						break;
					case ecs::NavState::SearchingLKP:
						bioData.currentTask = "Searching for target";
						break;
					case ecs::NavState::LookingForWayIn:
						bioData.currentTask = "Looking for a way in";
						break;
					case ecs::NavState::Traveling:
					default: {
						// An order reads as the player gave it, on the way as at its spot.
						if (order != nullptr) {
							bioData.currentTask = *order;
							break;
						}
						// Build a destination label from the task type
						std::string dest;
						std::string wholeText;
						switch (task->type) {
							case ecs::TaskType::FulfillNeed:
								dest = servedNeedLabel(world, colonistId, *task).value_or("need");
								break;
							case ecs::TaskType::Craft:
								dest = "crafting station";
								break;
							case ecs::TaskType::Haul:
								dest = task->haulItemDefNameId == 0 ? "storage" : assets::AssetRegistry::Get().getDefName(task->haulItemDefNameId);
								break;
							case ecs::TaskType::Build:
								dest = "build site";
								break;
							case ecs::TaskType::Deconstruct:
								dest = "structure";
								break;
							case ecs::TaskType::PlacePackaged:
								dest = "placement";
								break;
							case ecs::TaskType::Harvest:
								dest = "resource";
								break;
							case ecs::TaskType::Chain:
								// A chain serving no need reads as the decision named it, as it does at its spot.
								if (const std::optional<std::string> need = servedNeedLabel(world, colonistId, *task)) {
									dest = *need;
								} else if (!task->reason.empty()) {
									wholeText = task->reason;
								} else {
									dest = "target";
								}
								break;
							default:
								dest = "target";
								break;
						}
						bioData.currentTask = wholeText.empty() ? "Going to " + dest : wholeText;
						break;
					}
				}
			} else {
				// Not moving (Pending/Arrived or non-nav tasks)
				switch (task->type) {
					case ecs::TaskType::FulfillNeed:
						bioData.currentTask = "Fulfilling " + servedNeedLabel(world, colonistId, *task).value_or("need");
						break;
					case ecs::TaskType::Craft:
						bioData.currentTask = "Crafting " + assets::RecipeRegistry::Get().labelOf(task->craftRecipeDefName);
						break;
					case ecs::TaskType::Haul:
						bioData.currentTask = "Hauling " + (task->haulItemDefNameId == 0 ? std::string("item") : assets::AssetRegistry::Get().labelOf(assets::AssetRegistry::Get().getDefName(task->haulItemDefNameId)));
						break;
					case ecs::TaskType::Build:
						bioData.currentTask = "Building";
						break;
					case ecs::TaskType::Deconstruct:
						bioData.currentTask = "Deconstructing";
						break;
					case ecs::TaskType::PlacePackaged:
						bioData.currentTask = "Placing item";
						break;
					case ecs::TaskType::Harvest:
						bioData.currentTask = "Harvesting";
						break;
					case ecs::TaskType::Wander:
						bioData.currentTask = "Wandering";
						break;
					case ecs::TaskType::Chain:
						// A need chain as a hand-written need reads, an order by its label; any other, the option it was
						// started from, as the decision named it.
						if (const std::optional<std::string> need = servedNeedLabel(world, colonistId, *task)) {
							bioData.currentTask = "Fulfilling " + *need;
						} else if (order != nullptr) {
							bioData.currentTask = *order;
						} else {
							bioData.currentTask = task->reason.empty() ? std::string(ecs::kRunningChainLabel) : task->reason;
						}
						break;
					default:
						bioData.currentTask = "Idle";
						break;
				}
			}
		} else {
			bioData.currentTask = "Idle";
		}
	}

	void ColonistDetailsModel::extractNeedsData(const ecs::World& world, ecs::EntityID colonistId) {
		const auto* needs = world.getComponent<ecs::NeedsComponent>(colonistId);
		assert(needs != nullptr && "every colonist is spawned with needs");
		const auto& decision = world.getSystem<ecs::AIDecisionSystem>();
		needsData.needs.clear();
		for (size_t slot = 0; slot < needs->all().size(); ++slot) {
			const ecs::Need& need = needs->at(slot);
			needsData.needs.push_back({
				.label = needs->labelOf(slot),
				.value = need.value,
				.needsAttention = need.needsAttention(),
				.isCritical = need.isCritical(),
				.actedOn = decision.actsOn(colonistId, slot),
			});
		}
		const auto* mood = world.getComponent<ecs::Mood>(colonistId);
		assert(mood != nullptr && "Every colonist is given a Mood at spawn");
		needsData.mood = mood->value;
		needsData.moodLabel = assets::MoodConfig::Get().bandFor(needsData.mood).name;
		needsData.moodBreakdown = moodBreakdown(
			world.getSystem<ecs::ThoughtSystem>().types(),
			world.getComponent<ecs::Thoughts>(colonistId),
			*needs,
			*mood,
			world.getSystem<ecs::TimeSystem>().simulationSeconds()
		);
	}

	void ColonistDetailsModel::extractSocialData() {
		// Placeholder - no social system yet
		socialData.placeholder = "Relationships not yet tracked";
	}

	void ColonistDetailsModel::extractGearData(const ecs::World& world, ecs::EntityID colonistId) {
		gearData = GearData{};

		const auto* inventory = world.getComponent<ecs::Inventory>(colonistId);
		if (inventory == nullptr) {
			return;
		}

		const auto& registry = assets::AssetRegistry::Get();
		auto		toItem = [&](const ecs::ItemStack& stack) {
			   std::string name = registry.labelOf(stack.defName);
			   const float kg = registry.getItemMassKg(stack.defName) * static_cast<float>(stack.quantity);
			   return GearItem{std::move(name), stack.quantity, kg};
		};

		// Hands: a two-hand item mirrors identically across both hands; collapse the
		// mirror so the UI shows one spanning slot and the mass counts once. The
		// registry check matters: two separate one-hand items of the same type (an
		// axe in each hand) also match by name but are NOT a mirrored armful.
		gearData.bothHands = inventory->leftHand.has_value() && inventory->rightHand.has_value() &&
							 inventory->leftHand->defName == inventory->rightHand->defName &&
							 ecs::itemIsTwoHand(registry, inventory->leftHand->defName);
		if (inventory->leftHand.has_value()) {
			gearData.leftHand = toItem(*inventory->leftHand);
		}
		if (inventory->rightHand.has_value() && !gearData.bothHands) {
			gearData.rightHand = toItem(*inventory->rightHand);
		}

		for (size_t i = 0; i < inventory->belt.size(); ++i) {
			if (inventory->belt[i].has_value()) {
				gearData.belt[i] = toItem(*inventory->belt[i]);
				gearData.beltKg += gearData.belt[i]->totalKg;
			}
		}

		for (const auto& stack : inventory->getAllItems()) {
			gearData.items.push_back(toItem(stack));
		}
		gearData.slotCount = inventory->getSlotCount();
		gearData.maxSlots = inventory->maxCapacity;

		// Cargo weight (tools excluded) vs the colonist's strength-derived capacity
		gearData.cargoKg = ecs::carriedCargoMassKg(*inventory, registry);
		gearData.capacityKg = inventory->carryCapacityKg;

		// Everything carried, tools included: hands (mirror counted once) + belt + pack
		gearData.totalKg = gearData.beltKg;
		if (gearData.leftHand.has_value()) {
			gearData.totalKg += gearData.leftHand->totalKg;
		}
		if (gearData.rightHand.has_value()) {
			gearData.totalKg += gearData.rightHand->totalKg;
		}
		for (const auto& item : gearData.items) {
			gearData.totalKg += item.totalKg;
		}
	}

	void ColonistDetailsModel::extractMemoryData(const ecs::World& world, ecs::EntityID colonistId) {
		memoryData.categories.clear();
		memoryData.totalKnown = 0;

		const auto* memory = world.getComponent<ecs::Memory>(colonistId);
		if (memory == nullptr) {
			memoryData.sightRadius = ecs::kDefaultSightRadius;
			return;
		}

		memoryData.sightRadius = memory->sightRadius;

		auto& assetRegistry = assets::AssetRegistry::Get();

		// Helper to build category from capability
		auto buildCategory = [&](const std::string& categoryName, assets::CapabilityType capability) {
			MemoryCategory category;
			category.name = categoryName;

			const auto& entityKeys = memory->getEntitiesWithCapability(capability);
			category.count = entityKeys.size();

			// Limit displayed entities to avoid performance issues
			constexpr size_t kMaxDisplayedEntities = 100;
			size_t			 displayed = 0;

			for (uint64_t key : entityKeys) {
				if (displayed >= kMaxDisplayedEntities) {
					break;
				}

				const auto* entity = memory->getWorldEntity(key);
				if (entity != nullptr) {
					MemoryEntity memEntity;
					memEntity.name = assetRegistry.getDefName(entity->defNameId);
					memEntity.x = entity->position.x;
					memEntity.y = entity->position.y;
					category.entities.push_back(memEntity);
					++displayed;
				}
			}

			return category;
		};

		// Build categories
		memoryData.categories.push_back(buildCategory("Food Sources", assets::CapabilityType::Edible));
		memoryData.categories.push_back(buildCategory("Water Sources", assets::CapabilityType::Drinkable));
		memoryData.categories.push_back(buildCategory("Resources", assets::CapabilityType::Harvestable));

		// Threats category - placeholder (no threat system yet)
		MemoryCategory threats;
		threats.name = "Threats";
		threats.count = 0;
		memoryData.categories.push_back(threats);

		// Movers seen, the latest sighting first, where each was then. A mover no longer alive is named by
		// its kind.
		std::vector<const ecs::KnownDynamicEntity*> sightings;
		sightings.reserve(memory->knownDynamicEntities.size());
		for (const auto& [entityId, knownEntity] : memory->knownDynamicEntities) {
			sightings.push_back(&knownEntity);
		}
		std::ranges::sort(sightings, [](const ecs::KnownDynamicEntity* left, const ecs::KnownDynamicEntity* right) {
			return left->lastSeenAt != right->lastSeenAt ? left->lastSeenAt > right->lastSeenAt : left->entityId < right->entityId;
		});
		MemoryCategory others;
		others.name = "Others Seen";
		others.count = sightings.size();
		for (const ecs::KnownDynamicEntity* sighting : sightings) {
			const auto*	 colonist = world.getComponent<ecs::Colonist>(sighting->entityId);
			MemoryEntity memEntity;
			memEntity.name = colonist != nullptr ? colonist->name : assetRegistry.getDefName(sighting->defNameId);
			memEntity.x = sighting->lastKnownPosition.x;
			memEntity.y = sighting->lastKnownPosition.y;
			others.entities.push_back(memEntity);
		}
		memoryData.categories.push_back(others);

		// Calculate total from category counts (not totalKnown() which includes entities with no capabilities)
		memoryData.totalKnown = 0;
		for (const auto& category : memoryData.categories) {
			memoryData.totalKnown += category.count;
		}
	}

	bool ColonistDetailsModel::extractTasksData(ecs::World& world, ecs::EntityID colonistId, float deltaTime, bool force) {
		// The "Currently" panel mirrors the bio task line (extractBioData ran first) and
		// adds the running action's progress for the meter.
		tasksData.currentTask = bioData.currentTask;
		tasksData.currentProgress = adapters::getColonistActivity(world, colonistId).progress;

		timeSinceTasksRefresh += deltaTime;
		if (!force && !tasksStale && timeSinceTasksRefresh < GlobalTaskListModel::kRefreshInterval) {
			return false;
		}
		timeSinceTasksRefresh = 0.0F;
		tasksStale = false;

		// Get colonist position for distance calculations
		glm::vec2	colonistPosition{0.0F, 0.0F};
		const auto* position = world.getComponent<ecs::Position>(colonistId);
		if (position != nullptr) {
			colonistPosition = position->value;
		}

		std::vector<adapters::GlobalTaskDisplayData> rows = adapters::getKnownTasks(world, claimIndex, colonistId, colonistPosition);
		adapters::sortTasksForDisplay(rows);
		const bool changed = !std::ranges::equal(rows, tasksData.tasks, [](const auto& now, const auto& before) {
			return now.id == before.id && now.status == before.status && now.statusDetail == before.statusDetail;
		});
		tasksData.tasks = std::move(rows);
		tasksData.totalCount = tasksData.tasks.size();
		return changed;
	}

} // namespace world_sim
