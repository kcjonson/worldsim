#pragma once

#include "../arrangement/Arrangement.h"
#include "../core/PagedVector.h"
#include "../core/Period.h"
#include "../core/ScratchArray.h"
#include "../core/Vec2i64.h"

#include <array>
#include <compare>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

// Navmesh assembler: turn a set of tagged polygons (one or more walkable borders
// plus blocked obstacles, with door portals) into a triangle navmesh with
// adjacency, ready for path queries.
//
// The pipeline is arrangement -> one constrained Delaunay triangulation of the
// whole arrangement, every arrangement edge a constraint -> faces by flood fill
// across unconstrained edges -> one exact sample per face, classified against the
// input rings. Every in-bounds face is kept, wall and water interiors included,
// and adjacency comes straight from the triangulation, so a floor face and the
// blocked face beside it share edges.
//
// This library is pure: no ECS, no engine dependencies. Coordinates are the
// region-local integer millimeter frame shared by the rest of geometry/.
//
// CORRIDOR-WIDTH FILTERING. Each triangle carries Demyen-Buro corridor widths
// (Efficient Triangulation-Based Pathfinding, 2006, sec. 4.1) so the path query
// can reject a corridor too narrow for a given agent diameter. edgePairWidthMm[i]
// is the widest disc DIAMETER that fits passing the two edges meeting at vertex
// v[i] (the apex), measured as the exact distance from that apex to the nearest
// COMMON-KNOWLEDGE obstacle feature in the wedge, the mesh edge included (outside
// the mesh is impassable); edgeClearWidthMm[i] is a door gap's clear width on a
// portal edge. See CorridorWidth.h for the exact-integer adaptation (no bare point
// obstacles; clearance is distance-to-feature, never edge length, so a sliver
// away from obstacles and the mesh edge stays unconstrained).
//
// Walls (faceBlocker > 0) are left out of edgePairWidthMm because which of them block
// depends on the agent's belief. edgePairWallWidthMm[i] is the same width with every
// wall a face can carry counted as an obstacle, doors included. A belief only ever
// removes walls from that, so for a triangle that is not itself a wall face it is a lower
// bound on the width under any belief; measured from inside a wall face it is not (the
// distance to the edge of the blocked region round it), and a path query measures those.
// edgePairWallWidthBlocker[i] is the blocker of the face whose edge or corner set the
// bound: a belief that holds it, on a face no door spans, has exactly the bound as its
// width there. Only the free-apex rule can admit past it, at the corner of a wall the
// belief does not hold; apexWallBlocker[i] names the wall at the apex for that. A path
// query admits a pair the bound admits, refuses one whose bound a held blocker set where
// no free corner can admit it, and measures the rest against the walls its belief holds
// (PathQuery.cpp), so no gap between walls narrower than the agent is routed.

namespace geometry::nav {

	constexpr std::int64_t kNoProvenance = INT64_MIN;
	constexpr std::int64_t kNoOpening	 = -1;
	// Floor sentinel for NavTriangle::faceBlocker: a triangle on real floor, always
	// walkable regardless of belief. Distinct from kNoProvenance only conceptually;
	// shares the same INT64_MIN bit pattern (no provenance == real floor).
	constexpr std::int64_t kNoBlocker = INT64_MIN;
	// NavTriangle::edgePairWallWidthBlocker for a width the mesh's own edge set: it blocks under
	// every belief, as common-knowledge terrain does. Never a face's blocker.
	constexpr std::int64_t kMeshEdgeBlocker = INT64_MIN + 1;
	// NavTriangle::apexWallBlocker for an apex the faces of more than one wall meet at, or a
	// wall face a door spans. Never a face's blocker.
	constexpr std::int64_t kMixedWallsBlocker = INT64_MIN + 2;
	// Provenance ids at or above this are blocker groups' tags (NavInputPolygon::blockerGroup);
	// below it a positive id is a single blocker's.
	constexpr std::int64_t kBlockerGroupTagBase = std::int64_t{1} << 62;
	constexpr bool isBlockerGroupTag(std::int64_t tag) {
		return tag >= kBlockerGroupTagBase;
	}

	// Corridor-width sentinel: a passage no common-knowledge obstacle constrains
	// (e.g. an open-floor sliver). Larger than any real millimeter width, so the
	// "< 2*radius" reject test always admits it.
	constexpr std::int64_t kUnconstrainedWidth = INT64_MAX;

