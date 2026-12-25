#pragma once

// The seen area's feather (sight-softening.md 7.2): the fade inside the record and its pending shapes,
// drawn on their union's boundary and nowhere else. The record's part is kept in the seen ground's cells
// (geometry::globe::SeenCells), one set of uploaded meshes a cell, rebuilt where the record changed; near the
// pending shapes the record's edge and theirs are cut against each other on the CPU, exactly and in
// integers, a piece kept where the ground just off its outer side is seen by nothing else.
//
// Each cell, and each cluster of pending shapes, is worked and drawn in the millimetres of a frame of its own.

#include "CoverPieces.h"

#include <vision/globe/SeenArea.h>
#include <world/coordinates/Frame.h>

#include <core/Vec2i64.h>
#include <globe/SeenCells.h>
#include <globe/SeenGround.h>
#include <globe/SpaceGrid.h>
#include <polygon/Polygon.h>

#include <cedar/primitives/InstanceData.h>
#include <cedar/vector/Types.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace worldview {

	// A flat box in a cluster's millimetres.
	struct CutBox {
		geometry::Vec2i64 low{0, 0};
		geometry::Vec2i64 high{0, 0};
	};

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
		std::span<const CutBox>								   region,
		std::vector<DirectedEdge>&							   out,
		SeenCutCounts&										   counts
	);

	// The shape grown outward by `featherMm`, as polygons whose union it is to within a fan's chord: a
	// convex shape as one polygon, any other as its outline, a rectangle off each side, and a fan round
	// each convex corner.
	void appendGrownByFeather(const std::vector<geometry::Vec2i64>& shape, double featherMm, std::vector<std::vector<glm::dvec2>>& out);

	// The most record feather cells built in one frame; the rest keep drawing as they were, or wait.
	constexpr std::size_t kSeenFeatherCellBuildsPerFrame = 16;

	class SeenFeather {
	  public:
		// One cell's uploaded feather: its pieces in millimetres of the frame at its middle and their meshes in metres of it,
		// each vertex's value its alpha.
		struct Cell {
			world::Frame							frame;
			std::vector<cedar::InstancedMeshHandle> meshes;
			std::vector<ValueTriangle>				pieces;
			std::size_t								edges = 0;
			double									reachMm = 0.0; // how far its pieces go from its middle
			bool									built = false;
			bool									stale = false; // the record changed near it since it was built
			std::uint64_t							frameNumber = 0;
		};
		// One cluster of pending shapes whose feathers can touch, in the frame of the first: its cut's pieces, their
		// meshes, and the shapes grown by the feather, where the cells give way to it.
		struct Cluster {
			// A shape as last cut: as it was given, in its own frame, and in the cluster's.
			struct Shape {
				std::optional<geometry::globe::Place> given;
				geometry::Ring						  outline;
				geometry::Ring						  inCluster;
				CutBox								  box; // of inCluster, grown by twice the feather
			};
			world::Frame							frame;
			geometry::globe::SpaceBox				box{};
			std::vector<ValueTriangle>				pieces;
			std::vector<cedar::InstancedMeshHandle> meshes;
			std::vector<std::vector<glm::dvec2>>	grown;
			std::vector<Shape>						cut;
			std::vector<DirectedEdge>				boundary; // the cut's pieces of the union's boundary, sorted
			geometry::globe::SeenEdgesRead			recordEdges;
			bool									built = false;
			std::uint64_t							frameNumber = 0;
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

		// The frame over the ground in `view`, whose middle is `middle`: drains the record's changed
		// boxes (`changed`), marks the cells they reach stale and drops the cuts they reach, builds up to
		// kSeenFeatherCellBuildsPerFrame cells where the seen ground in view reaches (stale ones first,
		// drawing as they were until then), and cuts the pending shapes near the view. `seen` gives the
		// record's edge, its seen boxes, and its pending shapes.
		void update(
			const vision::globe::SeenArea&			   seen,
			std::span<const geometry::globe::SpaceBox> changed,
			const geometry::globe::SpaceBox&		   view,
			const geometry::globe::Place&			   middle,
			std::int64_t							   featherMm
		);

		// The cells and clusters to draw this frame.
		[[nodiscard]] const std::vector<const Cell*>&	 cellsInView() const { return drawnCells; }
		[[nodiscard]] const std::vector<const Cluster*>& clustersInView() const { return drawnClusters; }
		[[nodiscard]] const Counts&						 counts() const { return frameCounts; }
		// The seen ground's cells near the view, whether their edge is built or not.
		[[nodiscard]] const std::vector<geometry::globe::SeenCell>& cellsReached() const { return cellsNear; }
		// The pending shapes in view, as the record handed them out this frame.
		[[nodiscard]] const std::vector<const geometry::globe::SeenShape*>& pendingInView() const { return pendingNear; }

	  private:
		using SeenShape = geometry::globe::SeenShape;

		void buildCell(const geometry::globe::SeenCells& cellsOfRecord, const geometry::globe::SeenCell& name, Cell& cell);
		void updateCells(const vision::globe::SeenArea& seen, const geometry::globe::SpaceBox& near, const geometry::globe::Place& middle, bool changed);
		void updateClusters(const vision::globe::SeenArea& seen, const geometry::globe::SpaceBox& near);
		void updateCluster(const vision::globe::SeenArea& seen, Cluster& cluster);

		std::int64_t								feather = 0;
		std::uint64_t								frameNumber = 0;
		std::map<geometry::globe::SeenCell, Cell>	cells;
		std::unordered_map<std::uint64_t, Cluster>	clusters;
		std::vector<const Cell*>					drawnCells;
		std::vector<const Cluster*>					drawnClusters;
		std::vector<const SeenShape*>				pendingNear;
		Counts										frameCounts;
		// The cells the seen ground near the view reaches, and what they were found for.
		std::vector<geometry::globe::SeenCell>		cellsNear;
		std::optional<geometry::globe::SpaceBox>	foundNear;
		std::uint64_t								foundEpoch = 0;
		// Reused each frame.
		std::vector<std::pair<geometry::globe::SeenCell, Cell*>> dueCells;
		std::vector<std::size_t>					parents;
		std::vector<std::vector<std::size_t>>		members;
		std::vector<DirectedEdge>					edges;
		std::vector<const SeenShape*>				shapes; // of the cluster being cut
		std::vector<CutBox>							region;
		std::vector<std::int32_t>					scratch;
	};

} // namespace worldview
