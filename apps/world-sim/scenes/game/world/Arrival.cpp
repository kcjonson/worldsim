#include "scenes/game/world/Arrival.h"

#include <ecs/Wearing.h>
#include <ecs/World.h>

#include <cstddef>

namespace world_sim {

	std::vector<ecs::EntityID> spawnDressed(ecs::World& world, std::span<const Arrival> arrivals, const SpawnUndressed& spawn) {
		std::vector<ecs::EntityID>	spawned;
		std::vector<ecs::WornLooks> clothes(arrivals.size());
		for (std::size_t i = 0; i < arrivals.size(); ++i) {
			spawned.push_back(spawn(arrivals[i], clothes[i]));
		}
		for (std::size_t i = 0; i < arrivals.size(); ++i) {
			ecs::dressIn(world, spawned[i], clothes[i]);
		}
		return spawned;
	}

} // namespace world_sim