	// One tagged input ring. One or more polygons in NavMeshInput have blocked=false:
	// the walkable bounds (a border, or several disjoint ones).
	// All others are blocked obstacles. `ring` is a simple closed ring (no repeated
	// closing vertex); winding is normalized internally, callers need not pre-orient
	// it.
	//
	// `openingId` tags a blocked ring that is a pathable door's footprint sub-region:
	// in a truth query the triangles inside it are walkable (the door passes), in a
	// belief query they are walkable only if the agent knows both the wall segment
	// and that opening. A solid wall ring leaves it kNoOpening.
	//
	// Point is Vec2i64 on flat ground (NavInputPolygon) and a Place on the round planet
	// (globe/PatchableMesh.h).
	template <typename Point>
	struct NavPolygon {
		std::vector<Point>	 ring;
		bool				 blocked	  = false;
		std::int64_t		 provenanceId = kNoProvenance;
		std::int64_t		 openingId	  = kNoOpening;
		// A waterline body arrives as separate rings (a CCW outer boundary plus CW
		// land-island holes), all blocked. holeCapable marks those rings so face
		// classification uses even-odd containment parity among them (a point inside
		// an even number of nested hole-capable rings is land = floor; odd = water).
		// Everything else (river channels, ponds, obstacles, walls, the border) leaves this
		// false: solid containment, and any solid ring blocks whatever the parity.
		bool				 holeCapable  = false;
		// Set on a blocked ring (blocked stays true: it is not a ground outline) to make it
		// tag no face. Its outline is in the mesh and it is in the cover of the ground
		// inside it, but classifyCover passes over it, so that ground keeps the tags of
		// whatever else covers it and every query crosses it. Readers of
		// PatchableMesh::cover use it to tell that ground from the ground around it.
		bool				 coverOnly	  = false;
		// Set on a blocked ring standing where several blockers meet (positive provenance ids below
		// kBlockerGroupTagBase): a belief knows its faces when it knows any blocker listed. Its
		// provenanceId is then a tag at or above kBlockerGroupTagBase that no other ring carries,
		// which the mesh keys the list by. A ring has a group exactly when its tag is in that range.
		std::vector<std::int64_t> blockerGroup;
	};

	using NavInputPolygon = NavPolygon<Vec2i64>;

	// Whether adding a ring opens no way for any mover and belief. A solid ring with a water or
	// obstacle tag can only close ground: whatever it covers it blocks, and the smallest solid
	// ring decides a face, so a smaller one already inside keeps its faces.
	template <typename Point> bool onlyCloses(const NavPolygon<Point>& ring) {
		return ring.blocked && !ring.holeCapable && ring.openingId == kNoOpening && ring.provenanceId < 0 && ring.provenanceId != kNoProvenance;
	}

	// A door portal: an open gap in a blocked band that agents may cross. (a, b)
	// are the gap's two endpoints as exact mesh vertices. `clearWidthMm` gates an
	// agent's crossing (NavTriangle::edgeClearWidthMm).
	template <typename Point> struct DoorPortalOn {
		std::int64_t openingId	  = kNoOpening;
		Point		 a, b;
		std::int64_t clearWidthMm = 0;
	};
	using DoorPortal = DoorPortalOn<Vec2i64>;

	struct NavMeshInput {
		std::vector<NavInputPolygon> polygons;
		std::vector<DoorPortal>		 doors;
	};

	struct NavTriangle {
		std::array<std::uint32_t, 3> v;				 // CCW vertex indices into NavMesh::vertices
		std::array<std::int32_t, 3>	 neighbor;		 // triangle across edge (v[i],v[(i+1)%3]); -1 = boundary
		std::array<std::int64_t, 3>	 edgeProvenance; // provenance of constraint edge i, else kNoProvenance
		std::array<std::int64_t, 3>	 edgeOpening;	 // door openingId if edge i is a portal, else kNoOpening

