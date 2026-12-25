#pragma once

// The seen area's feather (sight-softening.md 7.2): the fade inside the record and its pending shapes,
// drawn on their union's boundary and nowhere else. The record's part is kept in cells of
// kSeenFeatherCellMm, one set of uploaded meshes a cell, rebuilt where the record changed; near the
// pending shapes the record's edge and theirs are cut against each other on the CPU, exactly and in
// integers, a piece kept where the ground just off its outer side is seen by nothing else.
//
// The millimetres are sight's, which wrap with the sheet. A cell is keyed by its column in the first period, and
// is moved to the view's copy when it is drawn; the pending shapes and the changed boxes are read in the view's
// copy, so everything one frame cuts and draws is in one copy.

#include "CoverPieces.h"

#include <vision/SeenArea.h>

#include <core/Vec2i64.h>

#include <cedar/primitives/InstanceData.h>
#include <cedar/vector/Types.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace worldview {

	// The record feather's cells (sight-softening.md 9): smaller rebuilds less at an epoch and draws more meshes.
	constexpr std::int64_t kSeenFeatherCellMm = 32000;

	// What one cut did.
	struct SeenCutCounts {
		std::size_t shapes = 0;
		std::size_t shapeSides = 0;
		std::size_t recordEdges = 0;
		std::size_t kept = 0;
	};

	// The boundary of the union of the record and `shapes` near the shapes, as edges with seen ground on
	// the left: `recordEdges` (the record's edge there, seen ground on the left) and the shapes' sides,
	// each cut where it meets the others, a piece kept when the point just off its middle on its outer
	// side lies in no shape (for the record's pieces) or in neither the record (`inRecord`) nor another
	// shape (for a shape's). A point on a shape's side counts as in it. Each shape must be simple; either
	// winding is taken. With `region` boxes given, only the pieces meeting one are tested and kept: a cut
	// redone where its shapes changed, the pieces elsewhere being the last cut's.
	void cutSeenBoundary(
		std::span<const std::vector<geometry::Vec2i64>* const> shapes,
		std::span<const DirectedEdge>						   recordEdges,
		const std::function<bool(const geometry::Vec2i64&)>&   inRecord,
		std::span<const vision::SeenArea::Box>				   region,
		std::vector<DirectedEdge>&							   out,
		SeenCutCounts&										   counts
	);

	// The shape grown outward by `featherMm`, as polygons whose union it is to within a fan's chord: a
	// convex shape as one polygon, any other as its outline, a rectangle off each side, and a fan round
	// each convex corner. Measured from `anchor`, which is taken off the shape's corners before any of it is worked in
	// doubles.
	void appendGrownByFeather(
		const std::vector<geometry::Vec2i64>& shape, double featherMm, const geometry::Vec2i64& anchor, std::vector<std::vector<glm::dvec2>>& out
	);

	// The most record feather cells built in one frame; the rest keep drawing as they were, or wait.
	constexpr std::size_t kSeenFeatherCellBuildsPerFrame = 16;

	class SeenFeather {
	  public:
		// One cell's uploaded feather: its pieces in millimetres and their meshes in world meters, both less `anchor`,
		// the cell's corner, each vertex's value its alpha.
		struct Cell {
			std::vector<cedar::InstancedMeshHandle> meshes;
			std::vector<ValueTriangle>				   pieces;
			std::size_t								   edges = 0;
			geometry::Vec2i64						   anchor{0, 0};
			geometry::Vec2i64						   low{0, 0}; // the cell grown by the feather, which its pieces lie within a feather of
			geometry::Vec2i64						   high{0, 0};
			glm::dvec2								   drawnLow{0.0}; // the box of its pieces, less `anchor`
			glm::dvec2								   drawnHigh{0.0};
			bool									   built = false;
			bool									   stale = false; // the record changed near it since it was built
			std::uint64_t							   frame = 0;
		};
		// One cluster of pending shapes whose feathers can touch: its cut's pieces, their meshes, and the shapes grown
		// by the feather, where the cells give way to it, all less `anchor`.
		struct Cluster {
			geometry::Vec2i64							low{0, 0};
			geometry::Vec2i64							high{0, 0};
			geometry::Vec2i64							anchor{0, 0};
			std::vector<ValueTriangle>					pieces;
			std::vector<cedar::InstancedMeshHandle>	meshes;
			std::vector<std::vector<glm::dvec2>>		grown;
			std::vector<std::vector<geometry::Vec2i64>> cut;	  // its shapes as last cut
			std::vector<DirectedEdge>					boundary; // the cut's pieces of the union's boundary, sorted
			bool										built = false;
			std::uint64_t								frame = 0;
			std::vector<std::int64_t>					cutShifts; // how far each shape was moved to the view's copy for its cut
		};
		struct Counts {
			std::size_t	  cellsDrawn = 0;
			std::size_t	  cellsVisited = 0; // cells the seen ground in view reaches, looked at this frame
			std::size_t	  cellsRebuilt = 0;
			std::size_t	  cellsWaiting = 0;	  // cells due a build past this frame's budget
			std::size_t	  cellEdgesRead = 0;  // record edges read for the cells this frame
			std::size_t	  epochCellsLast = 0; // cells the last epoch rebuilt in view, and the edges they read
			std::size_t	  epochEdgesLast = 0;
			std::size_t	  changedBoxes = 0;
			std::size_t	  pendingShapes = 0;
			std::size_t	  clusters = 0;
			std::size_t	  clustersCut = 0; // pending cuts made this frame, the rest kept from earlier frames
			SeenCutCounts cut;			   // what this frame's cuts read and kept
			std::size_t	  pendingPieces = 0;
		};

		// The frame over the view from `viewLow` to `viewHigh` in millimetres: drains the record's changed
		// boxes (`changed`), marks the cells they reach stale and drops the cuts they reach, builds up to
		// kSeenFeatherCellBuildsPerFrame cells where the seen ground in view reaches (stale ones first,
		// drawing as they were until then), and cuts the pending shapes near the view. `seen` gives the
		// record's edge, its seen boxes, and its pending shapes.
		void update(
			const vision::SeenArea&				   seen,
			std::span<const vision::SeenArea::Box> changed,
			const geometry::Vec2i64&			   viewLow,
			const geometry::Vec2i64&			   viewHigh,
			std::int64_t						   featherMm
		);

		// The cells and clusters to draw this frame.
		[[nodiscard]] const std::vector<const Cell*>&	 cellsInView() const { return drawnCells; }
		[[nodiscard]] const std::vector<const Cluster*>& clustersInView() const { return drawnClusters; }
		[[nodiscard]] const Counts&						 counts() const { return frameCounts; }
		// The pending shapes in view, as the record handed them out this frame.
		[[nodiscard]] const std::vector<const std::vector<geometry::Vec2i64>*>& pendingInView() const { return pendingNear; }

	  private:
		void buildCell(const vision::SeenArea& seen, std::int64_t cellX, std::int64_t cellY, Cell& cell);
		// The cell at column `cellX` and row `cellY` of the view's copy.
		[[nodiscard]] std::pair<std::int64_t, std::int64_t> cellKey(std::int64_t cellX, std::int64_t cellY) const;

		std::int64_t										  feather = 0;
		std::int64_t										  periodMm = 0; // sight's, read each frame
		std::uint64_t										  frameNumber = 0;
		std::map<std::pair<std::int64_t, std::int64_t>, Cell> cells;
		std::unordered_map<std::uint64_t, Cluster>			  clusters;
		std::vector<const Cell*>							  drawnCells;
		std::vector<const Cluster*>							  drawnClusters;
		std::vector<const std::vector<geometry::Vec2i64>*>	  pendingNear;
		Counts												  frameCounts;
		// Reused each frame.
		std::vector<vision::SeenArea::Box>				   seenBoxes;
		std::vector<std::pair<std::int64_t, std::int64_t>> dueCells;
		std::vector<const std::vector<geometry::Vec2i64>*> pendingAll;
		std::vector<const std::vector<geometry::Vec2i64>*> pendingNearAsGiven; // pendingNear's shapes as the record holds them
		std::vector<std::int64_t>						   pendingShifts;	   // and how far each was moved to the view's copy
		std::vector<std::vector<geometry::Vec2i64>>		   movedShapes;		   // the shapes moved there
		std::vector<geometry::Vec2i64>					   lows;
		std::vector<geometry::Vec2i64>					   highs;
		std::vector<std::size_t>						   parents;
		std::vector<std::vector<std::size_t>>			   members;
		std::vector<DirectedEdge>						   edges;
		std::vector<const std::vector<geometry::Vec2i64>*> shapes;
		std::vector<vision::SeenArea::Box>				   region;
	};

} // namespace worldview
