#pragma once

// ChunkCoordinate: which chunk, on which sheet. Chunks are 512 m square, one tile a metre.

#include "world/coordinates/Sheet.h"

#include <worldgen/sampling/ChunkSize.h>

#include <compare>
#include <cstdint>
#include <functional>
#include <string>

namespace world {

/// Constants for chunk system
inline constexpr int32_t kChunkSize = worldgen::kChunkMeters;	// Tiles per chunk dimension, one a metre
inline constexpr float kTileSize = 1.0F;	// Meters per tile
inline constexpr float kChunkWorldSize = static_cast<float>(kChunkSize) * kTileSize; // Meters per chunk dimension
inline constexpr std::int64_t kChunkMillimeters = std::int64_t{kChunkSize} * 1'000;	 // Millimetres per chunk dimension
inline constexpr std::int64_t kChunkMicrometers = kChunkMillimeters * 1'000;			 // Micrometres per chunk dimension

/// Apron width in tiles on every side of a chunk's own 512x512 square. The
/// terrain-polygon builder works over the chunk plus this apron so two adjacent
/// chunks compute identical geometry across their shared border (see
/// docs/technical/organic-terrain/terrain-polygons-architecture.md D4). A border
/// texel of the distance field reads ring edges up to 8 m out, and each of those
/// edges belongs to a resampled run that can span the whole 16 m pin-lattice cell
/// next to the border, so that cell must be free of the extended region's edge
/// effect (the blur, warp, and bilinear read reaching forced land outside): 16 m
/// plus at most 3.45 m (TerrainPolygonBuilder::kEdgeEffectDepthMm; ~2.5 m
/// measured), rounded up to a whole tile.
inline constexpr int32_t kApronTiles = 20;

/// The chunk's own tiles plus the apron on every side.
inline constexpr int32_t kExtendedSize = kChunkSize + 2 * kApronTiles;

/// The name of a chunk. Outside libs/world and the drawing it is only a name: compared, ordered, hashed, and printed as
/// its band and number. The chunks around one, and its ground, come from WorldGrid.
class ChunkCoordinate {
  public:
	constexpr ChunkCoordinate() = default;
	constexpr ChunkCoordinate(Sheet onSheet, int32_t chunkColumn, int32_t chunkRow)
		: sheetValue(onSheet), rowValue(chunkRow), columnValue(chunkColumn) {}

	[[nodiscard]] constexpr Sheet	sheet() const { return sheetValue; }
	[[nodiscard]] constexpr int32_t column() const { return columnValue; }
	[[nodiscard]] constexpr int32_t row() const { return rowValue; }

	/// The band the chunk lies in, 0 the first north of the equator and -1 the first south, and its number in the band,
	/// counted east from longitude 0: how a chunk is written for a person.
	[[nodiscard]] constexpr int32_t band() const { return -1 - rowValue; }
	[[nodiscard]] constexpr int32_t number() const { return columnValue; }

	/// The chunk as one number no other chunk has: what its random draws are keyed by.
	[[nodiscard]] constexpr uint64_t key() const {
		const uint64_t place = (static_cast<uint64_t>(static_cast<uint32_t>(columnValue)) << 32) | static_cast<uint32_t>(rowValue);
		return place ^ (static_cast<uint64_t>(sheetValue) * 0x9e3779b97f4a7c15ULL);
	}

	constexpr bool operator==(const ChunkCoordinate&) const = default;

	/// North to south, then west to east.
	constexpr std::strong_ordering operator<=>(const ChunkCoordinate&) const = default;

  private:
	Sheet	sheetValue = Sheet::Main;
	int32_t rowValue = 0;
	int32_t columnValue = 0;
};

/// "4603,3752": the chunk's band and number.
[[nodiscard]] inline std::string chunkText(ChunkCoordinate chunk) {
	return std::to_string(chunk.band()) + "," + std::to_string(chunk.number());
}

}  // namespace world

// Hash specialization for std::unordered_map
namespace std {
template <>
struct hash<world::ChunkCoordinate> {
	size_t operator()(const world::ChunkCoordinate& coord) const noexcept {
		uint64_t mixed = coord.key();
		mixed		   = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9ULL;
		mixed		   = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebULL;
		return static_cast<size_t>(mixed ^ (mixed >> 31));
	}
};
}  // namespace std