		// Demyen corridor width keyed by APEX vertex: edgePairWidthMm[i] is the max
		// disc diameter (mm) that fits passing the two edges meeting at vertex v[i]
		// -- edges i and (i+2)%3, whose shared vertex is v[i] -- against common-
		// knowledge obstacles. kUnconstrainedWidth when no such obstacle pinches it.
		std::array<std::int64_t, 3> edgePairWidthMm = {kUnconstrainedWidth, kUnconstrainedWidth,
													   kUnconstrainedWidth};
		// Door clear width (mm) when edge i is a door portal, else kUnconstrainedWidth.
		// Threaded from DoorPortal::clearWidthMm; the A* gates a door crossing by it.
		std::array<std::int64_t, 3> edgeClearWidthMm = {kUnconstrainedWidth, kUnconstrainedWidth,
														kUnconstrainedWidth};

		// Per-face blocker tag, the belief filter's hook. The whole region (wall
		// interiors included) is triangulated; this says what each triangle sits on:
		//   kNoBlocker (== INT64_MIN) -> real floor, always walkable.
		//   > 0  -> a wall segment id, or a blocker group's tag (kBlockerGroupTagBase and up);
		//           belief-gated (truth: walkable iff faceOpening is set, i.e. a door
		//           passes and solid wall blocks).
		//   < 0  -> a terrain/common-knowledge sentinel (water/placed obstacle); always blocks.
		std::int64_t faceBlocker = kNoBlocker;
		// Pathable door's openingId when this triangle is inside that door's footprint
		// (faceBlocker is then the hosting segment id); else kNoOpening.
		std::int64_t faceOpening = kNoOpening;

		// The wall gate's stored state, after the fields every search reads, so the first 136
		// bytes keep main's layout and offsets.
		// The same width as edgePairWidthMm against every face that is not floor, walls and
		// doors included.
		std::array<std::int64_t, 3> edgePairWallWidthMm		 = {kUnconstrainedWidth, kUnconstrainedWidth, kUnconstrainedWidth};
		// The blocker of the face whose obstacle edge or corner set edgePairWallWidthMm[i]:
		// kMeshEdgeBlocker for the mesh's edge, kNoBlocker for a width nothing constrains.
		std::array<std::int64_t, 3> edgePairWallWidthBlocker = {kNoBlocker, kNoBlocker, kNoBlocker};
		// The wall on the faces round vertex i: kNoBlocker for none, kMixedWallsBlocker for more
		// than one or for a face a door spans, else the one blocker every wall face there carries.
		std::array<std::int64_t, 3> apexWallBlocker			 = {kNoBlocker, kNoBlocker, kNoBlocker};
		// Bit i: the face that set edgePairWallWidthMm[i] is a door span, which a belief can open
		// though it holds the blocker.
		std::uint8_t wallWidthBlockerIsDoor = 0;
	};

	// --- Face-walkable predicates (shared truth/terrain/belief logic) ------------
	// The three queries (truth reachability, terrain reachability, per-belief A*)
	// classify a triangle's faceBlocker the same way; only the faceBlocker>0 (wall)
	// branch differs. These free functions isolate the two belief-FREE branches so
	// PathQuery::traversable reuses them and never duplicates the floor/terrain logic.

	// Real floor: always walkable, every query agrees.
	inline bool isFloorFace(const NavTriangle& t) {
		return t.faceBlocker == kNoBlocker;
	}
	// Common-knowledge terrain sentinel (water/placed obstacle): always blocks, belief or not.
	// (faceBlocker < 0 and != kNoBlocker.)
	inline bool isCommonKnowledgeTerrainFace(const NavTriangle& t) {
		return t.faceBlocker < 0 && t.faceBlocker != kNoBlocker;
	}

	// TRUTH: floor, or a wall face that a door passes through (faceBlocker>0 with an
	// opening). Solid walls block. This is AI goal validity (does a real route exist).
	inline bool truthTraversable(const NavTriangle& t) {
		if (isFloorFace(t)) {
			return true;
		}
		if (isCommonKnowledgeTerrainFace(t)) {
			return false;
		}
		return t.faceOpening != kNoOpening; // faceBlocker > 0: wall, walkable iff a door spans it
	}

	// TERRAIN (most-optimistic belief): floor, or ANY wall face treated as OPEN; only
	// common-knowledge terrain blocks. The belief reject uses this because the most
	// optimistic agent (knows nothing) routes through every unseen wall, so a terrain
	// disconnect is unreachable for EVERY belief.
	inline bool terrainTraversable(const NavTriangle& t) {
		return !isCommonKnowledgeTerrainFace(t); // floor or any wall is open
	}

