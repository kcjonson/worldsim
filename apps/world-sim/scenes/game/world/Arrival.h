#pragma once

#include <ecs/EntityID.h>
#include <ecs/figure/WornLooks.h>
#include <world/coordinates/WorldPoint.h>

#include <functional>
#include <span>
#include <string>
#include <vector>

namespace ecs {
	class World;
}

namespace world_sim {

	/// A colonist about to join the world: where they stand and what they are called.
	struct Arrival {
		world::WorldPoint point;
		std::string		  name;
	};

	/// Makes one arrival a colonist with nothing on, and rolls what they start in.
	using SpawnUndressed = std::function<ecs::EntityID(const Arrival& arrival, ecs::WornLooks& clothes)>;

	/// The arrivals as colonists in their starting clothes, in order. A colonist's looks are rolled from their entity id
	/// and every garment takes an id too, so everybody is spawned before anybody is dressed.
	std::vector<ecs::EntityID> spawnDressed(ecs::World& world, std::span<const Arrival> arrivals, const SpawnUndressed& spawn);

} // namespace world_sim
