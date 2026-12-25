#pragma once

// What holds a chunk (docs/technical/world-coordinates.md section 9): the block of chunks a range round a point
// reaches. HoldKind.h has the kinds of holder.

#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/HoldKind.h"
#include "world/coordinates/WorldPoint.h"

#include <cstdint>
#include <vector>

namespace world {

class WorldGrid;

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