	// --- Face classification ------------------------------------------------------
	// What ground a point is, read exactly from the input rings at one sample: a
	// triangle's centroid, held as the integer point a+b+c in 3x space. classifyCover
	// turns a cover into the tags buildNavMesh and PatchableMesh both give a face.

	// An input ring as classification reads it: scaled by 3, with its box.
	struct SampleRing {
		std::vector<Vec2i64> ring3;
		Vec2i64				 lo3;
		Vec2i64				 hi3;
		bool				 blocked		= false;
		std::int64_t		 provenance		= kNoProvenance;
		std::int64_t		 opening		= kNoOpening;
		bool				 holeCapable	= false;
		bool				 coverOnly		= false;
		Int128				 areaDoubledAbs = Int128(0); // smallest-containing ranking (unscaled)
		bool				 counterClockwise = true;
	};

	SampleRing sampleRing(const NavInputPolygon& poly);

	// Strictly inside: a sample on the ring's boundary is outside it.
	bool ringContainsSample(const SampleRing& ring, const Vec2i64& sample3);

	// Ground test for a bounds ring: whether the sample moved by (e, e^2), for an
	// infinitesimal e, is inside. Off the outline it is ringContainsSample; on it, of
	// rings sharing that stretch of outline without overlapping, exactly one holds the
	// sample. A face's sample lies on a bounds edge where the edge is dissolved, and an
	// old triangle's patch sample can lie on a removed ring's outline.
	bool boundsContainSample(const SampleRing& ring, const Vec2i64& sample3);

	struct FaceTags {
		std::int64_t blocker = kNoBlocker;
		std::int64_t opening = kNoOpening;
	};

	// Tags of in-bounds ground inside exactly the blocked rings `containing`, in any
	// order: equal areas tie-break on content (provenance, then opening, then outline),
	// so the answer never depends on input order or edit history. SOLID rings (placed obstacles,
	// walls) go by solid containment: the smallest-area one wins, so a door-span
	// footprint beats the wall band around it. HOLE-CAPABLE rings (water) go by
	// nesting parity: a water body arrives as a CCW outer boundary plus CW land-island
	// holes, separate rings, so odd depth is water (open water 1, a pond on an island
	// 3) and even depth is land; disjoint bodies never nest. A solid ring blocks even
	// over water. COVER-ONLY rings tag nothing and are passed over.
	FaceTags classifyCover(const std::vector<const SampleRing*>& containing);

	// The body of classifyCover for any kind of ring with SampleRing's tags. ranksBefore(a, b)
	// is a strict order, smaller rings first.
	template <typename Ring, typename RanksBefore>
	FaceTags classifyCover(const std::vector<const Ring*>& containing, const RanksBefore& ranksBefore) {
		const Ring* solid	   = nullptr;
		const Ring* water	   = nullptr;
		int			waterDepth = 0;
		for (const Ring* ring : containing) {
			if (ring->coverOnly) {
				continue;
			}
			if (ring->holeCapable) {
				++waterDepth;
				if (water == nullptr || ranksBefore(*ring, *water)) {
					water = ring;
				}
			} else if (solid == nullptr || ranksBefore(*ring, *solid)) {
				solid = ring;
			}
		}
		if (solid != nullptr) {
			return {solid->provenance, solid->opening};
		}
		if (waterDepth % 2 == 1) {
			return {water->provenance, water->opening};
		}
		return {};
	}

	// Uniform-grid spatial index over the triangle set, built by buildNavMesh.
	// Each cell stores the indices of candidate triangles whose AABBs overlap it,
	// in ascending order so locateTriangle reproduces the linear scan's lowest-index
	// tie-break for points on shared edges.
	struct NavGrid {
		Vec2i64					 minPt;			// AABB min of all vertices (mm)
		Vec2i64					 maxPt;			// AABB max of all vertices (mm)
		std::int64_t			 cellSize = 1;	// cell side length (mm)
		std::int32_t			 cols	  = 0;	// number of cells along X
		std::int32_t			 rows	  = 0;	// number of cells along Y
		// CSR-style: candidates for cell (r*cols+c) are cells[cellStart[r*cols+c] ..
		// cellStart[r*cols+c+1]).  Length == cols*rows+1.
		std::vector<std::int32_t> cellStart;	// prefix sums into candidates
		std::vector<std::int32_t> candidates;	// triangle indices, ascending within each cell
	};

