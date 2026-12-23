#pragma once

// CraftingGoalSystem - Creates Craft goals from crafting stations
//
// This system scans all crafting stations with WorkQueues and creates GoalTasks
// for stations with pending work. It's the primary goal generator for Craft tasks.
//
// Design:
// - Runs periodically (not every frame), and for one station at the update after a craft there ends
// - One goal per crafting station with pending work
// - Goal specifies the recipe to craft and station location
// - Colonists query goals to find crafting work

#include "../EntityID.h"
#include "../ISystem.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ecs {

	class ColonySupply;

	/// System that creates Craft goals from crafting stations with WorkQueues
	/// Priority: 56 (runs after StorageGoalSystem, before AIDecision)
	class CraftingGoalSystem : public ISystem {
	  public:
		/// Update crafting goals
		/// @param deltaTime Time since last frame (seconds)
		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 56; }
		[[nodiscard]] const char* name() const override { return "CraftingGoal"; }

		/// A craft at `station` ended: its goals are brought up to date at the next update, before anyone decides, so the
		/// next craft of its order is on offer to whoever made the last. The rest wait for the poll, which keeps its frame.
		void craftEnded(EntityID station) { craftedStations.push_back(station); }

		/// Get count of crafting goals at the last poll
		[[nodiscard]] size_t getActiveGoalCount() const { return activeGoalCount; }

	  private:
		/// Bring `station`'s craft goal and those that supply it up to date; whether it has any.
		bool keepStationGoals(EntityID station, ColonySupply& supply);

		std::vector<EntityID> craftedStations;

		// Throttle updates (not needed every frame)
		uint32_t				 frameCounter = 0;
		static constexpr uint32_t updateFrameInterval = 60; // Update every 60 frames

		// Statistics
		size_t activeGoalCount = 0;
	};

} // namespace ecs
