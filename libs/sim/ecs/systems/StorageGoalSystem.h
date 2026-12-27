#pragma once

// StorageGoalSystem - Creates Haul goals for storage containers
//
// This system scans all storage containers and creates GoalTasks for
// containers that want items. It's the primary goal generator for Haul tasks.
//
// Design:
// - Runs periodically (not every frame)
// - One umbrella goal per installed shared storage container with rules, full or not; none while it is packaged or somebody's
// - Touches only goals it owns: a packaged storage container's placement goal is BuildGoalSystem's
// - Goal specifies what items the storage accepts (from StorageConfiguration)
// - Colonists query goals and find fulfillment items in their Memory

#include "../EntityID.h"
#include "../ISystem.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class GoalTaskRegistry;
	struct ColonyHarvest;
	struct StorageConfiguration;

	/// System that creates Haul goals from storage containers
	/// Priority: 55 (runs after NeedsDecay, before AIDecision)
	class StorageGoalSystem : public ISystem {
	  public:
		/// Update storage goals
		/// @param deltaTime Time since last frame (seconds)
		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 55; }
		[[nodiscard]] const char* name() const override { return "StorageGoal"; }

		/// Get count of storage goals currently active
		[[nodiscard]] size_t getActiveGoalCount() const { return activeGoalCount; }

	  private:
		/// Emit/maintain stocking Harvest goals for a storage's specific-item rules whose minAmount
		/// exceeds the count already in the storage container, when a colonist knows a harvestable source. Each is
		/// a child of the storage's umbrella Haul goal. Each cut carries its yield in to fill
		/// the storage container to its configured minimum; lower priority than construction/craft work. `harvestThisPoll`
		/// is what the colony can cut, filled by the first storage container that asks.
		void reconcileStockingHarvests(
			GoalTaskRegistry& registry, const assets::AssetRegistry& assetRegistry, const StorageConfiguration& config, uint64_t umbrellaId,
			std::optional<ColonyHarvest>& harvestThisPoll
		);

		// Throttle updates (not needed every frame), but one given to somebody wants nothing from that moment
		uint64_t				 ownersSeen = 0;
		uint32_t				 frameCounter = 0;
		static constexpr uint32_t updateFrameInterval = 60; // Update every 60 frames

		// Statistics
		size_t activeGoalCount = 0;
	};

} // namespace ecs