	class MeshComponents;

	// A process-wide counter, never repeating: what a mesh state is known by (see
	// NavView::epoch).
	std::uint64_t nextMeshGeneration();

	struct NavMesh {
		std::vector<Vec2i64>	 vertices;
		std::vector<NavTriangle> triangles;
		NavGrid					 grid;
		// Each input ring's NavInputPolygon::blockerGroup, keyed by its provenanceId.
		std::unordered_map<std::int64_t, std::vector<std::int64_t>> blockerGroups;
		// Taken when the mesh is made; a copy carries its source's along with its content.
		// A caller that edits a built mesh in place takes a fresh one.
		std::uint64_t generation = nextMeshGeneration();
	};

	// --- Ground: the union of the ground rings -------------------------------------
	// Ground rings (blocked == false) may overlap, nest, touch, or share sides; ground is
	// wherever a point is inside any of them. A ground ring edge is arranged only along its
	// boundary intervals, the stretches where ground differs across it; the rest of it is
	// dissolved, with no constraint, mesh edge, or vertex. buildNavMesh and PatchableMesh
	// apply this one rule.

	using RingId			 = std::int32_t;
	constexpr RingId kNoRing = -1;

	// Original edge `edge` of a ring: outline[edge] -> outline[(edge + 1) % n]. The ring
	// is a PatchableMesh ring id, or for buildNavMesh an index into its input.
	struct EdgeSource {
		RingId		 ring = kNoRing;
		std::int32_t edge = 0;

		auto operator<=>(const EdgeSource&) const = default;
	};

	// Boxes over a ring's edges, so groundBoundaries reads only the edges near the line it
	// walks: a leaf box over each run of kRingEdgeRun consecutive edges, then levels of boxes
	// each over two of the level below, up to one over the whole ring. Level 0, the leaves,
	// starts at boxes[0]; level k at boxes[levelStart[k]].
	struct RingEdgeBoxes {
		std::vector<std::array<Vec2i64, 2>> boxes; // low, high
		std::vector<std::int32_t>			levelStart;
	};

	constexpr std::int32_t kRingEdgeRun = 16;

	RingEdgeBoxes ringEdgeBoxes(const std::vector<Vec2i64>& outline);

	// A ground ring as groundBoundaries reads it.
	struct GroundRing {
		const std::vector<Vec2i64>* outline	  = nullptr;
		const RingEdgeBoxes*		edgeBoxes = nullptr; // of outline
		Vec2i64						lo;
		Vec2i64						hi;
		bool						counterClockwise = true;
		RingId						id				 = kNoRing;
	};

	GroundRing groundRing(const std::vector<Vec2i64>& outline, const RingEdgeBoxes& edgeBoxes, RingId id);

	// The point a + (num / den)(b - a) of an edge a -> b, den > 0.
	struct EdgeParam {
		std::int64_t num = 0;
		std::int64_t den = 1;
	};

	inline bool paramEqual(const EdgeParam& first, const EdgeParam& second) {
		return Int128::product(first.num, second.den) == Int128::product(second.num, first.den);
	}

	// A boundary interval of a ground edge: exactly the stretch [fromAt, toAt] of it, and
	// the segment the arrangement takes, from -> to. An end on the edge's own corner or on
	// another outline's vertex is that point; an end where another ground edge crosses is
	// that crossing rounded as the arrangement rounds two crossing segments.
	struct GroundInterval {
		Vec2i64	  from;
		Vec2i64	  to;
		EdgeParam fromAt;
		EdgeParam toAt;

		bool operator==(const GroundInterval& other) const { return from == other.from && to == other.to; }
	};

	// Working storage for groundBoundaries, reused across calls.
	struct GroundBoundaryScratch {
		struct Event {
			EdgeParam	 at;
			int			 kind = 0;
			std::int32_t ring = 0;	 // index into `near`
			std::int32_t edge = 0;
			bool		 exact = false; // `point` is the exact crossing
			Vec2i64		 point;
		};
		struct Collinear {
			EdgeParam  lo;
			EdgeParam  hi;
			EdgeSource source;
			Vec2i64	   a;
			Vec2i64	   b;
		};
		std::vector<Event>		   events;
		std::vector<Collinear>	   collinear;
		std::vector<std::uint8_t>  inside; // per near ring
		std::vector<std::pair<EdgeSource, std::array<Vec2i64, 2>>> lines;
		std::vector<std::pair<std::int32_t, std::int32_t>>		   nodes; // RingEdgeBoxes level, index
	};

