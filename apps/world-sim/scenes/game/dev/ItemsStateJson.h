#pragma once

// The JSON of `/api/state?what=items`: every item that is its own thing (ecs::UniqueItem) with what it is made of, whose it
// is, and where it is, and what uniqueItemFaults says of them.

#include <ecs/EntityID.h>

#include <span>
#include <string>

namespace ecs {
	class World;
}

namespace world_sim {

	/// `onTheirWay` are the items in drops waiting for the end of the tick.
	std::string itemsStateJson(const ecs::World& world, std::span<const ecs::EntityID> onTheirWay);

} // namespace world_sim
