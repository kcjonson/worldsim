#pragma once

// Fixed points by id, bucketed in the active grid's cells (WorldGrid::cell), walked nearest first from any point, so a
// search over thousands of them stops at the first few that matter. Points don't move: one that does is erased at its
// old place and inserted at its new one.
//
// AgentSpatialHash is rebuilt every frame for movers and answers "who is within r"; assets::SpatialIndex is one chunk's
// placed entities in its own frame. This one is kept across frames, spans chunks, and walks in distance order, which
// lets a caller stop at the first point that can't matter.
//
// Points on a sheet other than the walk's own are never in a ring (cellsNear stays on its sheet), so they come only once
// every cell is read, after every point on its sheet. Nothing is marked on a polar cap yet, which has no chunks.

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecs {

	class PointIndex {
	  public:
		explicit PointIndex(world::CellSize cellSize);

		void insert(uint64_t id, world::WorldPoint point);
		/// Erase `id`, inserted at `point`; nothing when it isn't there.
		void erase(uint64_t id, world::WorldPoint point);
		/// Erase every point; a cell's storage stays while the last clear found a point in it.
		void clear();

		[[nodiscard]] std::size_t size() const { return count; }
		[[nodiscard]] bool		  empty() const { return count == 0; }
		/// The id of one of the points, whichever; none when empty.
		[[nodiscard]] std::optional<uint64_t> anyId() const;

		/// Calls `visit(id, meters)` for every point in order of its distance from `from` (metersApart), the lower id
		/// first between equal distances, until `visit` returns false. Rings of cells twice as wide each time are read
		/// round `from` until they hold more cells than the index does, or reach past a frame, and then every cell is.
		/// One walk at a time: `visit` may not start another, nor change the index.
		void nearestFirst(world::WorldPoint from, const std::function<bool(uint64_t id, float meters)>& visit) const;

		/// The same walk over the points of every index of `indexes` together, all of one cell size, no id in two of them.
		static void nearestFirst(
			std::span<const PointIndex* const> indexes, world::WorldPoint from, const std::function<bool(uint64_t id, float meters)>& visit
		);

		/// Appends to `out` the id of every point within `meters` of `from` (metersApart), in no order. Reads only the cells
		/// the circle touches, or every cell when there are fewer of those, so points far off cost it nothing. One walk at a
		/// time, as nearestFirst: neither may run while the other is under way.
		void within(world::WorldPoint from, float meters, std::vector<uint64_t>& out) const;

	  private:
		struct Entry {
			uint64_t		  id = 0;
			world::WorldPoint point;
		};
		struct Found {
			float	 meters = 0.0F;
			uint64_t id = 0;
		};

		world::CellSize											cellSize;
		std::unordered_map<world::WorldCell, std::vector<Entry>> cells;
		std::size_t												count = 0;
		// A walk's own, kept so each walk reuses their storage.
		mutable std::unordered_set<world::WorldCell> readCells;
		mutable std::vector<Found>					 heap;
		// The cells a walk reads round its point, kept so each walk reuses their storage.
		mutable std::vector<world::WorldCell> ringCells;
	};

} // namespace ecs
