#pragma once

// The one way an entity's position is written (docs/technical/world-coordinates.md section 13, step 2), and the
// distance the decisions and actions rank by.

#include "EntityID.h"

#include <world/coordinates/WorldPoint.h>

namespace ecs {

	class World;

	// Metres between two points, as the float the decisions and actions rank and compare by.
	[[nodiscard]] inline float metersApart(world::WorldPoint first, world::WorldPoint second) {
		return static_cast<float>(world::distanceMeters(first, second));
	}

	// Sets the entity's Location, adding it if the entity lacks one, and moves the chunks it holds with it (ChunkHolds).
	void setPosition(World& world, EntityID entity, world::WorldPoint point);

} // namespace ecs
