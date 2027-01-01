#pragma once

// StorageGoalSystem - Creates Haul goals for storage containers
//
// This system scans all storage containers and creates GoalTasks for
// containers that want items. It's the primary goal generator for Haul tasks.
//
// Design:
// - Runs periodically (not every frame)
// - One umbrella goal per installed storage container with rules, full or not; none while it is packaged. Somebody's own
//   accepts nothing by name, so the colony's goods stay out of it: only what its owner owns goes in, by its id
// - Lists the owned things that belong in another storage container (OwnedHaul), whoever hauls them
// - Touches only goals it owns: a packaged storage container's placement goal is BuildGoalSystem's
// - Goal specifies what items the storage accepts (from StorageConfiguration)
// - Colonists query goals and find fulfillment items in their Memory

#include "../EntityID.h"
#include "../ISystem.h"
#include "../UniqueItems.h"
#include "../WhereItGoes.h"

#include <ticks/Tick.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class GoalTaskRegistry;
	class World;
	struct ColonyHarvest;
	struct StorageConfiguration;

	/// A thing somebody owns that belongs in another storage container than where it is, and those it could go in, the best
	/// first (storageFor): whoever hauls it takes it to the first he can get to.
	struct OwnedHaul {
		EntityID				   item = kInvalidEntity;
		ItemWhere				   from;
		std::vector<StorageChoice> choices;
	};

	/// Whether the thing `haul` names is still somebody's, lies where the last poll found it, and isn't what its owner is
	/// putting on, taking off, or setting down for a moment.
	[[nodiscard]] bool isStillToHaul(const World& world, const OwnedHaul& haul);

	/// System that creates Haul goals from storage containers
	/// Priority: 55 (runs after NeedsDecay, before AIDecision)
	class StorageGoalSystem : public ISystem {
	  public:
		/// The updates from one pass over the containers to the next.
		static constexpr uint32_t updateFrameInterval = ticks::updatesFor(1.0);

		/// Update storage goals
		/// @param deltaTime Time since last frame (seconds)
		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 55; }
		[[nodiscard]] const char* name() const override { return "StorageGoal"; }

		/// Get count of storage goals currently active
		[[nodiscard]] size_t getActiveGoalCount() const { return activeGoalCount; }

		/// As of the last poll: the thing or its owner may have moved since.
		[[nodiscard]] std::span<const OwnedHaul> ownedHauls() const { return hauls; }

		/// How many owned things the last poll weighed against the storage containers: none that is already in its best.
		[[nodiscard]] size_t getThingsWeighed() const { return thingsWeighed; }

	  private:
		/// Emit/maintain stocking Harvest goals, children of the storage's umbrella Haul goal, for what a colonist knows a
		/// harvestable source of: each item short of its own minimum, and each a category short of its total could be filled
		/// with. One that waits on a tool is cut for a category only while nothing else of it can be. Each cut carries its
		/// yield in to fill the storage container to its minimum; lower priority than construction/craft work.
		/// `harvestThisPoll` is what the colony can cut, filled by the first storage container that asks.
		void reconcileStockingHarvests(
			GoalTaskRegistry& registry, const assets::AssetRegistry& assetRegistry, const StorageConfiguration& config, uint64_t umbrellaId,
			std::optional<ColonyHarvest>& harvestThisPoll
		);

		/// Keeps each storage container's MinimumsBeingMet: what is short enough to begin with, until its minimum is met.
		void noteMinimums();

		/// Lists in `hauls` each owned thing, loose or in a storage container, that belongs in another. What is on somebody, in
		/// a pack laid by, or named in a change of clothes stays where it is.
		void listOwnedHauls();

		std::vector<OwnedHaul> hauls;

		// Throttle updates (not needed every frame), but one given to somebody wants nothing from that moment
		uint64_t				 ownersSeen = 0;
		uint32_t				 frameCounter = 0;

		// Statistics
		size_t activeGoalCount = 0;
		size_t thingsWeighed = 0;
	};

} // namespace ecs
