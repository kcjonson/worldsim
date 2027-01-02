#include "BuildGoalSystem.h"

#include "../GoalTaskRegistry.h"
#include "../World.h"
#include "../components/Location.h"
#include "../components/Packaged.h"
#include "../components/Transform.h"
#include "ConstructionSystem.h"

#include <algorithm>

namespace ecs {

void BuildGoalSystem::update(float /*deltaTime*/) {
	if (world == nullptr) {
		return;
	}

	auto& registry = GoalTaskRegistry::Get();

	// Track existing goals to detect removed/completed packaged items
	// Using ownership: only track goals that BuildGoalSystem created
	packagesWithGoals.clear();
	for (const auto* goal : registry.getGoalsByOwner(GoalOwner::BuildGoalSystem)) {
		packagesWithGoals.insert(goal->destinationEntity);
	}

	activeGoalCount = 0;
	placed.clear();
	auto* construction = world->tryGetSystem<ConstructionSystem>();
	const auto letGo = [construction](EntityID crate) {
		if (construction != nullptr) {
			construction->dropPlacement(crate);
		}
	};

	// Query all entities with Packaged + Location
	for (auto [entity, packaged, position] : world->view<Packaged, Location>()) {
		// Another system's goal on the entity (a moved storage container's storage umbrella, which StorageGoalSystem
		// retires at its next poll) is not ours to remove or overwrite: wait for the destination to come free
		const auto* existingGoal = registry.getGoalByDestination(entity);
		if (existingGoal != nullptr && existingGoal->owner != GoalOwner::BuildGoalSystem) {
			continue;
		}

		// No target position - player hasn't placed it yet
		if (!packaged.targetPosition.has_value()) {
			if (existingGoal != nullptr) {
				const uint64_t goalId = existingGoal->id;
				letGo(entity);
				registry.removeGoal(goalId);
			}
			packagesWithGoals.erase(entity);
			continue;
		}

		packagesWithGoals.erase(entity);
		activeGoalCount++;
		// The goal follows the spot the player gave it, as the placing work reads it.
		if (existingGoal != nullptr) {
			if (existingGoal->destinationPosition != *packaged.targetPosition) {
				const world::WorldPoint spot = *packaged.targetPosition;
				registry.updateGoal(existingGoal->id, [spot](GoalTask& goal) { goal.destinationPosition = spot; });
				placed.push_back(entity);
			}
			continue;
		}

		GoalTask goal;
		goal.type = GoalType::PlacePackaged;
		goal.owner = GoalOwner::BuildGoalSystem;
		goal.destinationEntity = entity; // The packaged item entity
		goal.destinationPosition = *packaged.targetPosition;

		registry.createGoal(std::move(goal));
		placed.push_back(entity);
	}

	// Remove goals for packaged entities that no longer exist
	// (were placed successfully or removed from world)
	std::vector<EntityID> gone(packagesWithGoals.begin(), packagesWithGoals.end());
	std::ranges::sort(gone);
	for (const EntityID oldPackage : gone) {
		letGo(oldPackage);
		registry.removeGoalByDestination(oldPackage);
	}
	if (construction != nullptr && !placed.empty()) {
		construction->followPlacements(placed);
	}
}

} // namespace ecs
