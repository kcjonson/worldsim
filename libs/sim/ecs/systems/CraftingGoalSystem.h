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
// - A recipe with a choice of material is held to one the colony has enough of to finish the unit
// - A station keeps nothing its next job doesn't take: a cancelled job's goods, or a material it gave up, go out
// - Colonists query goals to find crafting work

#include "../DropResourceCallback.h"
#include "../EntityID.h"
#include "../ISystem.h"

#include <ticks/Tick.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace assets {
	struct RecipeDef;
}

namespace ecs {

	class ColonySupply;
	class CraftMaterials;
	struct CraftingJob;

	/// System that creates Craft goals from crafting stations with WorkQueues
	/// Priority: 56 (runs after StorageGoalSystem, before AIDecision)
	class CraftingGoalSystem : public ISystem {
	  public:
		/// The updates from one pass over the stations to the next.
		static constexpr uint32_t updateFrameInterval = ticks::updatesFor(1.0);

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

		/// Goods a station put out on the ground, not yet known to any colonist.
		struct UnseenGoods {
			uint32_t		  item = 0;
			uint32_t		  quantity = 0;
			world::WorldPoint at;		   ///< the station's place, which they landed by
			double			  since = 0.0; ///< TimeSystem::simulationSeconds as they went out
		};
		/// What the stations put out within the last day that still lay there unseen at the last poll. It is no source for
		/// anybody: a station that has begun waits for it to be found (CraftMaterials::enoughOnceReached).
		[[nodiscard]] std::span<const UnseenGoods> unseenGoods() const { return unseen; }

		/// Lays what a station puts out by it. Unwired, a station keeps what it holds.
		void setDropResourceCallback(DropResourceCallback callback) { onDropResource = std::move(callback); }

	  private:
		/// Bring `station`'s craft goal and those that supply it up to date; whether it has any.
		bool keepStationGoals(EntityID station, ColonySupply& supply, CraftMaterials& materials);

		/// The unit in progress of `job` settles, stays settled, or lets go of its material, and the materials it may still
		/// settle on are named anew. It keeps one it has begun with (some of it here or on its way, or work done) while that can
		/// finish it, or could but for a way to the rest and no other will do, and one an order names always.
		void chooseMaterial(EntityID station, uint64_t craftGoalId, CraftingJob& job, const assets::RecipeDef& recipe, CraftMaterials& materials);

		/// What `station` holds that a unit of `recipe` (null for no job) made of `material` doesn't take goes into storage
		/// within reach or on the ground by it, less what somebody is on his way for by its id. The stations read after it
		/// count what it put out.
		void putOut(EntityID station, world::WorldPoint position, const assets::RecipeDef* recipe, uint32_t material, CraftMaterials& materials);

		/// Drops from `unseen` what a colonist has seen, what is gone, and what nobody came upon in a day.
		void checkUnseenGoods();

		DropResourceCallback	 onDropResource;
		std::vector<EntityID>	 craftedStations;
		std::vector<UnseenGoods> unseen;

		// Throttle updates (not needed every frame)
		uint32_t				 frameCounter = 0;

		// Statistics
		size_t activeGoalCount = 0;
	};

} // namespace ecs