	// groundBoundaries orders crossings exactly while every ground ring it reads spans less
	// than this on each axis: two rings whose boxes meet are then closer than twice it at
	// every pair of points, so each product of two differences fits in an int64 and each
	// comparison of two quotients in an Int128.
	constexpr std::int64_t kMaxGroundExtentMm = std::int64_t{1} << 30;

	// The boundary intervals of edge `edge` of `ring`, in order along it, given every other
	// ground ring whose box meets the edge's box (`near` may hold `ring` itself and rings
	// that do not meet it). Where another ring's edge runs along this one with its inside
	// on the same side, the shared stretch is input once, by the lower EdgeSource.
	void groundBoundaries(const GroundRing& ring, std::int32_t edge, const std::vector<GroundRing>& near, GroundBoundaryScratch& scratch,
						  std::vector<GroundInterval>& out);

	// The arrangement input of the rings, each segment with the ring index and edge it
	// comes from: a blocked ring's every edge, and a ground ring's boundary intervals. Rings
	// under three vertices add nothing.
	void ringSegments(const std::vector<const NavInputPolygon*>& rings, std::vector<std::pair<EdgeSource, std::array<Vec2i64, 2>>>& out);

	// ringSegments as arrangement input, each segment's index tag(ring, edge).
	template <typename Tag>
	void ringsArrangementInput(const std::vector<const NavInputPolygon*>& rings, Tag tag, std::vector<InputSegment>& segments) {
		std::vector<std::pair<EdgeSource, std::array<Vec2i64, 2>>> pieces;
		ringSegments(rings, pieces);
		for (const auto& [source, ends] : pieces) {
			segments.push_back({ends[0], ends[1], tag(source.ring, source.edge)});
		}
	}

	// Build the navmesh from tagged input. The triangles tile the walkable bounds:
	// no face is dropped, however its rings touch, pinch, or nest.
	NavMesh buildNavMesh(const NavMeshInput& input);

	// The triangles a path query or a corridor width reads, and the means to locate a
	// point among them. NavMesh and PatchableMesh each produce one, so each of those
	// algorithms has one implementation. A slot `live` marks dead is never located and
	// never a live triangle's neighbour.
	//
	// A view reads its owner as it is when used, never as it was when taken: component
	// labels, width currency, and the patch epoch come through the owner, and every
	// function taking a view reads the slot tables through resolved(), so a view kept
	// across a patch sees the patched mesh.
	// One of a mesh's slot tables as a view reads it: a NavMesh's contiguous vector or a
	// PatchableMesh's pages (PagedVector), as the owner held it when the view was taken
	// or last resolved (NavView::resolved).
	template <typename T> struct ViewArray {
		const T*		flat  = nullptr;
		const T* const* pages = nullptr;
		std::size_t		count = 0;

		bool		set() const { return flat != nullptr || pages != nullptr; }
		std::size_t size() const { return count; }
		const T&	operator[](std::size_t i) const {
			   return pages != nullptr ? pages[i >> PagedVector<T>::kPageShift][i & PagedVector<T>::kPageMask] : flat[i];
		}
		void of(const std::vector<T>& table) {
			flat  = table.data();
			pages = nullptr;
			count = table.size();
		}
		void of(const PagedVector<T>& table) {
			flat  = nullptr;
			pages = table.pageTable();
			count = table.size();
		}
	};

	// The point-free part of a view: all that reachability reads.
	struct TriangleTable {
		ViewArray<NavTriangle>	triangles;
		ViewArray<std::uint8_t> live; // unset: every slot is live

		std::int32_t	   triangleSlots() const { return static_cast<std::int32_t>(triangles.size()); }
		bool			   isLive(std::int32_t t) const { return !live.set() || live[static_cast<std::size_t>(t)] != 0; }
		const NavTriangle& triangle(std::int32_t t) const { return triangles[static_cast<std::size_t>(t)]; }
	};

