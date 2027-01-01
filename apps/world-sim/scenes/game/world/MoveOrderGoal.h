#pragma once

// Where a player's move order goes (player-visibility.md 3.7): as near the click as he can walk, and there he stops, with
// nothing said. A seen click goes where NavigationSystem::moveOrderPoint sends it (the click itself when he has a way
// there, else the nearest seen point he has a way to). An unseen one goes to the last point on the way there from the
// colonist that is seen and on the ground he is on (the edge of seen ground, or the near bank of water that cuts him off
// from it), or as near that as he can walk. With player visibility off, every click is a seen one.

#include <ecs/EntityID.h>

#include <world/coordinates/WorldPoint.h>

#include <optional>

namespace ecs {
	class World;
}

namespace world_sim {

	/// Nullopt when there is no such point, or for an unseen click none worth walking to: he is as near as he gets.
	[[nodiscard]] std::optional<world::WorldPoint> moveOrderGoal(ecs::World& world, ecs::EntityID colonist, world::WorldPoint clicked);

	/// The player's last move order, until the walk ends (one colonist is under his control at a time). The colonist walks to
	/// where moveOrderGoal sends him, and when he loses his way there (a door locked, a wall he comes to see), to where it
	/// sends him from where he is by then. The order ends where he stops: a way that opens later doesn't set him walking again.
	class MoveOrder {
	  public:
		/// Where he was sent: his own place when nothing is nearer, so an earlier walk ends. Nullopt when he can't be ordered.
		std::optional<world::WorldPoint> give(ecs::World& world, ecs::EntityID colonist, world::WorldPoint clickedAt);

		/// Where `give` would send him, with nothing given.
		[[nodiscard]] std::optional<world::WorldPoint> placeFor(ecs::World& world, ecs::EntityID colonist, world::WorldPoint clickedAt) const;

		/// Each frame, after the world's update.
		void follow(ecs::World& world);

	  private:
		// To stop where he is, without a place to go.
		std::optional<world::WorldPoint> send(ecs::World& world, ecs::EntityID colonist, std::optional<world::WorldPoint> to);

		ecs::EntityID	  walker = ecs::kInvalidEntity;
		world::WorldPoint clicked;
		world::WorldPoint goal; // where he was last sent
		bool			  isStopping = false; // sent to where he stood, which ends the order whatever comes of it
	};

} // namespace world_sim
