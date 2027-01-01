#pragma once

// The colonists view's reading of where a colonist is going.

#include <ecs/EntityID.h>

#include <string>

namespace ecs {
	class World;
}

namespace world_sim {

	/// `,"movement":{"active","target","velocity","groundSpeedScale"}`, `target` null while it has no place; empty for a
	/// colonist with no movement target.
	std::string movementField(const ecs::World& world, ecs::EntityID colonist);

} // namespace world_sim
