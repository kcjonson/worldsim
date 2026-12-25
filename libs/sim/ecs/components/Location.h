#pragma once

#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

namespace ecs {

	/// Where an entity is (docs/technical/world-coordinates.md section 5).
	/// Written only by ecs::setPosition.
	struct Location {
		world::WorldPoint point;
		/// What the last step came to beyond `point`, at most half a nanometre each way, for the next step to begin with.
		/// Physics alone keeps it: a position set is where the entity is, with nothing left over.
		glm::dvec2 remainderMillimeters{0.0};
	};

} // namespace ecs
