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

#include <cstdint>
#include <optional>
#include <vector>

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

	// The chunk so many east and south of the test origin's. One helper names every chunk a test wants, so a test says
	// nothing of how chunks are laid.
	constexpr ChunkCoordinate chunkAt(std::int32_t east, std::int32_t south) {
		return {Sheet::Main, east, south};
	}

	// The chunk so many east and south of `from`.
	inline ChunkCoordinate chunkFrom(ChunkCoordinate from, std::int32_t east, std::int32_t south) {
		return WorldGrid::active().neighbor(from, east, south).value();
	}

	// A chunk by the world's north end, or its south end, so many east of the test origin's.
	inline ChunkCoordinate chunkAtTheWorldsEnd(bool north, std::int32_t east) {
		const std::int32_t rows = WorldGrid::active().rowsEachWay();
		return chunkFrom(ChunkCoordinate(Sheet::Main, 0, north ? -rows : rows - 1), east, 0);
	}

	// The chunk halfway round the world from the test origin's.
	inline ChunkCoordinate chunkHalfwayRound() {
		return chunkFrom(chunkAt(0, 0), WorldGrid::active().columnsAround() / 2, 0);
	}

	// The north-west corner of a chunk, the test origin's by default.
	inline WorldPoint origin(ChunkCoordinate chunk = {}) {
		return WorldPoint::fromCorner(chunk);
	}

	// The test origin itself, for a constant made before any grid is installed.
	inline WorldPoint earthOrigin() {
		return WorldPoint::fromCorner(earthSheet(), chunkAt(0, 0));
	}

	// `center` and the chunks as far as so many east and west, and north and south, of it, north to south and each row
	// west to east; past the world's end there are none.
	inline std::vector<ChunkCoordinate> chunksAround(ChunkCoordinate center, std::int32_t eastAndWest, std::int32_t northAndSouth) {
		std::vector<ChunkCoordinate> chunks;
		for (std::int32_t south = -northAndSouth; south <= northAndSouth; ++south) {
			for (std::int32_t east = -eastAndWest; east <= eastAndWest; ++east) {
				if (const std::optional<ChunkCoordinate> chunk = WorldGrid::active().neighbor(center, east, south)) {
					chunks.push_back(*chunk);
				}
			}
		}
		return chunks;
	}

	inline std::vector<ChunkCoordinate> chunksAround(ChunkCoordinate center, std::int32_t reach) {
		return chunksAround(center, reach, reach);
	}

	struct TestPoints {
		WorldPoint origin;

		WorldPoint operator()(double eastMeters, double southMeters) const { return origin + glm::dvec2(eastMeters, southMeters); }
	};

} // namespace world::test
