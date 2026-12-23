#include "CraftingGoalSystem.h"

#include "ColonySupply.h"
#include "PlacedItemSystem.h"

#include "../GoalTaskRegistry.h"
#include "../World.h"
#include "../WorkingStation.h"
#include "../components/Location.h"
#include "../components/Transform.h"
#include "../components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>

#include <unordered_set>
#include <vector>

namespace ecs {

	void CraftingGoalSystem::update(float /*deltaTime*/) {
		if (world == nullptr) {
			return;
		}

		// Throttle: only update every N frames
		frameCounter++;
		if (frameCounter < updateFrameInterval) {
			if (!craftedStations.empty()) {
				ColonySupply supply(*world);
				for (const EntityID station : craftedStations) {
					keepStationGoals(station, supply);
				}
				craftedStations.clear();
			}
			return;
		}
		frameCounter = 0;
		craftedStations.clear();

		auto& goalRegistry = GoalTaskRegistry::Get();

		// Track existing Craft goals to detect removed stations
		std::unordered_set<EntityID> stationsWithGoals;
		for (const auto* goal : goalRegistry.getGoalsByOwner(GoalOwner::CraftingGoalSystem)) {
			if (goal->type == GoalType::Craft) {
				stationsWithGoals.insert(goal->destinationEntity);
			}
		}

		activeGoalCount = 0;

		ColonySupply supply(*world);

		for ([[maybe_unused]] auto [station, workQueue, location] : world->view<WorkQueue, Location>()) {
			if (isWorkingStation(*world, station)) {
				activeGoalCount += keepStationGoals(station, supply) ? 1U : 0U;
				stationsWithGoals.erase(station);
			}
		}

		// Remove goals for stations that no longer exist, have no WorkQueue, or are in a crate
		for (EntityID oldStation : stationsWithGoals) {
			if (const auto* existingGoal = goalRegistry.getGoalByDestination(oldStation)) {
				goalRegistry.removeGoalWithChildren(existingGoal->id);
			}
		}
	}

	bool CraftingGoalSystem::keepStationGoals(EntityID station, ColonySupply& supply) {
		// One gone or crated since its craft ended is the poll's to clear up.
		const auto* queue = world->isAlive(station) && isWorkingStation(*world, station) ? world->getComponent<WorkQueue>(station) : nullptr;
		const auto* location = queue != nullptr ? world->getComponent<Location>(station) : nullptr;
		if (location == nullptr) {
			return false;
		}
		auto&			   goalRegistry = GoalTaskRegistry::Get();
		const auto*		   existingGoal = goalRegistry.getGoalByDestination(station);
		const CraftingJob* nextJob = queue->getNextJob();
		const auto*		   recipe = nextJob != nullptr ? assets::RecipeRegistry::Get().getRecipe(nextJob->recipeDefName) : nullptr;
		if (recipe == nullptr) {
			// No pending work, or an invalid recipe: no goal and no children.
			if (existingGoal != nullptr) {
				goalRegistry.removeGoalWithChildren(existingGoal->id);
			}
			return false;
		}

		uint64_t craftId = 0;
		if (existingGoal != nullptr) {
			craftId = existingGoal->id;
		} else {
			GoalTask craftGoal;
			craftGoal.type = GoalType::Craft;
			craftGoal.owner = GoalOwner::CraftingGoalSystem;
			craftGoal.destinationEntity = station;
			craftGoal.destinationPosition = location->point;
			craftGoal.status = GoalStatus::Blocked;
			craftId = goalRegistry.createGoal(std::move(craftGoal));
		}

		// Every input the station store still lacks is asked for, so the goals of a job gone by close with it. A
		// station with nowhere to stand (rotatable-placed-items 12) has its craft NowhereToStand, as its supply is, in
		// place of what its own state says, so nothing for it is offered; its bills stay on its WorkQueue, and the next
		// poll after room returns writes its own state again.
		std::vector<uint32_t> inputs;
		for (const auto& input : recipe->inputs) {
			if (const uint32_t inputId = assets::AssetRegistry::Get().getDefNameId(input.defName); inputId != 0) {
				inputs.push_back(inputId);
			}
		}
		const bool		 allStaged = supply.keepGoals(craftId, inputs);
		const GoalStatus craftStatus = nowhereToStand(*world, station) ? GoalStatus::NowhereToStand
									   : allStaged					   ? GoalStatus::Available
																	   : GoalStatus::Blocked;
		goalRegistry.updateGoal(craftId, [craftStatus](GoalTask& goal) { goal.status = craftStatus; });
		return true;
	}

} // namespace ecs
