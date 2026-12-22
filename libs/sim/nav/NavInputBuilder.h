#pragma once

// NavInputBuilder: turn live game data (a mover's mesh limit, a chunk's terrain water rings, a placed
// entity's collider, built walls and doors) into the tagged rings and door portals the
// geometry layer's nav meshes take (geometry::nav::NavInputPolygon, DoorPortal). These are
// PURE functions: they read game state and emit rings in integer millimeters, no ECS, no
// caching (NavigationSystem keeps the meshes and patches them). The meters<->mm boundary is
// crossed only via NavCoords.h.
//
// Provenance ids tag each obstacle's origin so a triangle edge can be attributed to its
// source: negative sentinels for the engine-synthesized obstacles (water/placed obstacle/border),
// positive +segmentId for wall bands, junctionTag for wall junctions, and seamEndTag,
// seamBackToBackTag or seamCornerTag for the seam closures between walls on two foundations.
//
// The construction rules refuse most narrow gaps between walls when they are drawn, but a gap can still
// be narrower than a colonist, for example after a wall is removed. The mesh keeps it, and a path query
// refuses it to a mover whose belief holds the walls each side and whose disc does not fit (PathQuery.cpp).

#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/TerrainPolygons.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionWorld.h>
#include <world/coordinates/Frame.h>

#include <nav/NavMesh.h>
#include <nav/PatchableMesh.h>

#include "NavCoords.h"
#include "PlacedObstacle.h"

