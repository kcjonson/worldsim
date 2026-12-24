#pragma once

// Test helpers for world points (docs/technical/world-coordinates.md section 10).
// A fixture installs a grid for its length, then builds points in metres from a test
// origin so literals stay readable:
//
//     world::WorldGrid::Scope grid{world::test::smallWrappingSheet()};
//     const world::test::TestPoints at{world::test::origin()};
//     const world::WorldPoint wellhead = at(12.0, 8.0);

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"

#include <worldgen/data/PhysicalConstants.h>

#include <glm/vec2.hpp>

namespace world::test {

	inline constexpr std::int32_t kSmallSheetColumns = 256;
	inline constexpr std::int32_t kSmallSheetRows = 53;

	// The smallest wrapping sheet: 256 chunks around (131 km), with the rows a planet
	// of that width would have.
	inline WorldGrid smallWrappingSheet() {
		return WorldGrid::wrappingSheet(kSmallSheetColumns, kSmallSheetRows);
	}

	// The main sheet of an Earth-sized planet, the game's grid for a world of that radius.
	inline WorldGrid earthSheet() {
		return WorldGrid::planet(worldgen::kEarthRadiusMeters).value();
	}

	// The north-west corner of a chunk, on the main sheet by default.
	inline WorldPoint origin(ChunkCoordinate chunk = {}) {
		return WorldPoint(chunk, glm::dvec2(0.0));
	}

	struct TestPoints {
		WorldPoint origin;

		WorldPoint operator()(double eastMeters, double southMeters) const { return origin + glm::dvec2(eastMeters, southMeters); }
	};

} // namespace world::test
