#pragma once

#include "../EntityID.h"
#include "../ISystem.h"

#include <cstddef>
#include <unordered_set>
#include <vector>

namespace ecs {

class World;

/// BuildGoalSystem keeps one PlacePackaged goal per Packaged entity the player has given a spot, which the
/// placing work entry is offered for (queries-and-chains.md, The other work). Every update, before the decision:
/// 1. Scans for Packaged entities with targetPosition (awaiting placement)
/// 2. Creates their PlacePackaged goals in GoalTaskRegistry, and moves a goal to the spot its thing was given since
/// 3. Removes goals when placement is complete or the target is cleared
/// 4. Has ConstructionSystem look over the spots just given, so that a goal whose spot is taken is Blocked before it is
///    offered (followPlacements)
///
/// So the work is offered at the decision the player's spot is first seen by, and taken back at the one it is
/// cancelled by.
///
/// It touches only goals it owns. A moved storage container's storage goal is StorageGoalSystem's to retire, and the
/// placement goal waits for the destination to come free.
///
/// Priority: 57 (after CraftingGoalSystem at 56)
class BuildGoalSystem : public ISystem {
  public:
	BuildGoalSystem() = default;

	void update(float deltaTime) override;

	[[nodiscard]] int priority() const override { return 57; }

	[[nodiscard]] const char* name() const override { return "BuildGoal"; }

	/// Debug: Get number of active placement goals
	[[nodiscard]] size_t getActiveGoalCount() const { return activeGoalCount; }

  private:
	size_t activeGoalCount = 0;
	/// The packaged things this system's goals name, kept between updates so its storage is reused.
	std::unordered_set<EntityID> packagesWithGoals;
	/// Those given a spot, or another, this update.
	std::vector<EntityID> placed;
};

} // namespace ecs
