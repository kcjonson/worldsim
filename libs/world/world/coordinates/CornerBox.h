#pragma once

// A box on the ground as the placement indexes are asked for one: from its north-west corner, along the ways east and south
// are there.

#include "world/coordinates/WorldPoint.h"

#include <glm/vec2.hpp>

namespace world {

	struct CornerBox {
		WorldPoint low;
		glm::dvec2 size{0.0}; // metres
	};

	// The box that holds the whole ring, and a millimetre or two more. A ring laid in another frame stands turned here, so
	// every corner of it counts, not two opposite ones.
	[[nodiscard]] CornerBox boxRound(const PointRing& ring);

} // namespace world
