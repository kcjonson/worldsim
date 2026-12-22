#include "CraftingGoalSystem.h"

#include "ColonyHarvest.h"
#include "GoalSystemHelpers.h"
#include "PlacedItemSystem.h"

#include "../GoalTaskRegistry.h"
#include "../World.h"
#include "../WorkingStation.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Transform.h"
#include "../components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ecs {

	namespace {
		// Stable, non-zero identity for a recipe defName (used to detect recipe swaps).
		uint32_t recipeIdentity(const std::string& recipeDefName) {
			if (recipeDefName.empty()) {
				return 0;
			}
			auto h = std::hash<std::string>{}(recipeDefName);
			auto id = static_cast<uint32_t>(h ^ (h >> 32));
			return id == 0 ? 1U : id; // never collide with the "no recipe" sentinel
		}

		// Colony "availability" = the union of colony members' memories. Knowledge is per-colonist (no
		// god-view), but a craft goal is colony-level, so we resolve against what ANY colonist knows.
		// A goal created from this is still only fulfilled by a colonist that actually remembers the
		// source. Throttled and bounded by the (few) colonists and their capability-indexed memories.
		bool colonyKnowsStock(World* world, uint32_t itemDefNameId) {
			const auto carryable = static_cast<uint16_t>(1U << static_cast<size_t>(assets::CapabilityType::Carryable));
			for (auto [colonist, memory, member] : colonyMemories(*world)) {
				(void)colonist;
				for (const PlaceKey& key : memory.worldEntitiesOfDef(itemDefNameId)) {
					if ((memory.getWorldEntity(key)->capabilityMask & carryable) != 0) {
						return true;
					}
				}
			}
			return false;
		}

		GoalTask provisioningChild(GoalType type, const GoalTask& craft, uint32_t inputDefNameId, GoalStatus status) {
			GoalTask child;
			child.type = type;
			child.owner = GoalOwner::CraftingGoalSystem;
			child.destinationEntity = craft.destinationEntity;
			child.destinationPosition = craft.destinationPosition;
			child.acceptedDefNameIds = {inputDefNameId};
			child.parentGoalId = craft.id;
			child.status = status;
			child.yieldDefNameId = type == GoalType::Harvest ? inputDefNameId : 0U;
			return child;
		}
	} // namespace

	void CraftingGoalSystem::update(float /*deltaTime*/) {
		if (world == nullptr) {
			return;
		}

		// Throttle: only update every N frames
		frameCounter++;
		if (frameCounter < updateFrameInterval) {
			return;
		}
		frameCounter = 0;

		auto& goalRegistry = GoalTaskRegistry::Get();
		auto& assetRegistry = assets::AssetRegistry::Get();
		auto& recipeRegistry = assets::RecipeRegistry::Get();

		// Track existing Craft goals to detect removed stations
		std::unordered_set<EntityID> stationsWithGoals;
		for (const auto* goal : goalRegistry.getGoalsByOwner(GoalOwner::CraftingGoalSystem)) {
			if (goal->type == GoalType::Craft) {
				stationsWithGoals.insert(goal->destinationEntity);
			}
		}

		activeGoalCount = 0;

		// What the colony can cut, worked out at the first station with an input to provision.
		std::optional<ColonyHarvest> harvest;

		for (auto [entity, workQueue, location] : world->view<WorkQueue, Location>()) {
			const world::WorldPoint position = location.point;
			if (!isWorkingStation(*world, entity)) {
				continue;
			}
			const CraftingJob* nextJob = workQueue.getNextJob();
			const auto*		   recipe = nextJob != nullptr ? recipeRegistry.getRecipe(nextJob->recipeDefName) : nullptr;
			if (recipe == nullptr) {
				// No pending work, or an invalid recipe: no goal and no children.
				if (const auto* existingGoal = goalRegistry.getGoalByDestination(entity)) {
					goalRegistry.removeGoalWithChildren(existingGoal->id);
				}
				stationsWithGoals.erase(entity);
				continue;
			}

			const uint32_t recipeId = recipeIdentity(nextJob->recipeDefName);
			uint64_t	   craftId = 0;
			if (const auto* existingGoal = goalRegistry.getGoalByDestination(entity)) {
				craftId = existingGoal->id;
				if (existingGoal->recipeNameHash != recipeId) {
					// The next job is a different recipe: the old children provision the old inputs.
					std::vector<uint64_t> oldChildIds;
					for (const auto* child : goalRegistry.getChildGoals(craftId)) {
						oldChildIds.push_back(child->id);
					}
					for (uint64_t childId : oldChildIds) {
						goalRegistry.removeGoalWithChildren(childId);
					}
					goalRegistry.updateGoal(craftId, [&](GoalTask& goal) { goal.recipeNameHash = recipeId; });
				}
			} else {
				GoalTask craftGoal;
				craftGoal.type = GoalType::Craft;
				craftGoal.owner = GoalOwner::CraftingGoalSystem;
				craftGoal.destinationEntity = entity;
				craftGoal.destinationPosition = position;
				craftGoal.status = GoalStatus::Blocked;
				craftGoal.recipeNameHash = recipeId;
				craftId = goalRegistry.createGoal(std::move(craftGoal));
			}

			// Provisioning children per input the station store still lacks, re-resolved against what the
			// colony knows each poll: one per way of getting it. Known stock opens a fetch Haul, a known
			// harvestable a Harvest, both when both are known, so a regrowing bush never hides a known
			// pile; with neither, a Haul waits NoSource. A child only marks which source kind is open; how
			// much more to bring is the Craft root's remaining need net of in-flight, so an input is
			// provisioned unit after unit of a multi-unit job without rebuilding anything.
			// A station with nowhere to stand (rotatable-placed-items 12) has its craft and every child NowhereToStand in
			// place of what its own state says, so nothing for it is offered; its bills stay on its WorkQueue, and the
			// next poll after room returns writes its own state again.
			const bool noRoom = nowhereToStand(*world, entity);
			const auto statusOf = [noRoom](GoalStatus own) { return noRoom ? GoalStatus::NowhereToStand : own; };
			bool	   allStaged = true;
			for (const auto& input : recipe->inputs) {
				const uint32_t inputId = assetRegistry.getDefNameId(input.defName);
				if (inputId == 0) {
					continue;
				}
				const bool needed = goalRegistry.remainingNeed(*world, craftId, inputId, NeedBasis::Stock) > 0;
				allStaged = allStaged && !needed;
				const bool stockKnown = needed && colonyKnowsStock(world, inputId);
				if (needed && !harvest.has_value()) {
					harvest = collectColonyHarvest(*world, assetRegistry);
				}
				const bool		  harvestKnown = needed && harvest->knows(inputId);
				const std::string missingTool = harvestKnown ? harvest->missingToolFor(inputId) : std::string{};
				const auto keep = [&](GoalType type, bool wanted, GoalStatus own, const std::string& tool) {
					const GoalStatus status = statusOf(own);
					const GoalTask* child = nullptr;
					for (const auto* candidate : goalRegistry.getChildGoals(craftId)) {
						if (candidate->type == type && !candidate->acceptedDefNameIds.empty() && candidate->acceptedDefNameIds.front() == inputId) {
							child = candidate;
						}
					}
					if (!wanted) {
						if (child != nullptr) {
							goalRegistry.removeGoal(child->id);
						}
					} else if (child != nullptr) {
						goalRegistry.updateGoal(child->id, [&](GoalTask& goal) {
							goal.status = status;
							goal.missingTool = tool;
						});
					} else {
						GoalTask created = provisioningChild(type, *goalRegistry.getGoal(craftId), inputId, status);
						created.missingTool = tool;
						goalRegistry.createGoal(std::move(created));
					}
				};
				keep(GoalType::Haul, needed && (stockKnown || !harvestKnown), stockKnown ? GoalStatus::Available : GoalStatus::NoSource, {});
				keep(GoalType::Harvest, harvestKnown, GoalStatus::Available, missingTool);
			}

			const GoalStatus craftStatus = statusOf(allStaged ? GoalStatus::Available : GoalStatus::Blocked);
			goalRegistry.updateGoal(craftId, [craftStatus](GoalTask& goal) { goal.status = craftStatus; });
			stationsWithGoals.erase(entity);
			activeGoalCount++;
		}

		// Remove goals for stations that no longer exist, have no WorkQueue, or are in a crate
		for (EntityID oldStation : stationsWithGoals) {
			if (const auto* existingGoal = goalRegistry.getGoalByDestination(oldStation)) {
				goalRegistry.removeGoalWithChildren(existingGoal->id);
			}
		}
	}

} // namespace ecs
