#pragma once

#include "../core/PagedVector.h"
#include "../core/ScratchArray.h"
#include "../core/Vec2i64.h"

#include <array>
#include <compare>
#include <cstdint>
#include <vector>

// What a nav mesh is made of: the outlines it takes, the triangles it has, and what they carry. The mesh is
// globe/PatchableMesh.h.
//
// CORRIDOR-WIDTH FILTERING. Each triangle carries Demyen-Buro corridor widths
// (Efficient Triangulation-Based Pathfinding, 2006, sec. 4.1) so the path query
// can reject a corridor too narrow for a given agent diameter. edgePairWidthMm[i]
// is the widest disc DIAMETER that fits passing the two edges meeting at vertex
// v[i] (the apex), measured as the distance from that apex to the nearest
// COMMON-KNOWLEDGE obstacle feature in the wedge, the mesh edge included (outside
// the mesh is impassable); edgeClearWidthMm[i] is a door gap's clear width on a
// portal edge. See CorridorWidth.h for how it is measured (no bare point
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
// (PathSearch.h), so no gap between walls narrower than the agent is routed.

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
	// Point is a Place in the mesh (globe/PatchableMesh.h), and Vec2i64 in the frame of what the outline is worked out in
	// (NavInputPolygon).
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

	struct FaceTags {
		std::int64_t blocker = kNoBlocker;
		std::int64_t opening = kNoOpening;
	};

	// The tags of ground inside exactly the blocked rings `containing`, in any
	// order. ranksBefore(a, b) is a strict order, smaller rings first, that never goes by input order or
	// edit history, so the answer doesn't either. SOLID rings (placed obstacles,
	// walls) go by solid containment: the smallest-area one wins, so a door-span
	// footprint beats the wall band around it. HOLE-CAPABLE rings (water) go by
	// nesting parity: a water body arrives as a CCW outer boundary plus CW land-island
	// holes, separate rings, so odd depth is water (open water 1, a pond on an island
	// 3) and even depth is land; disjoint bodies never nest. A solid ring blocks even
	// over water. COVER-ONLY rings tag nothing and are passed over.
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

	class MeshComponents;

	// A process-wide counter, never repeating: what a mesh state is known by.
	std::uint64_t nextMeshGeneration();

	using RingId			 = std::int32_t;
	constexpr RingId kNoRing = -1;
	// Stands in a triangle's cover for every ground ring that holds it. Sorts before every ring id.
	constexpr RingId kGroundToken = -2;

	using DoorId = std::int32_t;

	// Covers any agent the game could have: a 2 m radius, over six times the colonist's.
	constexpr std::int64_t kDefaultMaxClearanceMm = 4000;

	// Why a triangle id is in a patch's changes; one id can carry several.
	constexpr std::uint8_t kTriangleFreed	= 1 << 0; // its old triangle is gone
	constexpr std::uint8_t kTriangleCreated = 1 << 1; // it holds a triangle the patch made
	constexpr std::uint8_t kTriangleFlipped = 1 << 2; // a flip at the hole's boundary remade it (freed and created too)
	constexpr std::uint8_t kTriangleBorder	= 1 << 3; // kept, but what lies across one of its edges changed or went
	constexpr std::uint8_t kTriangleWidths	= 1 << 4; // refreshWidths changed one of its corridor widths

	struct ChangedTriangle {
		std::int32_t id	 = -1;
		std::uint8_t why = 0;

		bool operator==(const ChangedTriangle&) const = default;
	};

	// Edge `edge` of a ring as it was drawn: from corner `edge` to the next one round.
	struct EdgeSource {
		RingId		 ring = kNoRing;
		std::int32_t edge = 0;

		auto operator<=>(const EdgeSource&) const = default;
	};

	// One of a mesh's slot tables as a view reads it, as the mesh held it when the view was taken.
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

	// The triangles a path query, a corridor width, or reachability reads; a view adds the points. A slot `live` marks dead
	// is never located and never a live triangle's neighbour.
	struct TriangleTable {
		ViewArray<NavTriangle>	triangles;
		ViewArray<std::uint8_t> live; // unset: every slot is live

		std::int32_t	   triangleSlots() const { return static_cast<std::int32_t>(triangles.size()); }
		bool			   isLive(std::int32_t t) const { return !live.set() || live[static_cast<std::size_t>(t)] != 0; }
		const NavTriangle& triangle(std::int32_t t) const { return triangles[static_cast<std::size_t>(t)]; }
	};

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

} // namespace geometry::nav
