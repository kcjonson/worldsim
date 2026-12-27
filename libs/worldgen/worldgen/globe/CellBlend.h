#pragma once

#include "worldgen/grid/SphereGrid.h"

#include <glm/vec3.hpp>

#include <array>

namespace worldgen::globe {

	struct CellShare {
		TileId cell = kInvalidTile;
		double share = 0.0;
	};

	// The three cells whose middles stand round a direction, a unit vector from the planet's centre, and how much each has
	// of it. The shares add up to 1 and are continuous everywhere: on a line between two middles the third cell has none.
	std::array<CellShare, 3> cellsAround(const SphereGrid& grid, const glm::dvec3& direction);

} // namespace worldgen::globe