	struct NavView : TriangleTable {
		using Point = Vec2i64;

		ViewArray<Vec2i64> vertices;
		const void*		   owner = nullptr;
		std::int32_t (*locateIn)(const void* owner, const Vec2i64& p)						= nullptr;
		const MeshComponents* (*componentsIn)(const void* owner)							= nullptr;
		bool (*widthsCurrentIn)(const void* owner)											= nullptr;
		std::uint64_t (*epochIn)(const void* owner)											= nullptr;
		void (*resolveIn)(const void* owner, NavView& view)									= nullptr;
		const std::vector<std::int64_t>* (*blockerGroupIn)(const void* owner, std::int64_t tag) = nullptr;
		// The mesh's period in x (0: a plane) and the point vertex() reads relative to
		// (nav-mesh-variable-resolution.md 4.13). The owner sets the period; a reader that
		// works relative to a reference takes from(reference).
		std::int64_t periodMm = 0;
		Vec2i64		 origin;

		// A vertex relative to origin, the short way round: as stored while origin is zero
		// and the mesh has no period.
		Vec2i64 vertex(std::uint32_t v) const { return relative(vertices[v], origin, periodMm); }
		// This view reading relative to `reference`, a point in the mesh's own coordinates.
		NavView from(const Vec2i64& reference) const {
			NavView view = *this;
			view.origin	 = reduce(reference, periodMm);
			return view;
		}
		// This view with the owner's slot tables as they are now.
		NavView resolved() const {
			NavView view = *this;
			resolveIn(owner, view);
			return view;
		}
		// p in the mesh's own coordinates, whatever the origin.
		std::int32_t	   locate(const Vec2i64& p) const { return locateIn(owner, p); }
		// The owner's connected-component labels, current with its triangles; null when it
		// keeps none, and then a path query skips its component pre-check.
		const MeshComponents* components() const { return componentsIn(owner); }
		// False while corridor widths lag behind a patch; queries read widths.
		bool widthsCurrent() const { return widthsCurrentIn(owner); }
		// Changes whenever the triangles or their tags do, to a value no mesh state in the
		// process has had before (nextMeshGeneration).
		std::uint64_t epoch() const { return epochIn(owner); }
		// The blockers a face tagged with group tag `tag` stands for (NavInputPolygon::blockerGroup);
		// null when no live ring carries the tag.
		const std::vector<std::int64_t>* blockerGroup(std::int64_t tag) const { return blockerGroupIn(owner, tag); }
	};

	NavView navView(const NavMesh& mesh);

	// Scratch for corridor-width searches, reused across calls.
	struct WidthSearch {
		ScratchArray<std::uint32_t> visited; // visited[t] == stamp: seen by the current search
		std::uint32_t				stamp = 0;
	};

	// The two stored widths of one apex (NavTriangle::edgePairWidthMm and edgePairWallWidthMm),
	// with what set the second (edgePairWallWidthBlocker, wallWidthBlockerIsDoor) and the wall
	// at the apex (apexWallBlocker).
	struct CorridorWidths {
		std::int64_t commonKnowledge = kUnconstrainedWidth;
		std::int64_t allWalls		 = kUnconstrainedWidth;
		std::int64_t allWallsBlocker = kNoBlocker;
		bool		 allWallsDoor	 = false;
		std::int64_t apexWall		 = kNoBlocker;
	};

	// Sets apex `apex` of t's stored widths; whether any changed.
	bool storeCorridorWidths(NavTriangle& t, int apex, const CorridorWidths& widths);
	// Whether apex `apex` of t stores `widths`.
	bool storesCorridorWidths(const NavTriangle& t, int apex, const CorridorWidths& widths);

	// Demyen-Buro widths at apex `apex` of triangle `tri`: the widest disc diameter (mm)
	// that passes between the two edges meeting there, against common-knowledge obstacles,
	// and against those and every wall. A width at or above maxClearanceMm reads
	// kUnconstrainedWidth, and the search never looks farther than maxClearanceMm from the
	// apex, so the widths depend only on `tri` and the triangles that come within
	// maxClearanceMm of the apex. One search when it reads no wall face, two when it does.
	CorridorWidths corridorWidthMm(const NavView& view, WidthSearch& search, std::int32_t tri, int apex, std::int64_t maxClearanceMm);

} // namespace geometry::nav
