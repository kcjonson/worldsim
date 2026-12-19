#pragma once

#include <world/coordinates/WorldPoint.h>

namespace ecs {

	/// Where an entity is (docs/technical/world-coordinates.md section 5).
	/// Written only by ecs::setPosition, together with the Position.
	struct Location {
		world::WorldPoint point;
	};

} // namespace ecs
