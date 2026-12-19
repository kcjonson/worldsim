#pragma once

// ChunkCoordinate: which chunk, on which sheet. Chunks are 512 m square, one tile a metre.

#include "world/coordinates/Sheet.h"

#include <core/Vec2i64.h>

#include <cstdint>
#include <functional>

namespace world {

/// Constants for chunk system
inline constexpr int32_t kChunkSize = 512;	// Tiles per chunk dimension
inline constexpr float kTileSize = 1.0F;	// Meters per tile
inline constexpr float kChunkWorldSize = static_cast<float>(kChunkSize) * kTileSize; // Meters per chunk dimension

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

/// A chunk on a sheet: its sheet, its column (east), and its row (north). It has no arithmetic of its own;
/// the chunks around one, and the distance between two, come from WorldGrid, which knows the wrap
/// (docs/technical/world-coordinates.md 2.5).
class ChunkCoordinate {
  public:
	constexpr ChunkCoordinate() = default;
	constexpr ChunkCoordinate(Sheet onSheet, int32_t chunkColumn, int32_t chunkRow)
		: sheetValue(onSheet), columnValue(chunkColumn), rowValue(chunkRow) {}

	[[nodiscard]] constexpr Sheet	sheet() const { return sheetValue; }
	[[nodiscard]] constexpr int32_t column() const { return columnValue; }
	[[nodiscard]] constexpr int32_t row() const { return rowValue; }

	constexpr bool operator==(const ChunkCoordinate&) const = default;

  private:
	Sheet	sheetValue = Sheet::Main;
	int32_t columnValue = 0;
	int32_t rowValue = 0;
};

/// The chunk's south-west corner in landing millimetres (the play frame, world-coordinates.md
/// 13): what TerrainPolygonBuilder::inChunkFrame takes off a built set, what a reader still in
/// the play frame takes off its point to read a chunk's stored set, and where nav's chunk
/// boxes start. Exact.
[[nodiscard]] inline geometry::Vec2i64 playFrameCornerMillimeters(ChunkCoordinate coord) {
	constexpr int64_t kChunkMm = static_cast<int64_t>(kChunkSize) * 1000;
	return {static_cast<int64_t>(coord.column()) * kChunkMm, static_cast<int64_t>(coord.row()) * kChunkMm};
}

}  // namespace world

// Hash specialization for std::unordered_map
namespace std {
template <>
struct hash<world::ChunkCoordinate> {
	size_t operator()(const world::ChunkCoordinate& coord) const noexcept {
		const uint64_t column = static_cast<uint32_t>(coord.column());
		const uint64_t row	  = static_cast<uint32_t>(coord.row());
		uint64_t	   mixed  = ((column << 32) | row) ^ (static_cast<uint64_t>(coord.sheet()) * 0x9e3779b97f4a7c15ULL);
		mixed				  = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9ULL;
		mixed				  = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebULL;
		return static_cast<size_t>(mixed ^ (mixed >> 31));
	}
};
}  // namespace std
