#pragma once

// The player's orders to a colonist he drives: take control, release control, and walk. Each touches what the simulation
// is doing, so one given in a pause is held, shown at once (ecs::shownAsControlled, the walk's place), and carried out just
// before the first update after it. Taking control and letting go again in one pause so costs the colonist nothing.
// While the game runs they are carried out at once.

#include "MoveOrderGoal.h"

#include <ecs/EntityID.h>
#include <ecs/systems/AIDecisionSystem.h>

#include <world/coordinates/WorldPoint.h>

#include <optional>
#include <vector>

namespace ecs {
	class World;
}

namespace world_sim {

	class HeldOrders {
	  public:
		/// `walks` carries out the walks, and has to outlast this.
		explicit HeldOrders(MoveOrder& walks)
			: walks(walks) {}

		/// Refused for a colonist in an episode, held or not. Back on one whose release is held, he keeps the walk he had
		/// before the pause.
		[[nodiscard]] ecs::AIDecisionSystem::OrderRefusal control(ecs::World& world, ecs::EntityID colonist);
		/// A walk held for him goes with it.
		void release(ecs::World& world, ecs::EntityID colonist);
		/// In place of any walk held for him. Where he will go (MoveOrder); nullopt when he can't be ordered.
		std::optional<world::WorldPoint> walk(ecs::World& world, ecs::EntityID colonist, world::WorldPoint clicked);

		/// Carries out what is held, in the order given: each frame the game runs, before the world's update. Returns those
		/// control was held for and who now refuse it, an episode having begun in the pause.
		[[nodiscard]] std::vector<ecs::EntityID> give(ecs::World& world);

		[[nodiscard]] bool holdsWalk(ecs::EntityID colonist) const;

	  private:
		enum class Kind { Control, Release, Walk };
		struct Order {
			Kind			  kind;
			ecs::EntityID	  colonist;
			world::WorldPoint clicked; // of a walk
		};

		/// An order given after the pause and before the next update still comes after those held.
		[[nodiscard]] bool holds(const ecs::World& world) const;
		/// Whether there was one.
		bool drop(Kind kind, ecs::EntityID colonist);

		MoveOrder&		   walks;
		std::vector<Order> orders;
	};

} // namespace world_sim
