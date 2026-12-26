#pragma once

// Where a player's move order goes (player-visibility.md 3.7): the clicked point when it is seen, otherwise the last point on
// the way there from the colonist that is seen and that he has ground to, so the order is one order to one point: the edge of
// seen ground, or the near bank of water that cuts him off from it. With player visibility off, always the clicked point.

#include <ecs/EntityID.h>

#include <world/coordinates/WorldPoint.h>

#include <optional>

namespace ecs {
	class World;
}

namespace world_sim {

	/// Nullopt when the click is unseen and no such point is worth walking to: nothing is ordered.
	[[nodiscard]] std::optional<world::WorldPoint> moveOrderGoal(ecs::World& world, ecs::EntityID colonist, world::WorldPoint clicked);

	/// Follows the player's last move order until the walk ends, so he is told once when there is no way: at the order, or on
	/// the way when the colonist sees what shuts him out.
	class MoveOrderWatch {
	  public:
		void ordered(ecs::EntityID colonist) { walker = colonist; }

		/// True once an order: when a route for it came back as no known way. Asked each frame, after the world's update.
		[[nodiscard]] bool takeNoWay(ecs::World& world);

	  private:
		ecs::EntityID walker = ecs::kInvalidEntity;
	};

} // namespace world_sim
