#pragma once

// What holds a chunk (docs/technical/world-coordinates.md section 9): the kinds of holder, a mover's two ranges, and the
// block of chunks a range round a point reaches.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace world {

class WorldGrid;

/// Who holds a chunk. The nav mesh grows only under a Mover's hold; View is the camera's.
enum class HoldKind : uint8_t { Mover, Building, Furniture, Crate, Site, View };

inline constexpr std::size_t kHoldKindCount = 6;
static_assert(kHoldKindCount == static_cast<std::size_t>(HoldKind::View) + 1, "one count per kind, View last");

/// A mover takes a chunk inside its near range and gives it back outside its far range, so a mover pacing a border
/// regenerates nothing. The floors keep the placement data read for remembered targets: no mover holds less.
inline constexpr float kMoverNearFloorMeters = 128.0F;
inline constexpr float kMoverFarFloorMeters = 256.0F;

/// The metres a mover of range R takes (the larger of the floor and R) and keeps (the larger of the floor and 2R), so
/// far is never below near.
[[nodiscard]] inline float moverNearRange(float rangeMeters) { return std::max(kMoverNearFloorMeters, rangeMeters); }
[[nodiscard]] inline float moverFarRange(float rangeMeters) { return std::max(kMoverFarFloorMeters, 2.0F * rangeMeters); }

/// A block of chunks around a centre chunk, in steps from it, inclusive; empty when a first step is past its last.
struct ChunkSpan {
	ChunkCoordinate center;
	int32_t			firstColumnStep = 0;
	int32_t			firstRowStep = 0;
	int32_t			lastColumnStep = -1;
	int32_t			lastRowStep = -1;

	bool operator==(const ChunkSpan&) const = default;
};

/// The chunks whose square overlaps the open square of half-side `range` around `point`. Open, so a point exactly
/// `range` from a border doesn't reach across it and a range of half a chunk reaches at most two chunks per axis.
[[nodiscard]] ChunkSpan chunksWithin(WorldPoint point, float range);

/// The span's chunks through the grid, row by row, which wraps the column and leaves out a chunk past the sheet's edge.
void appendSpan(const WorldGrid& grid, const ChunkSpan& span, std::vector<ChunkCoordinate>& out);

} // namespace world
