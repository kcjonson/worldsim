#pragma once

// SurfaceField - which land surface is painted at a point
// (docs/technical/organic-terrain/terrain-polygons-architecture.md D16). Each
// surface's tile indicator is softened by the D5 3x3 binomial with the thin-feature
// guard, bilinear over tile centers, and read through one world-space domain warp
// shared by every surface; surfaces paint low to high (D13) where their field passes
// 0.5. No boundary is drawn on the tile grid.
//
// The one evaluation of the field. shaders/includes/land.glsl is the same steps in
// the same order (SurfaceFieldGolden.test.cpp renders it and compares), and
// placement asks this, so what grows on a spot matches what is painted there.
//
// Positions are a whole sheet tile plus the offset inside it. The warp's noise reads
// each term's lattice from the grid (LandWarpLattices, docs/technical/world-coordinates.md
// section 8): its cell is found in integers from the tile and only the place inside
// it is a float, so the field holds its precision at any distance from the sheet's
// zero and closes round a sheet that wraps, whatever the cell size. The shader starts
// from each chunk's cell origin on those lattices and steps in floats inside it.

#include "world/chunk/Chunk.h"
#include "world/chunk/RenderTiles.h"
#include "world/chunk/SurfaceFieldParams.h"
#include "world/chunk/ThinFeatureGuard.h"
#include "world/coordinates/Lattice.h"
#include "world/coordinates/WorldGrid.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace world {

/// A tile's edge surface is the highest in the window this far around it.
inline constexpr int32_t kEdgeReachTiles = 2;
/// A tile is interior when every tile this far around it has its surface.
inline constexpr int32_t kInteriorReachTiles = 3;
/// And near-interior at this reach: a point there whose read stays within it, which
/// the low warp term and the fine term's amplitude bound (or the fine term's first
/// octave and what the others can add), sees only that surface (evaluateSurfaceField
/// skips the fine noise, or all but its first octave, and the block).
inline constexpr int32_t kNearInteriorReachTiles = 2;
/// How far inside that bound the tested point must be, meters: float rounding in
/// the full warp can't carry the read across it.
inline constexpr float kNearInteriorMarginM = 1.0e-3F;
/// A Water tile's bed is the nearest land tile at most this far away.
inline constexpr int32_t kBedReachTiles = 3;
/// A chunk's render tiles are a function of the final tile surfaces this far past
/// its square: the render apron, the interior reach around it, and a bed reach more.
inline constexpr int32_t kRenderSurfaceReachTiles = kRenderApronTiles + kInteriorReachTiles + kBedReachTiles;
/// Each warp component is clamped here. With the bilinear footprint and the blur
/// that is exactly kRenderApronTiles of reach from a point's own tile.
inline constexpr float kMaxLandWarpM = 1.5F;
static_assert(kRenderApronTiles == kInteriorReachTiles, "a point of the chunk square reads three tiles out");

/// A world position as a whole tile and the offset inside it, each in [0, 1).
struct TilePoint {
	int64_t x = 0;
	int64_t y = 0;
	float	fx = 0.0F;
	float	fy = 0.0F;
};

[[nodiscard]] TilePoint tilePointOf(double worldX, double worldY);

/// 1 / a warp lattice's cell size, the float the noise scales by. The shader is
/// handed this value, so both sides scale by the same float.
[[nodiscard]] float landWarpInverse(double cellMeters);

/// The warp's two lattices on a grid (WorldGrid::lattice of each nominal size), built
/// once for the evaluations that share them.
struct LandWarpLattices {
	Lattice fine;
	Lattice low;
};

[[nodiscard]] LandWarpLattices landWarpLattices(const WorldGrid& grid, const SurfaceFieldParams& params);

struct SurfaceFieldSample {
	Surface surface = Surface::Grass; ///< painted (never Water)
	float	field	= 1.0F;			  ///< the painted surface's field
	float	warpXM	= 0.0F;			  ///< the warp offset read at the point, meters
	float	warpYM	= 0.0F;
	/// The least change to any field value that could change `surface`: every
	/// present surface's distance from 0.5 and, where no field passes 0.5, the gap
	/// between the two largest. Two evaluations whose fields differ by rounding agree
	/// on the surface wherever this exceeds the difference.
	float margin = 0.5F;
};

/// The painted surface at `point`. `tiles` must hold every tile within
/// kRenderApronTiles of the point's own tile (a chunk's render tiles do, for any point
/// of its square). `point` is in sheet tiles of the grid `lattices` came from.
[[nodiscard]] SurfaceFieldSample
evaluateSurfaceField(const RenderTileView& tiles, TilePoint point, const SurfaceFieldParams& params, const LandWarpLattices& lattices);

/// The unwarped field of `surfaceId` at `at`: D5 blur and guard at the tile centers
/// around it, bilinear between them. Every tile within two of `at`'s tile must be in
/// `tiles`.
[[nodiscard]] float surfaceFieldValue(const RenderTileView& tiles, TilePoint at, uint8_t surfaceId, float thinFloor, float thinCeil);

/// Paint surfaces of a width x height window: each tile's surface, or for a Water
/// tile its bed, the surface of the nearest non-Water tile within kBedReachTiles (least
/// squared distance, then least world y, then least world x), Sand when there is
/// none. A function of the world around a tile alone, so every chunk agrees on it.
/// `surfaces` covers the window grown by kBedReachTiles on each side, row-major.
[[nodiscard]] std::vector<uint8_t> paintSurfaces(std::span<const uint8_t> surfaces, int32_t width, int32_t height);

/// Render tiles of a width x height window from the paint surfaces of the window
/// grown by kInteriorReachTiles on each side (row-major): the paint surface, the
/// highest surface within kEdgeReachTiles as the edge surface, and the interior and
/// near-interior bits.
[[nodiscard]] std::vector<TileRenderData> buildRenderTiles(std::span<const uint8_t> paint, int32_t width, int32_t height);

} // namespace world
