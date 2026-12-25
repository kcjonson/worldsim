#pragma once

// TerrainPolygonQuery - point queries over one chunk's terrain polygons
// (docs/technical/organic-terrain/terrain-polygons-architecture.md D1, D3, D11,
// D12): how far a point is from water, the nearest point on the shore, whether a
// point is in water, and whether a tile is a point bar.
//
// It reads the chunk's unclipped `rings`. They cover the extended region (chunk
// plus apron), and every ring edge within the lattice cell next to a border is
// identical in both chunks read in one frame (D4, TerrainPolygonSeamsTest), so a
// chunk's own set answers for every point of the chunk and several meters past
// it without touching a neighbor.
//
// Points and tiles are in the frame of the set it reads (TerrainPolygons.h): for
// a chunk's stored set, millimetres from the chunk's north-west corner, so a
// world point comes in as Frame::atCorner(chunk).millimeters(point). The answers depend
// only on where the point is against the rings, never on how far either is from
// anywhere else.
//
// The shore is every ring edge but the synthetic (D4) and fordable-cut (D7)
// ones. Water is D9's classification with fordable channels included: even-odd
// over Waterline rings, union over Channel and Pond rings, synthetic edges
// counted (they close rings). Both use the edge index the builder stores with
// the polygons, so a query costs a few cells, not the whole ring set.

#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/TerrainPolygons.h"
#include "world/coordinates/WorldPoint.h"

#include <contour/ClipRing.h>
#include <core/Vec2i64.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace world {

class TerrainPolygonQuery {
  public:
	/// Index cell side: the pin lattice (TerrainPolygonBuilder::kPinLatticeMm).
	static constexpr int64_t kCellMm = 16000;
	static constexpr double kUnbounded = std::numeric_limits<double>::infinity();

	/// Bucket `rings` over `area` (the extended region they lie in).
	/// TerrainPolygonBuilder stores the result in ChunkTerrainPolygons::edgeIndex.
	[[nodiscard]] static TerrainEdgeIndex buildIndex(const std::vector<TerrainRing>& rings, const geometry::RectMm& area);

	explicit TerrainPolygonQuery(const ChunkTerrainPolygons& terrainPolygons)
		: polygons(terrainPolygons) {}

	/// Distance in mm from `point` to water: 0 in water, else to the nearest
	/// shore edge. Shore farther than `searchMm` is not looked for: a land point
	/// with none that close gets kUnbounded.
	[[nodiscard]] double distanceToWaterMm(const geometry::Vec2i64& point, double searchMm = kUnbounded) const;

	/// The point of the shore nearest `point`, rounded to the mm; nullopt when
	/// the rings have no shore edge. From a point in water it can land on a bank
	/// submerged in another water body (a channel running into a lake).
	[[nodiscard]] std::optional<geometry::Vec2i64> nearestShorePoint(const geometry::Vec2i64& point) const;

	/// Whether `point` is in water. Outside the indexed area it is not.
	[[nodiscard]] bool isInsideWater(const geometry::Vec2i64& point) const;

	/// Whether tile (tileX, tileY), in the set's frame, is a point bar (D12).
	[[nodiscard]] bool isPointBar(int64_t tileX, int64_t tileY) const { return polygons.barTiles.test(tileX, tileY); }

  private:
	const ChunkTerrainPolygons& polygons;
};

/// Whether `point` is in water by `chunk`'s stored rings, which are in the chunk's frame: Chunk::isInsideWater, and
/// placement's water veto on its worker, which holds the rings and not the chunk.
[[nodiscard]] bool isInsideWater(const TerrainPolygonQuery& stored, ChunkCoordinate chunk, WorldPoint point);

} // namespace world
