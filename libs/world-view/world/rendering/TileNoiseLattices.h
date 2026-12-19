#pragma once

// The tile pass's noise lattices as the CPU hands them to tile.frag, one chunk at a time
// (docs/technical/world-coordinates.md sections 7 and 8). For each lattice the shader reads,
// the chunk's south-west corner is a cell and how far into it, worked in 64-bit integers from
// the sheet; the shader steps in floats inside the chunk from there, so no noise reads a large
// float and a lattice that closes round a wrapping sheet hashes its columns round it.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldGrid.h"

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace worldview {

	/// land.glsl's warp lattices, fine then low (WorldGrid::lattice of each nominal size). On a
	/// sheet that wraps, a cell east to west is the nearest size that closes round it, which need
	/// not be whole meters, so the remainder is a float on a number under a cell.
	struct LandWarpOrigin {
		glm::ivec4 cell{0};			///< fine (x, y) and low (z, w): the cell the chunk's corner is in
		glm::vec4  remainder{0.0F}; ///< meters from that cell's corner to the chunk's
		glm::ivec2 cellsAround{0};	///< fine, low: cells round a wrapping sheet, 0 where it doesn't wrap
	};

	[[nodiscard]] LandWarpOrigin
	landWarpOrigin(const world::WorldGrid& grid, world::ChunkCoordinate chunk, std::int32_t fineWavelengthM, std::int32_t lowWavelengthM);

	/// The warp lattices' cells, the same for every chunk of a sheet: fine (x, y) then low (z, w),
	/// east then north: each cell's meters, those rounded to whole meters and the excess over
	/// them (the shader takes the whole meters in integers), and world::landWarpInverse's
	/// inverses, the floats the CPU scales by.
	struct LandWarpCells {
		glm::vec4  meters{0.0F};
		glm::ivec4 whole{0};
		glm::vec4  excess{0.0F};
		glm::vec4  inverse{0.0F};
	};

	[[nodiscard]] LandWarpCells landWarpCells(const world::WorldGrid& grid, std::int32_t fineWavelengthM, std::int32_t lowWavelengthM);

	/// land.glsl's hex lattice of ground tile variants: 128 columns and 148 rows a chunk, each
	/// row skewed half a column, so a chunk's first cell id is (128 cx - 74 cy, 148 cy).
	inline constexpr std::int32_t kGroundHexColumns = 128;
	inline constexpr std::int32_t kGroundHexRows = 148;

	struct GroundHexOrigin {
		glm::ivec2	 cell{0};		   ///< the chunk's first hex cell id, its column taken round the sheet
		std::int32_t columnsAround = 0; ///< hex columns round a wrapping sheet, 0 where it doesn't wrap
	};

	[[nodiscard]] GroundHexOrigin groundHexOrigin(const world::WorldGrid& grid, world::ChunkCoordinate chunk);

	/// water.glsl's fractal noises, each on its own lattice. The order is the shader's.
	enum class WaterNoise : std::uint8_t { Wobble, Along, Streak, Patch, Shimmer, Foam };
	inline constexpr std::size_t					   kWaterNoiseCount = 6;
	inline constexpr std::array<std::int32_t, 6>	   kWaterNoiseOctaves = {3, 2, 2, 3, 2, 2};
	inline constexpr std::array<std::int32_t, 6>	   kWaterNoiseFirstOctave = {0, 3, 5, 7, 10, 12};
	inline constexpr std::size_t					   kWaterNoiseOctaveCount = 14;
	/// Each doubled octave turns by (4, 3) / 5, so three of them close round a wrapping sheet
	/// only on a multiple of 25 cells.
	inline constexpr std::int32_t kWaterNoiseClosing = 25;

	/// What decides the water noises' lattices: each one's cell in meters and its drift, in
	/// cells a second along the sheet's east and north.
	struct WaterNoiseLook {
		std::array<float, kWaterNoiseCount>		wavelengthM{};
		std::array<glm::vec2, kWaterNoiseCount> driftCellsPerSecond{};
	};

	struct WaterNoiseOrigins {
		/// Each octave: (x, y) the cell the chunk's corner is in, drift included; (z, w) the
		/// step in cells that goes once round a wrapping sheet, (0, 0) where it doesn't wrap.
		std::array<glm::ivec4, kWaterNoiseOctaveCount> cell{};
		/// How far into that cell, each axis in [0, 1].
		std::array<glm::vec2, kWaterNoiseOctaveCount> fraction{};
		/// Each noise's cells a meter, east and north.
		std::array<glm::vec2, kWaterNoiseCount> cellsPerMeter{};
	};

	[[nodiscard]] WaterNoiseOrigins
	waterNoiseOrigins(const world::WorldGrid& grid, world::ChunkCoordinate chunk, const WaterNoiseLook& look, double seconds);

	/// The quarter-meter cell a groundcover instance picks its variant from, its column taken
	/// round the sheet: the chunk and the instance's meters from the chunk's corner.
	struct GroundcoverCell {
		std::int64_t column = 0;
		std::int64_t row = 0;
	};

	[[nodiscard]] GroundcoverCell groundcoverVariantCell(const world::WorldGrid& grid, world::ChunkCoordinate chunk, glm::vec2 metersInChunk);

} // namespace worldview