#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace nav {

	// Provenance sentinels. Walls use +segmentId (a positive int64), so all the
	// engine-synthesized obstacle classes take distinct negative ids. These are the
	// `provenanceId` written on each emitted NavInputPolygon.
	constexpr std::int64_t kProvenanceWater	   = -1;
	constexpr std::int64_t kProvenancePlaced	   = -2;
	constexpr std::int64_t kProvenanceBorder   = -3;
	// A fordable channel: water a mover wades through. Its ring is cover-only, so it blocks no
	// movement, and a face's cover says the ground there is a stream bed, which building refuses.
	constexpr std::int64_t kProvenanceFord	   = -5;

	// The blocker group tags are split into ranges, one per kind of ring that carries a group (junctions, and seam
	// closures from an end, back to back, and corner to corner), each this wide.
	constexpr std::int64_t kBlockerGroupTagRange = std::int64_t{1} << 60;
	constexpr std::int64_t kBlockerGroupTagRanges = 4;
	static_assert(
		kBlockerGroupTagRanges <=
			(std::numeric_limits<std::int64_t>::max() - geometry::nav::kBlockerGroupTagBase) / kBlockerGroupTagRange + 1,
		"every blocker group tag range ends at or below 2^63"
	);
	// The widest id a seam closure's tag packs, two to a tag. An id past it stops the game: two closures
	// sharing a tag would share a blocker group.
	constexpr int kPackedIdBits = 30;

	// A wall junction's provenance: the construction vertex its walls meet at, as a blocker group
	// tag. Its ring's blocker group lists those walls, so belief sees it with any of them.
	[[nodiscard]] std::int64_t junctionTag(construction::VertexId vertex);

	// A seam closure from a free wall end: keyed by that end's vertex, in the range after the junctions'.
	[[nodiscard]] std::int64_t seamEndTag(construction::VertexId end);

	// A seam closure between two walls back to back: keyed by the pair, lower id first, in the range after that.
	[[nodiscard]] std::int64_t seamBackToBackTag(construction::SegmentId lower, construction::SegmentId higher);

	// A seam closure between two junctions at a corner: keyed by the two vertices, lower first, in the range after that.
	[[nodiscard]] std::int64_t seamCornerTag(construction::VertexId lower, construction::VertexId higher);

	// --- Ground ------------------------------------------------------------------
	//
	// Ground is the union of mesh limits; water hangs over it per chunk. Water is the
	// chunk's terrain polygon navRings, never tiles (terrain-polygons D1, D9), already clipped
	// to the chunk's 512 m extent, so two neighbours' water meets along bit-identical border
	// edges and never overlaps.

	// A mover's mesh limit: geometry::nav::limitPolygon round `centreMm` holding the disc of
	// `rangeMm`, blocked=false, provenance=kProvenanceBorder. The same centre and range give the
	// same ring on every machine.
	[[nodiscard]] geometry::nav::NavInputPolygon meshLimit(const geometry::Vec2i64& centreMm, std::int64_t rangeMm);

	// The part of a mesh limit's outline on its sheet: cut along the edge of the sheet's lowest or highest row where it
	// reaches past, so ground ends at a join line (world-coordinates.md 2.4), and unchanged where it does not. The
	// limit's centre is on the sheet.
	[[nodiscard]] geometry::Ring limitOnSheet(const geometry::Ring& outline, const SheetRows& rows);

	// Appends every navRing of `chunk`'s stored polygons in stored order, orientation kept (a
	// Waterline island stays a CW hole): one with blocksMovement as a blocked ring with
	// kProvenanceWater and the ring's holeCapable, a fordable channel piece (blocksMovement false)
	// as a cover-only ring with kProvenanceFord. The rings are held in the chunk's frame and come
	// out in the mesh's sheet millimetres, moved by the chunk's corner: an exact integer shift.
	void appendChunkWater(
		world::ChunkCoordinate chunk, const world::ChunkTerrainPolygons& polygons, std::vector<geometry::nav::NavInputPolygon>& out
	);

	// Whether triangle `tri` lies in a fordable channel: ground a mover wades across and nothing
	// is built on. Read from the triangle's cover, so a placed obstacle or a wall over it changes
	// nothing.
	[[nodiscard]] bool faceInFord(const geometry::nav::PatchableMesh& mesh, std::int32_t tri);

	// --- Placed obstacles --------------------------------------------------------

	// One blocked ring for a single placed entity whose AssetDefinition has a
	// blocking collision shape, transformed from its def's pivot frame into world mm by
	// the entity's position (tiles), rotation, and scale, as its mesh is drawn. Rect -> a
	// padded oriented quad; Polygon -> its points transformed. Returns nullopt when the entity has no blocking collision
	// (most placed entities) or the resulting ring is degenerate. `at` is where the entity stands (its point, read with
	// the chunk whose index holds it on the grid that chunk was placed on).
	[[nodiscard]] std::optional<geometry::nav::NavInputPolygon>
	placedObstacleRing(world::WorldPoint at, const assets::PlacedEntity& entity, const assets::AssetRegistry& registry);

	// The outline placedObstacleRing puts in the mesh, written into `out` (cleared first, its storage
	// reused): false when there is none. What a clear-ground test reads, so the two never differ.
	[[nodiscard]] bool placedObstacleOutline(
		world::WorldPoint at, const assets::PlacedEntity& entity, const assets::AssetRegistry& registry, geometry::Ring& out
	);

	// The same from the collider already looked up for the entity's age class.
	[[nodiscard]] bool placedObstacleOutline(
		world::WorldPoint at, const assets::PlacedEntity& entity, const assets::CollisionShape& collision, geometry::Ring& out
	);

	// The colliders an entity of `def` at `ageClass` blocks with, one ring each: a parts def's derived rings
	// (rotatable-placed-items 11.1), any other def's one collision shape; empty when it blocks nothing.
	[[nodiscard]] std::span<const assets::CollisionShape> placedObstacleColliders(const assets::AssetDefinition& def, std::uint8_t ageClass);

	// How far the outline of `collision` can reach from the entity's position at scale 1: the shape's
	// reach plus the pad's corner, the rule placedObstacleReachMeters takes over every def. What a
	// caller holding positions tests before building the outline.
	[[nodiscard]] float placedObstacleLocalReachMeters(const assets::CollisionShape& collision);

	// --- Walls / doors -----------------------------------------------------------

	// Over the BUILT wall segments: resolve band offsetting + junction trimming per
	// connected wall graph (so corners tile), then append each band in segment order and
	// then each junction ring to outPolys (band provenance = +segmentId; a junction's is
	// junctionTag of the vertex its walls meet at, with those walls as its blocker group, so a
	// belief knowing any of them sees it). A graph the offsetter rejects gives
	// its segments' raw bands and no junctions, and leaves every other graph alone.
	// For each BUILT pathable opening (a door) on an accepted graph, the hosting segment's
	// trimmed band comes as geometry::wallSpans cuts it at its doors' gaps
	// (construction::openingGaps): door spans tagged with their opening, solid spans with
	// none. Each door also emits a DoorPortal with its two jamb points and the opening's
	// clear width. A non-pathable opening (a window) leaves its band solid and emits a
	// DoorPortal with clearWidthMm == 0 so a later vision pass can still find it.
	// Blueprints (state != Built) contribute nothing.
	//
	// `outJunctions`, when given, gets each junction as its ring's index in outPolys and every wall
	// that meets there. Over `structure`'s walls, rings and portals in its frame's millimetres.
	struct WallJunction {
		std::size_t							 polygon = 0;
		std::vector<construction::SegmentId> walls;
	};
	void extractWalls(const construction::ConstructionWorld& world, const construction::StructureGroup& structure, const assets::ConstructionRegistry& registry,
					  std::vector<geometry::nav::NavInputPolygon>& outPolys, std::vector<geometry::nav::DoorPortal>& outDoors,
					  std::vector<WallJunction>* outJunctions = nullptr);

	// Moves the rings from `firstPolygon` on and the portals from `firstDoor` on by `offsetMm`, exactly.
	void shiftWalls(std::vector<geometry::nav::NavInputPolygon>& polys, std::size_t firstPolygon,
					std::vector<geometry::nav::DoorPortal>& doors, std::size_t firstDoor, const geometry::Vec2i64& offsetMm);

	// Over the BUILT walls, one blocked ring per seam closure (construction::seamClosures): where two
	// foundations meet, the ground between two wall ends facing each other across the seam, between a
	// wall end and the side of the neighbour's wall, between two walls back to back, or between two
	// junctions at a corner. Each carries a blocker group of its two walls, so a belief knowing either
	// sees it, tagged seamEndTag of the free end, seamBackToBackTag of the pair, or seamCornerTag of the
	// junctions. Called after extractWalls; the fills overlap the bands they join. Over `structure`, in its frame's
	// millimetres.
	void appendSeamClosures(
		const construction::ConstructionWorld&	 world,
		const construction::StructureGroup&		 structure,
		std::vector<geometry::nav::NavInputPolygon>& outPolys
	);

	// --- Border ------------------------------------------------------------------

	// The walkable bounds: a CCW rectangle ring [minMm, maxMm], blocked=false,
	// provenance=kProvenanceBorder.
	[[nodiscard]] geometry::nav::NavInputPolygon borderRing(geometry::Vec2i64 minMm, geometry::Vec2i64 maxMm);

} // namespace nav
