#include "NavInputBuilder.h"
#include <construction/ConstructionPoints.test.h>

#include "construction/OpeningGeometry.h"
#include "construction/ItemClearance.h"
#include "vision/GeometryIndex.h"

#include "NavCoords.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionWorld.h>
#include <construction/StructureFrame.h>
#include <construction/WallShape.h>

#include <core/Vec2i64.h>
#include <nav/LimitPolygon.h>
#include <nav/NavMesh.h>
#include <nav/PatchableMesh.h>
#include <nav/PathQuery.h>
#include <offset/WallOffset.h>
#include <polygon/Polygon.h>
#include <predicates/Predicates.h>

#include <world/Biome.h>
#include <world/BiomeWeights.h>
#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/ChunkSampleResult.h>
#include <world/chunk/IWorldSampler.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <construction/StructureFrame.h>

using namespace nav;
using assets::AssetDefinition;
using assets::AssetRegistry;
using assets::CollisionShapeType;
using assets::ConstructionRegistry;
using assets::PlacedEntity;
using assets::SpatialIndex;
using construction::ConstructionWorld;
using construction::FoundationState;
using construction::kInvalidFoundation;
using construction::OpeningId;
using construction::SegmentCommitResult;
using construction::SegmentId;
using geometry::Ring;
using geometry::Vec2i64;
using geometry::nav::DoorPortal;
using geometry::nav::NavInputPolygon;
using geometry::nav::NavMesh;
using geometry::nav::NavMeshInput;

namespace {

	std::string constructionConfigFolder() {
		return (test_support::repoRoot() / "assets" / "config" / "construction").string();
	}

	// Doubled signed area in mm^2 (shoelace), exact-ish in double for these sizes.
	double signedArea2(const Ring& r) {
		double acc = 0.0;
		const std::size_t n = r.size();
		for (std::size_t i = 0; i < n; ++i) {
			const Vec2i64& a = r[i];
			const Vec2i64& b = r[(i + 1) % n];
			acc += static_cast<double>(a.x) * static_cast<double>(b.y) - static_cast<double>(b.x) * static_cast<double>(a.y);
		}
		return acc;
	}

	bool isCcw(const Ring& r) { return signedArea2(r) > 0.0; }
	bool isCw(const Ring& r) { return signedArea2(r) < 0.0; }

	double areaSqMeters(const Ring& r) {
		return std::abs(signedArea2(r)) / 2.0 / (1000.0 * 1000.0);
	}

	// Build a built wall segment (all created sub-segments marked Built).
	SegmentId buildWall(ConstructionWorld& cw, Vec2i64 a, Vec2i64 b, const std::string& thickness = "Standard") {
		SegmentCommitResult r = cw.commitSegment(construction::test::at(a), construction::test::at(b), "Wood", thickness, kInvalidFoundation, cw.version());
		EXPECT_TRUE(r.ok());
		for (SegmentId id : r.createdSegments) {
			cw.setSegmentState(id, FoundationState::Built);
		}
		return r.id;
	}

} // namespace

// ---------------------------------------------------------------------------
// Ground and water (terrain rings, D9)
// ---------------------------------------------------------------------------

namespace {

	using world::ChunkTerrainPolygons;
	using world::TerrainRing;
	using world::TerrainRingKind;

	Vec2i64 meters(double x, double y) {
		return {std::llround(x * 1000.0), std::llround(y * 1000.0)};
	}

	// Axis-aligned ring in meters, CCW (an outer boundary) or CW (a Waterline island).
	Ring box(double x0, double y0, double x1, double y1, bool clockwise = false) {
		Ring r = {meters(x0, y0), meters(x1, y0), meters(x1, y1), meters(x0, y1)};
		if (clockwise) {
			std::reverse(r.begin(), r.end());
		}
		return r;
	}

	TerrainRing terrainRing(Ring ring, TerrainRingKind kind, bool blocksMovement = true) {
		TerrainRing t;
		t.ring			 = std::move(ring);
		t.kind			 = kind;
		t.blocksMovement = blocksMovement;
		t.holeCapable	 = kind == TerrainRingKind::Waterline;
		return t;
	}

	// Hand-built chunk ring sets standing in for ready chunks, each in its chunk's frame.
	struct FakeTerrain {
		std::map<std::pair<std::int32_t, std::int32_t>, ChunkTerrainPolygons> chunks;

		ChunkTerrainPolygons& at(world::ChunkCoordinate coord) { return chunks[{coord.column(), coord.row()}]; }
	};

	// Each chunk's water in one mesh over ground covering the chunk.
	geometry::nav::PatchableMesh meshFor(const FakeTerrain& terrain) {
		geometry::nav::PatchableMesh mesh;
		geometry::nav::PatchEdits	 edits;
		for (const auto& [coord, polygons] : terrain.chunks) {
			const Vec2i64 lo = nav::sheetMillimeters(world::WorldPoint(world::ChunkCoordinate(world::Sheet::Main, coord.first, coord.second), glm::dvec2(0.0)));
			const Vec2i64 side{static_cast<std::int64_t>(world::kChunkSize) * 1000, static_cast<std::int64_t>(world::kChunkSize) * 1000};
			edits.adds.push_back(borderRing(lo, lo + side));
			appendChunkWater({world::Sheet::Main, coord.first, coord.second}, polygons, edits.adds);
		}
		mesh.applyPatch(edits);
		mesh.refreshWidths();
		EXPECT_EQ(mesh.validate(), "");
		return mesh;
	}

	// Walkable = on a triangle that isn't common-knowledge terrain (water).
	bool walkableAt(const geometry::nav::PatchableMesh& mesh, Vec2i64 p) {
		const std::int32_t tri = mesh.locate(p);
		return tri >= 0 && geometry::nav::terrainTraversable(mesh.triangles()[static_cast<std::size_t>(tri)]);
	}

	geometry::nav::PathResult pathOn(const geometry::nav::PatchableMesh& mesh, Vec2i64 a, Vec2i64 b) {
		return geometry::nav::pathThrough(mesh.view(), a, b, 300);
	}

	// Every live triangle, as its corners and its tags.
	template <typename Visit> void forEachLive(const geometry::nav::PatchableMesh& mesh, Visit visit) {
		for (std::int32_t t = 0; t < static_cast<std::int32_t>(mesh.triangles().size()); ++t) {
			if (mesh.triangleLive(t)) {
				const geometry::nav::NavTriangle& tri = mesh.triangles()[static_cast<std::size_t>(t)];
				visit(Ring{mesh.vertices()[tri.v[0]], mesh.vertices()[tri.v[1]], mesh.vertices()[tri.v[2]]}, tri);
			}
		}
	}

	Vec2i64 centroid(const Ring& tri) {
		return {(tri[0].x + tri[1].x + tri[2].x) / 3, (tri[0].y + tri[1].y + tri[2].y) / 3};
	}

	bool strictlyInside(Vec2i64 p, const Ring& r) {
		return geometry::pointInPolygon(p, r) == geometry::PointInPolygon::Inside;
	}

	double pathLengthM(const geometry::nav::PathResult& path) {
		double len = 0.0;
		for (std::size_t i = 1; i < path.points.size(); ++i) {
			const double dx = static_cast<double>(path.points[i].x - path.points[i - 1].x);
			const double dy = static_cast<double>(path.points[i].y - path.points[i - 1].y);
			len += std::sqrt(dx * dx + dy * dy);
		}
		return len / 1000.0;
	}

} // namespace

TEST(NavInputBuilder, MeshLimit_IsTheLimitPolygonUnblocked) {
	const NavInputPolygon limit = meshLimit(meters(512, -1024), 46000);
	EXPECT_FALSE(limit.blocked);
	EXPECT_EQ(limit.provenanceId, kProvenanceBorder);
	EXPECT_TRUE(isCcw(limit.ring));
	EXPECT_EQ(limit.ring, geometry::nav::limitPolygon(meters(512, -1024), 46000));
}

TEST(NavInputBuilder, Water_EmitsBlockingRingsWithProvenanceAndHoleCapability) {
	ChunkTerrainPolygons c;
	c.navRings.push_back(terrainRing(box(100, 100, 200, 200), TerrainRingKind::Waterline));
	c.navRings.push_back(terrainRing(box(140, 140, 160, 160, /*clockwise=*/true), TerrainRingKind::Waterline));
	c.navRings.push_back(terrainRing(box(120, 80, 124, 100), TerrainRingKind::Channel));

	std::vector<NavInputPolygon> water;
	appendChunkWater(world::ChunkCoordinate{world::Sheet::Main, 0, 0}, c, water);
	ASSERT_EQ(water.size(), 3u);
	for (const NavInputPolygon& p : water) {
		EXPECT_TRUE(p.blocked);
		EXPECT_EQ(p.provenanceId, kProvenanceWater);
		EXPECT_EQ(p.openingId, geometry::nav::kNoOpening);
	}
	EXPECT_TRUE(water[0].holeCapable);
	EXPECT_TRUE(isCcw(water[0].ring));
	EXPECT_TRUE(water[1].holeCapable);
	EXPECT_TRUE(isCw(water[1].ring)) << "a Waterline island stays a CW hole";
	EXPECT_FALSE(water[2].holeCapable) << "a Channel ring is solid";
}

// On the small wrapping sheet a chunk's water is in the sheet's millimetres, reduced at the chunk's corner and one piece
// from there. The chunk at the half-width line has its corner there whichever number it is held by, and a lake in the
// last column that reaches past the seam meridian stays whole; in a mesh with the sheet's period it blocks either side.
TEST(NavInputBuilder, Water_ChunksAtTheHalfWidthLineAndTheSeamOnASheetThatWraps) {
	const world::WorldGrid::Scope grid{world::test::smallWrappingSheet()};
	const std::int64_t			  period = sheetPeriodMillimeters(world::Sheet::Main);
	constexpr std::int32_t		  kColumns = world::test::kSmallSheetColumns;
	ChunkTerrainPolygons		  lake;
	// Reaching 88 m past the chunk's east side, as a ring of its apron does.
	lake.navRings.push_back(terrainRing(box(400, 100, 600, 200), TerrainRingKind::Waterline));

	std::vector<NavInputPolygon> half;
	appendChunkWater({world::Sheet::Main, kColumns / 2, 3}, lake, half);
	std::vector<NavInputPolygon> heldHalf;
	appendChunkWater({world::Sheet::Main, -kColumns / 2, 3}, lake, heldHalf);
	ASSERT_EQ(half.size(), 1U);
	ASSERT_EQ(heldHalf.size(), 1U);
	EXPECT_EQ(half[0].ring, heldHalf[0].ring) << "the same chunk by either number";
	EXPECT_EQ(geometry::reduce(half[0].ring.front(), period), meters(512.0 * kColumns / 2 + 400.0, 3 * 512.0 + 100.0));

	std::vector<NavInputPolygon> last;
	appendChunkWater({world::Sheet::Main, kColumns - 1, 0}, lake, last);
	std::vector<NavInputPolygon> heldLast;
	appendChunkWater({world::Sheet::Main, -1, 0}, lake, heldLast);
	ASSERT_EQ(last.size(), 1U);
	EXPECT_EQ(last[0].ring, heldLast[0].ring);
	EXPECT_EQ(last[0].ring.front().x, period - 112000) << "reduced, at the end of the period";
	const auto [lowest, highest] = std::minmax_element(last[0].ring.begin(), last[0].ring.end(), [](const Vec2i64& a, const Vec2i64& b) { return a.x < b.x; });
	EXPECT_EQ(highest->x - lowest->x, 200000) << "one piece across the seam";

	geometry::nav::PatchableMesh mesh(geometry::nav::PatchableMeshArgs{.periodMm = period});
	geometry::nav::PatchEdits	 edits;
	edits.adds.push_back({box(-200, -100, 300, 400), false, kProvenanceBorder});
	edits.adds.push_back(last[0]);
	mesh.applyPatch(edits);
	EXPECT_EQ(mesh.validate(), "");
	for (const Vec2i64 water : {Vec2i64{period - 50000, 150000}, Vec2i64{30000, 150000}}) {
		const std::int32_t triangle = mesh.locate(water);
		ASSERT_GE(triangle, 0) << water.x;
		EXPECT_FALSE(geometry::nav::terrainTraversable(mesh.triangles()[static_cast<std::size_t>(triangle)])) << "water at " << water.x;
	}
	const std::int32_t dry = mesh.locate({period - 150000, 150000});
	ASSERT_GE(dry, 0);
	EXPECT_TRUE(geometry::nav::terrainTraversable(mesh.triangles()[static_cast<std::size_t>(dry)]));
}

// On the small wrapping sheet the sheet's millimetres jump by the period at the half-width line: a placed obstacle
// astride it keeps its outline one piece, each corner the copy nearest the entity.
TEST(NavInputBuilder, PlacedObstacleAstrideTheHalfWidthLineIsOnePiece) {
	const world::WorldGrid::Scope grid{world::test::smallWrappingSheet()};
	const world::test::TestPoints at{world::test::origin({world::Sheet::Main, world::test::kSmallSheetColumns / 2, 0})};
	assets::CollisionShape		  collision{.type = CollisionShapeType::Rect, .halfExtentsMeters = {1.0F, 1.0F}};
	for (const double east : {-0.4, 0.4}) {
		PlacedEntity			entity;
		const world::WorldPoint point = at(east, 5.0);
		entity.offset				  = assets::ChunkOffset::of(point);
		geometry::Ring outline;
		ASSERT_TRUE(placedObstacleOutline(entity.point(world::WorldGrid::active(), point.chunk()), entity, collision, outline));
		ASSERT_EQ(outline.size(), 4U);
		const auto [lowest, highest] = std::minmax_element(outline.begin(), outline.end(), [](const Vec2i64& a, const Vec2i64& b) { return a.x < b.x; });
		EXPECT_LT(highest->x - lowest->x, 3000) << "one piece, the entity " << east << " m from the line";
		const Vec2i64 middle = sheetMillimeters(point);
		for (const Vec2i64& corner : outline) {
			EXPECT_LT(std::abs(corner.x - middle.x), 1500) << "near the entity";
		}
	}
}

TEST(NavInputBuilder, Water_LakeWithIsland_IslandWalkableLakeBlocked) {
	FakeTerrain			  terrain;
	ChunkTerrainPolygons& c = terrain.at({world::Sheet::Main, 0, 0});
	c.navRings.push_back(terrainRing(box(100, 100, 200, 200), TerrainRingKind::Waterline));
	c.navRings.push_back(terrainRing(box(140, 140, 160, 160, true), TerrainRingKind::Waterline));

	const geometry::nav::PatchableMesh mesh = meshFor(terrain);
	EXPECT_TRUE(walkableAt(mesh, meters(150, 150))) << "the island is land (even depth)";
	EXPECT_FALSE(walkableAt(mesh, meters(120, 150))) << "open lake water blocks";
	EXPECT_TRUE(walkableAt(mesh, meters(90, 150))) << "the shore outside the lake is land";
	EXPECT_FALSE(pathOn(mesh, meters(150, 150), meters(90, 150)).reachable) << "the island is cut off by water";
}

// The lake covers the whole chunk: only the island inside it is land.
TEST(NavInputBuilder, Water_LakeCoveringChunk_OnlyIslandWalkable) {
	FakeTerrain			  terrain;
	ChunkTerrainPolygons& c = terrain.at({world::Sheet::Main, 0, 0});
	c.navRings.push_back(terrainRing(box(0, 0, 512, 512), TerrainRingKind::Waterline));
	c.navRings.push_back(terrainRing(box(240, 240, 270, 270, true), TerrainRingKind::Waterline));

	const geometry::nav::PatchableMesh mesh = meshFor(terrain);
	EXPECT_TRUE(walkableAt(mesh, meters(255, 255)));
	EXPECT_FALSE(walkableAt(mesh, meters(230, 255)));
	EXPECT_FALSE(walkableAt(mesh, meters(280, 280)));
	EXPECT_FALSE(walkableAt(mesh, meters(1, 1)));
}

// Two chunks' navRings meet along x = 512 m with bit-identical border corners, each side
// splitting the border edge at its own extra vertex. In one mesh the coincident edges merge: no floor inside the lake (no gap), and the
// triangles tile both chunks exactly (no sliver, no overlap).
TEST(NavInputBuilder, Water_LakeAcrossChunkBorder_NoGapNoSliver) {
	FakeTerrain terrain;
	terrain.at({world::Sheet::Main, 0, 0}).navRings.push_back(
		terrainRing({meters(470, 230), meters(512, 230), meters(512, 250), meters(512, 290), meters(470, 290)}, TerrainRingKind::Waterline));
	// The east chunk's ring in its own frame, 512 m west of the landing's.
	terrain.at({world::Sheet::Main, 1, 0}).navRings.push_back(
		terrainRing({meters(0, 230), meters(38, 230), meters(38, 290), meters(0, 290), meters(0, 271)}, TerrainRingKind::Waterline));

	const geometry::nav::PatchableMesh mesh	   = meshFor(terrain);
	const Ring						   lake	   = box(470, 230, 550, 290);
	double							   areaMm2 = 0.0;
	forEachLive(mesh, [&](const Ring& tri, const geometry::nav::NavTriangle& t) {
		areaMm2 += signedArea2(tri) / 2.0;
		if (strictlyInside(centroid(tri), lake)) {
			EXPECT_FALSE(geometry::nav::isFloorFace(t)) << "floor inside the lake: a gap at the chunk border";
		}
	});
	EXPECT_NEAR(areaMm2 / 1e6, 2.0 * 512.0 * 512.0, 1e-3) << "triangles must tile both chunks exactly";
	for (double y : {231.0, 250.0, 260.0, 271.0, 289.0}) {
		EXPECT_FALSE(walkableAt(mesh, meters(511.999, y)));
		EXPECT_FALSE(walkableAt(mesh, meters(512.0, y)));
		EXPECT_FALSE(walkableAt(mesh, meters(512.001, y)));
	}
	EXPECT_TRUE(walkableAt(mesh, meters(512, 300)));
	EXPECT_TRUE(pathOn(mesh, meters(500, 310), meters(530, 310)).reachable) << "land crosses the border";
}

// Channel and Pond rings are solid and overlap each other (a confluence) and the Waterline rings
// (a mouth running into a lake, a channel crossing an island). An overlap must never flip parity
// into a walkable hole.
TEST(NavInputBuilder, Water_ConfluenceAndMouthOverlaps_NeverWalkable) {
	FakeTerrain			  terrain;
	ChunkTerrainPolygons& c		 = terrain.at({world::Sheet::Main, 0, 0});
	const Ring			  lake	 = box(200, 200, 300, 300);
	const Ring			  island = box(230, 230, 270, 270);
	const Ring			  trunk	 = box(246, 170, 254, 290); // enters the lake from the south, crosses the island
	const Ring			  feeder = box(220, 180, 250, 186); // joins the trunk south of the lake: a confluence
	const Ring			  pond	 = box(290, 290, 310, 310); // overlaps the lake's corner
	c.navRings.push_back(terrainRing(lake, TerrainRingKind::Waterline));
	c.navRings.push_back(terrainRing(box(230, 230, 270, 270, true), TerrainRingKind::Waterline));
	c.navRings.push_back(terrainRing(trunk, TerrainRingKind::Channel));
	c.navRings.push_back(terrainRing(feeder, TerrainRingKind::Channel));
	c.navRings.push_back(terrainRing(pond, TerrainRingKind::Pond));

	const geometry::nav::PatchableMesh mesh		   = meshFor(terrain);
	int								   islandFloor = 0;
	forEachLive(mesh, [&](const Ring& tri, const geometry::nav::NavTriangle& t) {
		const Vec2i64 p		  = centroid(tri);
		const bool	  inSolid = strictlyInside(p, trunk) || strictlyInside(p, feeder) || strictlyInside(p, pond);
		const bool	  inLake  = strictlyInside(p, lake) && !strictlyInside(p, island);
		if (inSolid || inLake) {
			EXPECT_FALSE(geometry::nav::isFloorFace(t)) << "walkable hole at (" << p.x << ", " << p.y << ")";
		} else if (strictlyInside(p, island) && geometry::nav::isFloorFace(t)) {
			++islandFloor;
		}
	});
	EXPECT_GT(islandFloor, 0) << "the island beside the channel stays land";
	EXPECT_FALSE(walkableAt(mesh, meters(248, 183))) << "the confluence overlap blocks";
	EXPECT_FALSE(walkableAt(mesh, meters(250, 210))) << "the mouth overlap blocks";
	EXPECT_FALSE(walkableAt(mesh, meters(250, 250))) << "the channel across the island blocks";
	EXPECT_FALSE(walkableAt(mesh, meters(295, 295))) << "the pond over the lake corner blocks";
	EXPECT_TRUE(walkableAt(mesh, meters(240, 250)));
	EXPECT_TRUE(walkableAt(mesh, meters(230, 170)));
}

// A river narrows below kFordableWidthM: the wide piece blocks, the fordable piece is a
// cover-only ring, and the two share a straight butt cut. A colonist wades straight across
// the creek, and the creek bed's cover names the ford.
TEST(NavInputBuilder, Water_FordableCreek_WalkableAcrossBlockingPieceBlocks) {
	FakeTerrain			  terrain;
	ChunkTerrainPolygons& c = terrain.at({world::Sheet::Main, 0, 0});
	const Ring wide = {meters(100, 95), meters(150, 95), meters(150, 99.5), meters(150, 100.5), meters(150, 105), meters(100, 105)};
	const Ring creek = {meters(150, 99.5), meters(200, 99.5), meters(200, 100.5), meters(150, 100.5)};
	c.navRings.push_back(terrainRing(wide, TerrainRingKind::Channel));
	c.navRings.push_back(terrainRing(creek, TerrainRingKind::Channel, /*blocksMovement=*/false));

	std::vector<NavInputPolygon> water;
	appendChunkWater(world::ChunkCoordinate{world::Sheet::Main, 0, 0}, c, water);
	ASSERT_EQ(water.size(), 2u);
	EXPECT_EQ(water[0].provenanceId, kProvenanceWater);
	EXPECT_FALSE(water[0].coverOnly);
	EXPECT_EQ(water[1].provenanceId, kProvenanceFord);
	EXPECT_TRUE(water[1].coverOnly) << "the fordable piece tags no face";

	const geometry::nav::PatchableMesh mesh = meshFor(terrain);
	EXPECT_FALSE(walkableAt(mesh, meters(140, 100))) << "the wide river blocks";
	EXPECT_FALSE(walkableAt(mesh, meters(149.9, 100)));
	EXPECT_TRUE(walkableAt(mesh, meters(150.1, 100))) << "just past the butt cut is walkable";
	EXPECT_TRUE(walkableAt(mesh, meters(170, 100))) << "the creek bed is walkable";
	EXPECT_TRUE(faceInFord(mesh, mesh.locate(meters(170, 100)))) << "the creek bed is told from its banks";
	EXPECT_FALSE(faceInFord(mesh, mesh.locate(meters(170, 102))));
	EXPECT_FALSE(faceInFord(mesh, mesh.locate(meters(140, 100)))) << "the blocking piece is water, not a ford";

	const geometry::nav::PathResult across = pathOn(mesh, meters(175, 94), meters(175, 106));
	ASSERT_TRUE(across.reachable);
	EXPECT_LT(pathLengthM(across), 12.5) << "wading straight across, not around";

	const geometry::nav::PathResult around = pathOn(mesh, meters(140, 90), meters(140, 110));
	ASSERT_TRUE(around.reachable);
	EXPECT_GT(pathLengthM(around), 20.0) << "the blocking piece forces the detour to the ford";
}

// A neighbour that was never loaded has no ground: no triangle there, water or land.
TEST(NavInputBuilder, Water_MissingNeighbourHasNoGround) {
	FakeTerrain terrain;
	terrain.at({world::Sheet::Main, 0, 0}).navRings.push_back(terrainRing(box(480, 200, 512, 300), TerrainRingKind::Waterline));

	const geometry::nav::PatchableMesh mesh = meshFor(terrain);
	EXPECT_FALSE(walkableAt(mesh, meters(500, 250)));
	EXPECT_LT(mesh.locate(meters(530, 250)), 0) << "chunk (1,0) was never meshed";
}

// ---------------------------------------------------------------------------
// Placed obstacles
// ---------------------------------------------------------------------------

// Placed obstacle tests register into the global AssetRegistry singleton; clear it before
// and after each so they neither inherit nor leak definitions across the suite.
class NavPlacedObstacleTest : public ::testing::Test {
  protected:
	void SetUp() override { AssetRegistry::Get().clearDefinitions(); }
	void TearDown() override { AssetRegistry::Get().clearDefinitions(); }
};

namespace {
	// Every blocking ring the index's entities give, in its stable order: the index of the chunk at the sheet's zero.
	std::vector<NavInputPolygon> placedObstaclesOf(const SpatialIndex& index, const AssetRegistry& registry) {
		std::vector<NavInputPolygon> out;
		for (const PlacedEntity& e : index.allEntities()) {
			if (std::optional<NavInputPolygon> ring = placedObstacleRing(e.point(world::WorldGrid::active(), world::WorldPoint{}.chunk()), e, registry)) {
				out.push_back(std::move(*ring));
			}
		}
		return out;
	}
} // namespace

TEST_F(NavPlacedObstacleTest, RectEntity_EmitsPaddedQuad) {
	AssetRegistry& reg = AssetRegistry::Get();
	AssetDefinition obstacle;
	obstacle.defName = "Test_NavObstacle";
	obstacle.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.1F, 0.1F}});
	reg.registerTestDefinition(obstacle);

	SpatialIndex index;
	PlacedEntity e;
	e.defName = "Test_NavObstacle";
	e.offset = *assets::ChunkOffset::fromMeters({10.0, 20.0});
	e.scale = 1.0F;
	index.insert(e);

	std::vector<NavInputPolygon> polys = placedObstaclesOf(index, reg);
	ASSERT_EQ(polys.size(), 1u);
	EXPECT_TRUE(polys[0].blocked);
	EXPECT_EQ(polys[0].provenanceId, kProvenancePlaced);
	EXPECT_EQ(polys[0].ring.size(), 4u);
	EXPECT_TRUE(isCcw(polys[0].ring));

	// Centroid at the entity position (10,20) m -> (10000, 20000) mm.
	std::int64_t cx = 0;
	std::int64_t cy = 0;
	for (const Vec2i64& v : polys[0].ring) {
		cx += v.x;
		cy += v.y;
	}
	cx /= static_cast<std::int64_t>(polys[0].ring.size());
	cy /= static_cast<std::int64_t>(polys[0].ring.size());
	EXPECT_NEAR(static_cast<double>(cx), 10000.0, 1.0);
	EXPECT_NEAR(static_cast<double>(cy), 20000.0, 1.0);

	// Axis-aligned square: half-extent 0.1 m + 50 mm pad = 150 mm each axis.
	for (const Vec2i64& v : polys[0].ring) {
		EXPECT_EQ(std::llabs(v.x - cx), 150);
		EXPECT_EQ(std::llabs(v.y - cy), 150);
	}
}

// A rotated entity turns the rect into an oriented quad (OBB): the 4 corners are
// the rotated rect, not an axis-aligned box.
TEST_F(NavPlacedObstacleTest, RectEntity_RotationProducesOrientedQuad) {
	AssetRegistry& reg = AssetRegistry::Get();
	AssetDefinition obstacle;
	obstacle.defName = "Test_NavRotObstacle";
	obstacle.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.5F, 0.2F}}); // non-square so rotation is visible
	reg.registerTestDefinition(obstacle);

	SpatialIndex index;
	PlacedEntity e;
	e.defName  = "Test_NavRotObstacle";
	e.offset   = *assets::ChunkOffset::fromMeters({10.0, 20.0});
	e.scale	   = 1.0F;
	e.rotation = 3.14159265358979323846F / 4.0F; // 45 degrees
	index.insert(e);

	std::vector<NavInputPolygon> polys = placedObstaclesOf(index, reg);
	ASSERT_EQ(polys.size(), 1u);
	ASSERT_EQ(polys[0].ring.size(), 4u);
	EXPECT_TRUE(isCcw(polys[0].ring));

	std::int64_t cx = 0;
	std::int64_t cy = 0;
	for (const Vec2i64& v : polys[0].ring) {
		cx += v.x;
		cy += v.y;
	}
	cx /= 4;
	cy /= 4;

	// Padded half-extents: hx = 0.55 m, hy = 0.25 m -> 550 mm, 250 mm. Under a 45
	// degree rotation the local axis-aligned corner offsets map to the rotated
	// frame; check each emitted corner matches the analytically rotated corner.
	const double				 padHx = 550.0;
	const double				 padHy = 250.0;
	const double				 c45   = std::cos(static_cast<double>(e.rotation));
	const double				 s45   = std::sin(static_cast<double>(e.rotation));
	const std::array<std::pair<double, double>, 4> local = {
		std::make_pair(-padHx, -padHy), {padHx, -padHy}, {padHx, padHy}, {-padHx, padHy}};

	// Not axis-aligned: a rotated non-square rect has corners off both axes.
	bool anyOffAxis = false;
	for (const Vec2i64& v : polys[0].ring) {
		if (std::llabs(v.x - cx) != 0 && std::llabs(v.y - cy) != 0) {
			anyOffAxis = true;
		}
	}
	EXPECT_TRUE(anyOffAxis) << "rotated rect should not be axis-aligned";

	// Each emitted corner equals some rotated local corner (order preserved).
	for (std::size_t i = 0; i < 4; ++i) {
		const double rx = local[i].first * c45 - local[i].second * s45;
		const double ry = local[i].first * s45 + local[i].second * c45;
		EXPECT_NEAR(static_cast<double>(polys[0].ring[i].x - cx), rx, 2.0);
		EXPECT_NEAR(static_cast<double>(polys[0].ring[i].y - cy), ry, 2.0);
	}
}

TEST_F(NavPlacedObstacleTest, NoCollision_EmitsNothing) {
	AssetRegistry& reg = AssetRegistry::Get();
	AssetDefinition noCollision;
	noCollision.defName = "Test_NavNoCollision";
	// collision defaults to None.
	reg.registerTestDefinition(noCollision);

	SpatialIndex index;
	PlacedEntity e;
	e.defName = "Test_NavNoCollision";
	e.offset = *assets::ChunkOffset::fromMeters({5.0, 5.0});
	index.insert(e);

	EXPECT_TRUE(placedObstaclesOf(index, reg).empty());
}

// ---------------------------------------------------------------------------
// Walls
// ---------------------------------------------------------------------------

class NavWallTest : public ::testing::Test {
  protected:
	void SetUp() override {
		ConstructionRegistry::Get().clear();
		ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder()));
	}
	void TearDown() override { ConstructionRegistry::Get().clear(); }
};

TEST_F(NavWallTest, SingleHorizontalSegment_OneBandWithSegmentProvenance) {
	ConstructionWorld cw;
	SegmentId id = buildWall(cw, {0, 0}, {4000, 0});

	std::vector<NavInputPolygon> polys;
	std::vector<DoorPortal>		 doors;
	extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), polys, doors);

	ASSERT_EQ(polys.size(), 1u);
	EXPECT_TRUE(polys[0].blocked);
	EXPECT_EQ(polys[0].provenanceId, static_cast<std::int64_t>(id));
	EXPECT_TRUE(doors.empty());
	// 4 m long, 0.2 m thick (Standard) -> 0.8 m^2.
	EXPECT_NEAR(areaSqMeters(polys[0].ring), 0.8, 1e-3);
}

TEST_F(NavWallTest, LShape_TwoBandsPlusJunction_AreasSumToUnion) {
	ConstructionWorld cw;
	SegmentId a = buildWall(cw, {0, 0}, {4000, 0});
	SegmentId b = buildWall(cw, {4000, 0}, {4000, 3000});

	std::vector<NavInputPolygon> polys;
	std::vector<DoorPortal>		 doors;
	extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), polys, doors);

	// Two trimmed wall bands plus one junction polygon, last. The junction is tagged with the
	// corner vertex and lists both walls as its blocker group, so belief sees it with either.
	ASSERT_EQ(polys.size(), 3u);
	double total = 0.0;
	for (const auto& p : polys) {
		EXPECT_TRUE(p.blocked);
		EXPECT_EQ(p.openingId, geometry::nav::kNoOpening);
		total += areaSqMeters(p.ring);
	}
	EXPECT_EQ(polys[0].provenanceId, static_cast<std::int64_t>(a));
	EXPECT_EQ(polys[1].provenanceId, static_cast<std::int64_t>(b));
	EXPECT_EQ(polys[2].provenanceId, junctionTag(cw.vertexAt(construction::test::at({4000, 0}))));
	std::vector<std::int64_t> group = polys[2].blockerGroup;
	std::sort(group.begin(), group.end());
	EXPECT_EQ(group, (std::vector<std::int64_t>{static_cast<std::int64_t>(a), static_cast<std::int64_t>(b)}));
	// 4 m and 3 m walls at 0.2 m thick: 0.8 + 0.6 = 1.4 m^2. resolveWallBands trims
	// each band back from the shared corner and fills the gap with the junction
	// polygon so the pieces tile with no overlap and no gap; the total therefore
	// equals the two full bands' area (the corner is counted exactly once). Allow a
	// small tolerance for mm rounding of the offset corners.
	EXPECT_NEAR(total, 1.4, 0.02);
}

namespace {

	struct PlanarPoint {
		double x = 0.0;
		double y = 0.0;
	};

	PlanarPoint planar(Vec2i64 p) {
		return {static_cast<double>(p.x), static_cast<double>(p.y)};
	}

	double crossOf(PlanarPoint origin, PlanarPoint a, PlanarPoint b) {
		return (a.x - origin.x) * (b.y - origin.y) - (a.y - origin.y) * (b.x - origin.x);
	}

	// Convex hull, counter-clockwise (monotone chain).
	std::vector<PlanarPoint> convexHull(std::vector<PlanarPoint> points) {
		std::sort(points.begin(), points.end(), [](PlanarPoint l, PlanarPoint r) { return l.x != r.x ? l.x < r.x : l.y < r.y; });
		std::vector<PlanarPoint> hull(points.size() * 2);
		std::size_t				 count = 0;
		for (std::size_t i = 0; i < points.size(); ++i) {
			while (count >= 2 && crossOf(hull[count - 2], hull[count - 1], points[i]) <= 0.0) {
				--count;
			}
			hull[count++] = points[i];
		}
		for (std::size_t i = points.size() - 1, lower = count + 1; i-- > 0;) {
			while (count >= lower && crossOf(hull[count - 2], hull[count - 1], points[i]) <= 0.0) {
				--count;
			}
			hull[count++] = points[i];
		}
		hull.resize(count > 0 ? count - 1 : 0);
		return hull;
	}

	double distanceToSegment(PlanarPoint p, PlanarPoint a, PlanarPoint b) {
		const double dx = b.x - a.x;
		const double dy = b.y - a.y;
		const double lengthSquared = dx * dx + dy * dy;
		const double t = lengthSquared > 0.0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / lengthSquared, 0.0, 1.0) : 0.0;
		return std::hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
	}

	// Distance from p to a counter-clockwise convex polygon, zero inside it.
	double distanceToConvex(PlanarPoint p, const std::vector<PlanarPoint>& polygon) {
		bool   inside = true;
		double nearest = 1e300;
		for (std::size_t i = 0; i < polygon.size(); ++i) {
			const PlanarPoint& a = polygon[i];
			const PlanarPoint& b = polygon[(i + 1) % polygon.size()];
			inside = inside && crossOf(a, b, p) >= 0.0;
			nearest = std::min(nearest, distanceToSegment(p, a, b));
		}
		return inside ? 0.0 : nearest;
	}

	struct WallSpec {
		Vec2i64		a;
		Vec2i64		b;
		std::string thickness;
	};

	// Wall polygons nav receives for `walls`, all built, checked against the walls'
	// own footprints: each plain band (its centreline offset by half its thickness,
	// flat caps), plus at `joint` the hull of every band's cap there and, where two
	// walls form a corner, the apex their outer faces meet at. Every point more
	// than 2 mm inside a band must be covered, densely near the joint where a gap
	// would open (every millimetre within `millimetreReachMm` of it), and nothing
	// nav blocks may lie more than `overreachMm` outside those shapes.
	void expectObstaclesCoverFootprints(const std::vector<WallSpec>& walls, Vec2i64 joint, double overreachMm = 2.0,
										std::int64_t millimetreReachMm = 0) {
		static constexpr double kToleranceMm = 2.0;

		ConstructionWorld cw;
		for (const WallSpec& spec : walls) {
			buildWall(cw, spec.a, spec.b, spec.thickness);
		}
		std::vector<NavInputPolygon> polys;
		std::vector<DoorPortal>		 doors;
		extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), polys, doors);
		ASSERT_FALSE(polys.empty());

		const PlanarPoint				jointPoint = planar(joint);
		std::vector<std::vector<PlanarPoint>> bands;
		std::vector<PlanarPoint>		jointShape;
		std::vector<PlanarPoint>		awayFromJoint;
		std::vector<PlanarPoint>		leftOffsets;
		double							largestHalf = 0.0;
		for (const WallSpec& spec : walls) {
			const double half = static_cast<double>(ConstructionRegistry::Get().getThicknessPreset("Wood", spec.thickness)->halfThicknessMm);
			largestHalf = std::max(largestHalf, half);
			const PlanarPoint a = planar(spec.a);
			const PlanarPoint b = planar(spec.b);
			const double	  length = std::hypot(b.x - a.x, b.y - a.y);
			const PlanarPoint left{-(b.y - a.y) / length * half, (b.x - a.x) / length * half};
			bands.push_back({{a.x - left.x, a.y - left.y}, {b.x - left.x, b.y - left.y}, {b.x + left.x, b.y + left.y}, {a.x + left.x, a.y + left.y}});
			jointShape.push_back({jointPoint.x - left.x, jointPoint.y - left.y});
			jointShape.push_back({jointPoint.x + left.x, jointPoint.y + left.y});
			const PlanarPoint farEnd = spec.a == joint ? b : a;
			awayFromJoint.push_back({farEnd.x - jointPoint.x, farEnd.y - jointPoint.y});
			leftOffsets.push_back(left);
		}
		if (walls.size() == 2) {
			// The miter apex, where the two outer faces (each on the side away from
			// the other wall) cross, when the junction could reach it.
			std::array<PlanarPoint, 2> outerFace;
			for (std::size_t wall = 0; wall < 2; ++wall) {
				const PlanarPoint& left = leftOffsets[wall];
				const PlanarPoint& other = awayFromJoint[1 - wall];
				const double	   side = left.x * other.x + left.y * other.y;
				outerFace[wall] = side < 0.0 ? PlanarPoint{jointPoint.x + left.x, jointPoint.y + left.y}
											 : PlanarPoint{jointPoint.x - left.x, jointPoint.y - left.y};
			}
			const PlanarPoint& first = awayFromJoint[0];
			const PlanarPoint& second = awayFromJoint[1];
			const double	   denominator = first.x * second.y - first.y * second.x;
			if (std::abs(denominator) > 1e-9) {
				const double along =
					((outerFace[1].x - outerFace[0].x) * second.y - (outerFace[1].y - outerFace[0].y) * second.x) / denominator;
				const PlanarPoint apex{outerFace[0].x + first.x * along, outerFace[0].y + first.y * along};
				if (std::hypot(apex.x - jointPoint.x, apex.y - jointPoint.y) <= geometry::kDefaultMiterLimit * largestHalf) {
					jointShape.push_back(apex);
				}
			}
		}
		std::vector<std::vector<PlanarPoint>> allowed = bands;
		allowed.push_back(convexHull(jointShape));

		auto distanceOutside = [&](PlanarPoint p) {
			double nearest = 1e300;
			for (const auto& shape : allowed) {
				nearest = std::min(nearest, distanceToConvex(p, shape));
			}
			return nearest;
		};
		auto covered = [&](Vec2i64 p) {
			for (const auto& poly : polys) {
				if (geometry::pointInPolygon(p, poly.ring) != geometry::PointInPolygon::Outside) {
					return true;
				}
			}
			return false;
		};
		auto strictlyBlocked = [&](Vec2i64 p) {
			for (const auto& poly : polys) {
				if (geometry::pointInPolygon(p, poly.ring) == geometry::PointInPolygon::Inside) {
					return true;
				}
			}
			return false;
		};

		for (const auto& poly : polys) {
			EXPECT_TRUE(poly.blocked);
			for (const Vec2i64& vertex : poly.ring) {
				EXPECT_LE(distanceOutside(planar(vertex)), overreachMm) << "obstacle vertex (" << vertex.x << ", " << vertex.y << ") outside the walls";
			}
		}

		int uncovered = 0;
		int overreach = 0;
		auto sample = [&](Vec2i64 p) {
			const PlanarPoint point = planar(p);
			bool			  deepInBand = false;
			for (const auto& band : bands) {
				if (distanceToConvex(point, band) == 0.0) {
					double toEdge = 1e300;
					for (std::size_t i = 0; i < band.size(); ++i) {
						toEdge = std::min(toEdge, distanceToSegment(point, band[i], band[(i + 1) % band.size()]));
					}
					deepInBand = deepInBand || toEdge > kToleranceMm;
				}
			}
			if (deepInBand && !covered(p)) {
				++uncovered;
			}
			if (strictlyBlocked(p) && distanceOutside(point) > overreachMm) {
				++overreach;
			}
		};
		// Coarse over every wall, fine around the joint.
		std::int64_t minX = joint.x;
		std::int64_t minY = joint.y;
		std::int64_t maxX = joint.x;
		std::int64_t maxY = joint.y;
		for (const auto& band : bands) {
			for (const PlanarPoint& corner : band) {
				minX = std::min(minX, static_cast<std::int64_t>(std::floor(corner.x)) - 20);
				minY = std::min(minY, static_cast<std::int64_t>(std::floor(corner.y)) - 20);
				maxX = std::max(maxX, static_cast<std::int64_t>(std::ceil(corner.x)) + 20);
				maxY = std::max(maxY, static_cast<std::int64_t>(std::ceil(corner.y)) + 20);
			}
		}
		for (std::int64_t y = minY; y <= maxY; y += 10) {
			for (std::int64_t x = minX; x <= maxX; x += 10) {
				sample({x, y});
			}
		}
		const std::int64_t reach = static_cast<std::int64_t>(geometry::kDefaultMiterLimit * largestHalf) + 50;
		for (std::int64_t y = joint.y - reach; y <= joint.y + reach; y += 2) {
			for (std::int64_t x = joint.x - reach; x <= joint.x + reach; x += 2) {
				sample({x, y});
			}
		}
		for (std::int64_t y = joint.y - millimetreReachMm; y <= joint.y + millimetreReachMm; ++y) {
			for (std::int64_t x = joint.x - millimetreReachMm; x <= joint.x + millimetreReachMm; ++x) {
				sample({x, y});
			}
		}
		EXPECT_EQ(uncovered, 0) << "sample points inside a wall that nav leaves open";
		EXPECT_EQ(overreach, 0) << "sample points nav blocks outside the walls";
	}

} // namespace

TEST_F(NavWallTest, LShapeOfTwoThicknesses_CoversBothFootprints) {
	expectObstaclesCoverFootprints({{{0, 0}, {2000, 0}, "Light"}, {{2000, 0}, {2000, 2000}, "Heavy"}}, {2000, 0});
}

TEST_F(NavWallTest, ObtuseCorner_CoversBothFootprints) {
	// 135 degrees between the walls.
	expectObstaclesCoverFootprints({{{0, 0}, {2000, 0}, "Standard"}, {{2000, 0}, {3414, 1414}, "Standard"}}, {2000, 0});
}

TEST_F(NavWallTest, TJunction_CoversAllThreeFootprints) {
	expectObstaclesCoverFootprints(
		{{{0, 0}, {2000, 0}, "Heavy"}, {{2000, 0}, {4000, 0}, "Heavy"}, {{2000, 0}, {2000, 2000}, "Standard"}}, {2000, 0}
	);
}

TEST_F(NavWallTest, NearStraightLightIntoHeavy_CoversBothFootprints) {
	// About 3 degrees off straight. The step cuts the Light band 5 mm short of the
	// joint; its outer edge runs from the Light face at the joint to the Heavy
	// cap's corner, leaving a sliver about 1.4 mm deep outside both walls. The
	// step lies within the Heavy half thickness of the joint, sampled there every
	// millimetre so a sliver deeper than the tolerance cannot fall between samples.
	expectObstaclesCoverFootprints({{{0, 0}, {2000, 0}, "Light"}, {{2000, 0}, {3997, 105}, "Heavy"}}, {2000, 0}, 2.0, 200);
}

TEST_F(NavWallTest, BlueprintSegment_EmitsNothing) {
	ConstructionWorld cw;
	SegmentCommitResult r = cw.commitSegment(construction::test::at({0, 0}), construction::test::at({4000, 0}), "Wood", "Standard", kInvalidFoundation, cw.version());
	ASSERT_TRUE(r.ok());
	// Leave state at Blueprint (do not mark Built).

	std::vector<NavInputPolygon> polys;
	std::vector<DoorPortal>		 doors;
	extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), polys, doors);
	EXPECT_TRUE(polys.empty());
	EXPECT_TRUE(doors.empty());
}

// ---------------------------------------------------------------------------
// Doors / windows
// ---------------------------------------------------------------------------

TEST_F(NavWallTest, Door_EmitsFullFootprintWithTaggedDoorSpan) {
	ConstructionWorld cw;
	SegmentId id = buildWall(cw, {0, 0}, {4000, 0});
	OpeningId op = cw.addOpening(id, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(op, construction::kInvalidOpening);
	ASSERT_TRUE(cw.setOpeningState(op, FoundationState::Built));

	std::vector<NavInputPolygon> polys;
	std::vector<DoorPortal>		 doors;
	extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), polys, doors);

	// The gap is no longer physically cut: the wall is now its FULL band footprint,
	// split into two SOLID flank spans (openingId == kNoOpening) and one PATHABLE door
	// span (openingId == op). Belief gating happens at query time, not here. The
	// solid spans block when the wall is known; the door span passes in truth and when
	// the agent knows the opening.
	int solid = 0;
	int doorSpans = 0;
	for (const auto& p : polys) {
		if (p.provenanceId != static_cast<std::int64_t>(id)) {
			continue;
		}
		if (p.openingId == static_cast<std::int64_t>(op)) {
			++doorSpans;
		} else {
			EXPECT_EQ(p.openingId, geometry::nav::kNoOpening);
			++solid;
		}
	}
	EXPECT_EQ(solid, 2) << "two solid flanks flank the door";
	EXPECT_EQ(doorSpans, 1) << "one door-span sub-polygon tagged with the opening";

	ASSERT_EQ(doors.size(), 1u);
	EXPECT_EQ(doors[0].openingId, static_cast<std::int64_t>(op));
	EXPECT_EQ(doors[0].clearWidthMm, ConstructionRegistry::Get().getOpeningType("Door")->widthMm);
	// Jamb points straddle the centerline gap (~0.9 m apart along the wall).
	const double gap = std::sqrt(std::pow(static_cast<double>(doors[0].a.x - doors[0].b.x), 2) +
								 std::pow(static_cast<double>(doors[0].a.y - doors[0].b.y), 2));
	EXPECT_NEAR(gap, 900.0, 5.0);
}

TEST_F(NavWallTest, Window_LeavesBandSolidEmitsZeroWidthPortal) {
	ConstructionWorld cw;
	SegmentId id = buildWall(cw, {0, 0}, {4000, 0});
	OpeningId op = cw.addOpening(id, 0.5F, "Window", "Wood", "Regular");
	ASSERT_NE(op, construction::kInvalidOpening);
	ASSERT_TRUE(cw.setOpeningState(op, FoundationState::Built));

	std::vector<NavInputPolygon> polys;
	std::vector<DoorPortal>		 doors;
	extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), polys, doors);

	int solid = 0;
	for (const auto& p : polys) {
		if (p.provenanceId == static_cast<std::int64_t>(id)) {
			++solid;
		}
	}
	EXPECT_EQ(solid, 1); // band stays whole
	ASSERT_EQ(doors.size(), 1u);
	EXPECT_EQ(doors[0].clearWidthMm, 0); // window tagged not-pathable
}

// Walls some corner of has no room, far from a room with a door, leave the room's polygons,
// junctions included, as they are without it.
TEST_F(NavWallTest, AJoinWithNoRoomElsewhere_LeavesRoomPolygonsUnchanged) {
	auto buildDoorRoom = [](ConstructionWorld& cw) {
		const SegmentId south = buildWall(cw, {0, 0}, {4000, 0});
		buildWall(cw, {4000, 0}, {4000, 3000});
		buildWall(cw, {4000, 3000}, {0, 3000});
		buildWall(cw, {0, 3000}, {0, 0});
		const OpeningId op = cw.addOpening(south, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(op, construction::kInvalidOpening);
		ASSERT_TRUE(cw.setOpeningState(op, FoundationState::Built));
	};
	auto polygonsOf = [](const ConstructionWorld& cw) {
		std::vector<NavInputPolygon> polys;
		std::vector<DoorPortal>		 doors;
		extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), polys, doors);
		std::vector<std::tuple<std::int64_t, std::int64_t, Ring>> keys;
		for (const NavInputPolygon& polygon : polys) {
			keys.emplace_back(polygon.provenanceId, polygon.openingId, polygon.ring);
		}
		std::sort(keys.begin(), keys.end());
		return keys;
	};

	ConstructionWorld alone;
	buildDoorRoom(alone);
	ConstructionWorld beside;
	buildDoorRoom(beside);
	// Two sharp corners round a 50 mm wall, too short for them.
	std::vector<geometry::WallSegment> tooShort = {
		{{19000, 500}, {20000, 0}, 150}, {{20000, 0}, {20050, 0}, 150}, {{20050, 0}, {21050, 500}, 150}};
	ASSERT_NE(geometry::resolveWallBands(tooShort, geometry::kDefaultMiterLimit).status, geometry::OffsetStatus::Ok);
	std::set<std::int64_t> roomTags;
	for (const construction::WallSegment& wall : beside.segments()) {
		roomTags.insert(static_cast<std::int64_t>(wall.id));
		roomTags.insert(junctionTag(wall.v0));
		roomTags.insert(junctionTag(wall.v1));
	}
	for (const geometry::WallSegment& wall : tooShort) {
		buildWall(beside, wall.a, wall.b, "Heavy");
	}

	auto roomPart = polygonsOf(beside);
	std::erase_if(roomPart, [&](const auto& key) { return !roomTags.contains(std::get<0>(key)); });
	const auto roomAlone = polygonsOf(alone);
	EXPECT_EQ(roomPart, roomAlone);
	EXPECT_EQ(roomAlone.size(), 10u) << "four bands, the door wall in three spans, and four junctions";
}

// ---------------------------------------------------------------------------
// Border
// ---------------------------------------------------------------------------

TEST(NavInputBuilder, Border_CcwRectangleUnblocked) {
	NavInputPolygon b = borderRing({0, 0}, {10000, 8000});
	EXPECT_FALSE(b.blocked);
	EXPECT_EQ(b.provenanceId, kProvenanceBorder);
	ASSERT_EQ(b.ring.size(), 4u);
	EXPECT_TRUE(isCcw(b.ring));
	EXPECT_NEAR(areaSqMeters(b.ring), 80.0, 1e-6);
}

// ---------------------------------------------------------------------------
// End-to-end: extract -> build -> path query
// ---------------------------------------------------------------------------

class NavEndToEndTest : public ::testing::Test {
  protected:
	void SetUp() override {
		ConstructionRegistry::Get().clear();
		ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder()));
	}
	void TearDown() override { ConstructionRegistry::Get().clear(); }

	// A 4x3 m room of built walls with the south wall hosting an opening at t=0.5.
	// `pathable` chooses Door vs Window (window => no passage).
	NavMeshInput buildRoom(bool withDoor, bool pathableOpening) {
		ConstructionWorld cw;
		SegmentId south = buildWall(cw, {0, 0}, {4000, 0});
		buildWall(cw, {4000, 0}, {4000, 3000});
		buildWall(cw, {4000, 3000}, {0, 3000});
		buildWall(cw, {0, 3000}, {0, 0});
		if (withDoor) {
			OpeningId op = cw.addOpening(south, 0.5F, pathableOpening ? "Door" : "Window", "Wood", "Regular");
			EXPECT_NE(op, construction::kInvalidOpening);
			EXPECT_TRUE(cw.setOpeningState(op, FoundationState::Built));
		}

		NavMeshInput input;
		input.polygons.push_back(borderRing({-2000, -2000}, {6000, 5000}));
		extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), input.polygons, input.doors);
		return input;
	}
};

TEST_F(NavEndToEndTest, BuildsNonEmptyMeshAndDoorPathSucceeds) {
	NavMeshInput input = buildRoom(/*withDoor=*/true, /*pathableOpening=*/true);
	NavMesh mesh = geometry::nav::buildNavMesh(input);
	ASSERT_FALSE(mesh.triangles.empty());

	// Outside the room (below the south wall) to inside (room center). Agent radius
	// 0.3 m fits the 0.9 m door.
	const Vec2i64 outside{2000, -1000};
	const Vec2i64 inside{2000, 1500};
	geometry::nav::PathResult path = geometry::nav::pathThrough(mesh, outside, inside, 300);
	EXPECT_TRUE(path.reachable);
}

// A wall leaning off the north wall 0.25 m from the room's corner leaves a piece with no room for its corners. The
// south wall takes a door as it did, the door opens, and the walls still stand (WOR-1544).
TEST_F(NavEndToEndTest, ARoomWithNoRoomForACornerStillTakesADoor) {
	for (const bool withDoor : {true, false}) {
		ConstructionWorld cw;
		const SegmentId	  south = buildWall(cw, {0, 0}, {4000, 0});
		buildWall(cw, {4000, 0}, {4000, 3000});
		buildWall(cw, {4000, 3000}, {0, 3000});
		buildWall(cw, {0, 3000}, {0, 0});
		buildWall(cw, {3750, 3000}, {4811, 4061});
		const std::optional<construction::OpeningRange> range = construction::openingRange(cw, south, 0.9, 0.3);
		ASSERT_TRUE(range.has_value());
		EXPECT_TRUE(range->fits());
		OpeningId door = construction::kInvalidOpening;
		if (withDoor) {
			door = cw.addOpening(south, 0.5F, "Door", "Wood", "Regular");
			ASSERT_NE(door, construction::kInvalidOpening);
			ASSERT_TRUE(cw.setOpeningState(door, FoundationState::Built));
		}
		NavMeshInput input;
		input.polygons.push_back(borderRing({-2000, -2000}, {6000, 5000}));
		extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), input.polygons, input.doors);
		const auto spans = std::ranges::count_if(input.polygons, [door](const NavInputPolygon& polygon) {
			return polygon.openingId == static_cast<std::int64_t>(door);
		});
		EXPECT_EQ(spans, withDoor ? 1 : 0);
		const NavMesh mesh = geometry::nav::buildNavMesh(input);
		EXPECT_EQ(geometry::nav::pathThrough(mesh, {2000, -1000}, {2000, 1500}, 300).reachable, withDoor);
	}
}

// Two walls of different thickness a few degrees off straight, each with a door, were cut clear of the doors while a
// third wall stood at their join (WOR-1544). With the third wall not built yet, or built and removed, their corner
// still stays out of both doors, in nav's walls, in the drawn ones, in what an item may not stand on, and to sight.
TEST_F(NavEndToEndTest, NoCornerReachesIntoADoorWhileAThirdWallIsMissing) {
	const Vec2i64 join{439, 2588};
	for (const bool removed : {false, true}) {
		ConstructionWorld		cw;
		const SegmentId			light = buildWall(cw, join, {-1570, 1784}, "Light");
		const SegmentId			heavy = buildWall(cw, join, {1862, 3409}, "Heavy");
		const SegmentId			third = buildWall(cw, {2317, 502}, join, "Light");
		std::vector<OpeningId>	doors;
		for (const auto& [wall, t] : {std::pair{light, 0.6534F}, std::pair{heavy, 0.5436F}}) {
			doors.push_back(cw.addOpening(wall, t, "Door", "Wood", "Regular"));
			ASSERT_NE(doors.back(), construction::kInvalidOpening);
			ASSERT_TRUE(cw.setOpeningState(doors.back(), FoundationState::Built));
		}
		if (removed) {
			ASSERT_TRUE(cw.removeSegment(third));
		} else {
			cw.setSegmentState(third, FoundationState::Blueprint);
		}

		NavMeshInput input;
		extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), input.polygons, input.doors);
		for (std::size_t door = 0; door < doors.size(); ++door) {
			const double thickness = door == 0 ? 0.15 : 0.30;
			const auto	 span = std::ranges::find(input.polygons, static_cast<std::int64_t>(doors[door]), &NavInputPolygon::openingId);
			ASSERT_NE(span, input.polygons.end());
			EXPECT_NEAR(areaSqMeters(span->ring), 0.9 * thickness, 0.002) << "the whole of door " << door << " is open";
		}

		const std::vector<construction::WallGraphShape> shapes =
			construction::wallGraphShapes(cw, construction::piecesInReach(cw, construction::test::landingFrame()), 0.0);
		ASSERT_EQ(shapes.size(), 1u);
		for (std::size_t wall = 0; wall < 2; ++wall) {
			const construction::OpeningGaps gaps = construction::openingGaps(cw, *cw.getSegment(shapes[0].segments[wall]), {});
			ASSERT_EQ(gaps.gaps.size(), 1u);
			EXPECT_LE(shapes[0].bands.trimAtA[wall], gaps.gaps.front().fromMm);
		}

		// The outline an item is kept off, and sight's, along each door 20 mm from its jambs: only its own wall's band
		// is over the first, whole across its openings, and the second has a gap there from face to face.
		const std::vector<std::vector<glm::vec2>> outlines =
			construction::wallOutlines(cw, construction::test::landingFrame(), construction::WallsOf::Built);
		ecs::GeometryIndex sight;
		sight.setConstructionWorld(&cw);
		sight.rebuildIfStale();
		std::vector<geometry::OccluderSegment> occluders;
		sight.queryOccluders(join, 20000, occluders);
		ASSERT_FALSE(occluders.empty());
		for (const auto& [segment, door] : {std::pair{light, doors[0]}, std::pair{heavy, doors[1]}}) {
			const construction::WallSegment& wall = *cw.getSegment(segment);
			const Vec2i64					 start = construction::test::millimeters(cw.getVertex(wall.v0)->point);
			const Vec2i64					 end = construction::test::millimeters(cw.getVertex(wall.v1)->point);
			const geometry::WallGap			 gap = construction::openingGaps(cw, wall, {}).gaps.front();
			for (const std::int64_t along : {gap.fromMm + 20, gap.toMm - 20}) {
				const Vec2i64 middle = construction::pointAlong(start, end, along);
				const Vec2i64 left	 = middle + construction::pointAlong({0, 0}, {start.y - end.y, end.x - start.x}, 1000);
				const Vec2i64 right	 = middle - (left - middle);
				EXPECT_TRUE(std::ranges::none_of(occluders, [&](const geometry::OccluderSegment& edge) {
					return geometry::intersectSegments(left, right, edge.a, edge.b).relation != geometry::SegmentRelation::Disjoint;
				})) << "door " << door << " " << along << " mm along is open to sight";
			}
			for (const std::int64_t side : {-1, 1}) {
				const std::int64_t half	  = construction::halfThicknessMm(wall);
				const Vec2i64	   middle = construction::pointAlong(start, end, gap.fromMm + 20);
				const Vec2i64	   inBand = middle + construction::pointAlong({0, 0}, {side * (start.y - end.y), side * (end.x - start.x)}, half - 20);
				const auto		   over	  = std::ranges::count_if(outlines, [&](const std::vector<glm::vec2>& outline) {
					Ring ring;
					for (const glm::vec2 corner : outline) {
						ring.push_back({std::llround(static_cast<double>(corner.x) * 1000.0), std::llround(static_cast<double>(corner.y) * 1000.0)});
					}
					return geometry::pointInPolygon(inBand, ring) != geometry::PointInPolygon::Outside;
				});
				EXPECT_EQ(over, 1) << "door " << door << ": its wall's band alone, no corner";
			}
		}
	}
}

TEST_F(NavEndToEndTest, WindowBlocksPath) {
	NavMeshInput input = buildRoom(/*withDoor=*/true, /*pathableOpening=*/false);
	NavMesh mesh = geometry::nav::buildNavMesh(input);
	ASSERT_FALSE(mesh.triangles.empty());

	const Vec2i64 outside{2000, -1000};
	const Vec2i64 inside{2000, 1500};
	geometry::nav::PathResult path = geometry::nav::pathThrough(mesh, outside, inside, 300);
	EXPECT_FALSE(path.reachable); // a window is solid wall to pathing
}

namespace {

	bool pathCrosses(const geometry::nav::PathResult& path, Vec2i64 from, Vec2i64 to) {
		for (std::size_t i = 0; i + 1 < path.points.size(); ++i) {
			if (geometry::intersectSegments(path.points[i], path.points[i + 1], from, to).relation == geometry::SegmentRelation::ProperCrossing) {
				return true;
			}
		}
		return false;
	}

	bool pathEntersRing(const geometry::nav::PathResult& path, const Ring& ring) {
		for (std::size_t i = 0; i < ring.size(); ++i) {
			for (std::size_t k = 0; k + 1 < path.points.size(); ++k) {
				const geometry::SegmentRelation relation =
					geometry::intersectSegments(path.points[k], path.points[k + 1], ring[i], ring[(i + 1) % ring.size()]).relation;
				if (relation == geometry::SegmentRelation::ProperCrossing || relation == geometry::SegmentRelation::CollinearOverlap) {
					return true;
				}
			}
		}
		return false;
	}

} // namespace

// Two rooms sharing a wall drawn with the first room, so the shared wall has the lower id at both
// of its T junctions with the outer walls. Doors in the first room's north wall and in the shared
// wall. A colonist south of the far room who knows the outer walls and the outer door, but not the
// shared wall behind them, is routed in through the outer door, never through a T, on a mesh built
// whole and on one patched from the same rings.
TEST_F(NavEndToEndTest, BeliefRoutesIntoRoomBehindSharedWallByItsDoor) {
	ConstructionWorld cw;
	const SegmentId	  firstNorth  = buildWall(cw, meters(25, 2), meters(28, 2));
	const SegmentId	  shared	  = buildWall(cw, meters(28, 2), meters(28, 7));
	const SegmentId	  firstSouth  = buildWall(cw, meters(28, 7), meters(25, 7));
	const SegmentId	  firstWest	  = buildWall(cw, meters(25, 7), meters(25, 2));
	const SegmentId	  secondNorth = buildWall(cw, meters(28, 2), meters(31, 2));
	const SegmentId	  secondEast  = buildWall(cw, meters(31, 2), meters(31, 7));
	const SegmentId	  secondSouth = buildWall(cw, meters(31, 7), meters(28, 7));
	OpeningId		  doors[2]	  = {};
	const SegmentId	  hosts[2]	  = {firstNorth, shared};
	for (std::size_t i = 0; i < 2; ++i) {
		doors[i] = cw.addOpening(hosts[i], 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(doors[i], construction::kInvalidOpening);
		ASSERT_TRUE(cw.setOpeningState(doors[i], FoundationState::Built));
	}

	NavMeshInput					input;
	std::vector<WallJunction>		junctions;
	input.polygons.push_back(borderRing(meters(12, -5), meters(45, 15)));
	extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), input.polygons, input.doors, &junctions);
	const NavMesh mesh = geometry::nav::buildNavMesh(input);
	ASSERT_EQ(input.doors.size(), 2u);
	auto portalOf = [&](OpeningId door) {
		return *std::find_if(input.doors.begin(), input.doors.end(), [door](const DoorPortal& portal) { return portal.openingId == static_cast<std::int64_t>(door); });
	};
	const DoorPortal outerDoor	= portalOf(doors[0]);
	const DoorPortal sharedDoor = portalOf(doors[1]);
	ASSERT_EQ(junctions.size(), 6u);

	geometry::nav::PatchableMesh patched;
	geometry::nav::PatchEdits	 edits;
	edits.adds = input.polygons;
	patched.applyPatch(edits);
	for (const DoorPortal& door : input.doors) {
		patched.addDoor(door);
	}
	patched.refreshWidths();
	ASSERT_EQ(patched.validate(), "");

	const Vec2i64					  outside = meters(29.5, 10);
	const Vec2i64					  inside  = meters(29.5, 4.5);
	std::unordered_set<std::uint64_t> walls{firstNorth, firstSouth, firstWest, secondNorth, secondEast, secondSouth};
	std::unordered_set<std::uint64_t> openings{doors[0]};
	const geometry::nav::PathResult	  believed = geometry::nav::pathThrough(mesh, outside, inside, 300, {&walls, &openings});
	ASSERT_TRUE(believed.reachable);
	const Vec2i64 end = believed.points.back();
	EXPECT_TRUE(end.x > 28000 && end.x < 31000 && end.y > 2000 && end.y < 7000)
		<< "the route ends inside the far room";
	EXPECT_TRUE(pathCrosses(believed, outerDoor.a, outerDoor.b)) << "in through the first room's outer door";
	EXPECT_FALSE(pathCrosses(believed, meters(25, 7), meters(31, 7))) << "through the south walls, at the T";
	for (const WallJunction& junction : junctions) {
		EXPECT_FALSE(pathEntersRing(believed, input.polygons[junction.polygon].ring)) << "through a junction one of whose walls is known";
	}
	EXPECT_EQ(geometry::nav::pathThrough(patched.view(), outside, inside, 300, {&walls, &openings}).points, believed.points);

	// Once he knows the shared wall and its door too, the route takes both doors, as truth does.
	walls.insert(shared);
	openings.insert(doors[1]);
	for (const geometry::nav::PathResult& path :
		 {geometry::nav::pathThrough(mesh, outside, inside, 300, {&walls, &openings}), geometry::nav::pathThrough(mesh, outside, inside, 300),
		  geometry::nav::pathThrough(patched.view(), outside, inside, 300, {&walls, &openings})}) {
		ASSERT_TRUE(path.reachable);
		EXPECT_TRUE(pathCrosses(path, outerDoor.a, outerDoor.b));
		EXPECT_TRUE(pathCrosses(path, sharedDoor.a, sharedDoor.b));
	}
}

TEST_F(NavEndToEndTest, NoOpeningBlocksPath) {
	NavMeshInput input = buildRoom(/*withDoor=*/false, /*pathableOpening=*/false);
	NavMesh mesh = geometry::nav::buildNavMesh(input);
	ASSERT_FALSE(mesh.triangles.empty());

	const Vec2i64 outside{2000, -1000};
	const Vec2i64 inside{2000, 1500};
	geometry::nav::PathResult path = geometry::nav::pathThrough(mesh, outside, inside, 300);
	EXPECT_FALSE(path.reachable);
}

// ---------------------------------------------------------------------------
// Real chunk generation across a seam
// ---------------------------------------------------------------------------

namespace {

	using world::Biome;
	using world::BiomeWeights;
	using world::ChunkCoordinate;
	using world::ChunkManager;
	using world::ChunkSampleResult;
	using world::IWorldSampler;

	// All tiles Lake (water) inside a chosen set of chunks, land (TemperateGrassland) elsewhere.
	class WaterRegionSampler : public IWorldSampler {
	  public:
		explicit WaterRegionSampler(std::vector<ChunkCoordinate> waterChunks)
			: IWorldSampler(world::WorldGrid::active()),
			  m_waterChunks(std::move(waterChunks)) {}

		[[nodiscard]] ChunkSampleResult sampleChunk(ChunkCoordinate coord) const override {
			const bool water = std::find(m_waterChunks.begin(), m_waterChunks.end(), coord) != m_waterChunks.end();
			return world::makeUniformChunkSampleResult(BiomeWeights::single(water ? Biome::Lake : Biome::TemperateGrassland), 1.0F);
		}

		[[nodiscard]] uint64_t getWorldSeed() const override { return 99u; }

	  private:
		std::vector<ChunkCoordinate> m_waterChunks;
	};

} // namespace

// Real generation: chunks (0,0) and (1,0) are one lake, so each gives its navRings clipped to its
// own square, meeting along x = 512 m. Their ground in one mesh has no floor sliver at the seam.
TEST(NavInputBuilder, Water_GeneratedLakeAcrossChunkSeamHasNoGap) {
	auto mgr = std::make_unique<ChunkManager>(std::make_unique<WaterRegionSampler>(std::vector<ChunkCoordinate>{{world::Sheet::Main, 0, 0}, {world::Sheet::Main, 1, 0}}));
	mgr->setLoadRadius(1);
	mgr->setUnloadRadius(3);
	mgr->update(world::WorldPoint{} + glm::dvec2(512.0, 256.0));
	mgr->finishPendingGeneration();

	FakeTerrain terrain;
	int			waterRings = 0;
	for (const ChunkCoordinate coord : {ChunkCoordinate{world::Sheet::Main, 0, 0}, ChunkCoordinate{world::Sheet::Main, 1, 0}}) {
		const world::Chunk* chunk = mgr->getChunk(coord);
		ASSERT_NE(chunk, nullptr);
		terrain.at(coord) = chunk->terrainPolygons();
		std::vector<NavInputPolygon> water;
		appendChunkWater(coord, chunk->terrainPolygons(), water);
		waterRings += static_cast<int>(water.size());
	}
	EXPECT_GE(waterRings, 2) << "each chunk contributes its own clipped rings";

	const geometry::nav::PatchableMesh mesh = meshFor(terrain);
	const Ring						   seam = box(448, 192, 576, 320);
	forEachLive(mesh, [&](const Ring& tri, const geometry::nav::NavTriangle& t) {
		if (strictlyInside(centroid(tri), seam)) {
			EXPECT_FALSE(geometry::nav::isFloorFace(t)) << "floor inside the lake at the chunk seam";
		}
	});
}


namespace {

	// A base as the game builds one: a three by two grid of 4 m rooms sharing walls (L corners,
	// T and X junctions), each 4 m wall built on its own so the junctions are rings of their own,
	// some walls left out, some with doors, and three stub walls off grid vertices into the rooms.
	// The walls go through extractWalls and appendSeamClosures, the game's own input path; built on
	// no foundation, they have no seam closures.
	struct BuildingLayout {
		NavMeshInput										 input;
		std::vector<SegmentId>								 walls;
		std::vector<OpeningId>								 doors;
		std::vector<std::pair<Vec2i64, Vec2i64>>			 centrelines;
	};

	BuildingLayout buildingLayout(std::uint32_t seed, bool withDoors) {
		std::mt19937	  rng(seed);
		BuildingLayout	  out;
		ConstructionWorld cw;
		auto			  wall = [&](Vec2i64 a, Vec2i64 b) {
			 SegmentCommitResult r = cw.commitSegment(construction::test::at(a), construction::test::at(b), "Wood", "Standard", kInvalidFoundation, cw.version());
			 if (!r.ok()) {
				 return;
			 }
			 for (SegmentId id : r.createdSegments) {
				 cw.setSegmentState(id, FoundationState::Built);
				 out.walls.push_back(id);
			 }
			 out.centrelines.push_back({a, b});
			 if (withDoors && rng() % 100 < 35) {
				 const float		 along = 0.3F + 0.4F * static_cast<float>(rng() % 1000) / 1000.0F;
				 const OpeningId door  = cw.addOpening(r.id, along, "Door", "Wood", "Regular");
				 if (door != construction::kInvalidOpening && cw.setOpeningState(door, FoundationState::Built)) {
					 out.doors.push_back(door);
				 }
			 }
		};
		for (const std::int64_t y : {0, 4000, 8000}) {
			for (const std::int64_t x : {0, 4000, 8000}) {
				if (rng() % 100 >= 15) {
					wall({x, y}, {x + 4000, y});
				}
			}
		}
		for (const std::int64_t x : {0, 4000, 8000, 12000}) {
			for (const std::int64_t y : {0, 4000}) {
				if (rng() % 100 >= 15) {
					wall({x, y}, {x, y + 4000});
				}
			}
		}
		for (int stub = 0; stub < 3; ++stub) {
			const std::int64_t x	  = 4000 * static_cast<std::int64_t>(rng() % 4);
			const std::int64_t y	  = 4000 * static_cast<std::int64_t>(rng() % 3);
			const std::int64_t length = 1500 + static_cast<std::int64_t>(rng() % 1500);
			switch (rng() % 4) {
				case 0:
					if (x < 12000) {
						wall({x, y}, {x + length, y});
					}
					break;
				case 1:
					if (x > 0) {
						wall({x, y}, {x - length, y});
					}
					break;
				case 2:
					if (y < 8000) {
						wall({x, y}, {x, y + length});
					}
					break;
				default:
					if (y > 0) {
						wall({x, y}, {x, y - length});
					}
					break;
			}
		}
		out.input.polygons.push_back(borderRing({-3000, -3000}, {15000, 11000}));
		extractWalls(cw, construction::piecesInReach(cw, construction::test::landingFrame()), ConstructionRegistry::Get(), out.input.polygons, out.input.doors);
		appendSeamClosures(cw, construction::piecesInReach(cw, construction::test::landingFrame()), out.input.polygons);
		return out;
	}

	// A point of the box round the layout at least 0.5 m from every wall's centreline. Most of the
	// box is that far from a wall, so a thousand tries always find one.
	Vec2i64 clearOfWalls(std::mt19937& rng, const BuildingLayout& layout) {
		for (int attempt = 0; attempt < 1000; ++attempt) {
			const Vec2i64 point{-2500 + static_cast<std::int64_t>(rng() % 17000), -2500 + static_cast<std::int64_t>(rng() % 13000)};
			const bool	  tooClose = std::any_of(layout.centrelines.begin(), layout.centrelines.end(), [&](const auto& line) {
				   return distanceToSegment(planar(point), planar(line.first), planar(line.second)) < 500.0;
			   });
			if (!tooClose) {
				return point;
			}
		}
		ADD_FAILURE() << "no point clear of the walls in a thousand tries";
		return {-2500, -2500};
	}

} // namespace

// Bases with junction rings and door spans, the game's walls, and no seam closures (most wall
// vertices are mixed: the faces round them carry more than one wall). A memory holding every wall
// and door walks exactly as the truth; with no doors it also does the same work, measuring
// nothing, since only a door span is measured when every wall there is held. The identity is this
// fixture's: every door here sits 0.3 to 0.7 along its wall, so solid wall stands at both jambs;
// at a door span's corner that touches no solid face (a door at a wall's free end) the truth
// refuses on the stored width while a memory may admit by the free-apex rule.
TEST_F(NavWallTest, MemoryOfEveryWallInABaseRoutesAsTheTruth) {
	int reached		 = 0;
	int mixedApexes	 = 0;
	for (const bool withDoors : {false, true}) {
		for (std::uint32_t seed = 0; seed < 8; ++seed) {
			const BuildingLayout layout = buildingLayout(seed, withDoors);
			const NavMesh		 mesh	= geometry::nav::buildNavMesh(layout.input);
			for (const geometry::nav::NavTriangle& triangle : mesh.triangles) {
				mixedApexes += static_cast<int>(std::count(triangle.apexWallBlocker.begin(), triangle.apexWallBlocker.end(), geometry::nav::kMixedWallsBlocker));
			}
			std::unordered_set<std::uint64_t> walls;
			std::unordered_set<std::uint64_t> openings;
			for (const SegmentId id : layout.walls) {
				walls.insert(static_cast<std::uint64_t>(id));
			}
			for (const OpeningId id : layout.doors) {
				openings.insert(static_cast<std::uint64_t>(id));
			}
			std::mt19937 rng(seed + 200);
			for (int pair = 0; pair < 15; ++pair) {
				const Vec2i64						  from	 = clearOfWalls(rng, layout);
				const Vec2i64						  to	 = clearOfWalls(rng, layout);
				const geometry::nav::PathResult truth	 = geometry::nav::pathThrough(mesh, from, to, 300);
				const geometry::nav::PathResult memory = geometry::nav::pathThrough(mesh, from, to, 300, geometry::nav::BeliefFilter{&walls, &openings});
				const std::string				  where	 = "seed " + std::to_string(seed) + (withDoors ? " with doors" : "") + " pair " + std::to_string(pair);
				reached += truth.reachable ? 1 : 0;
				EXPECT_EQ(memory.reachable, truth.reachable) << where;
				EXPECT_EQ(memory.points, truth.points) << where;
				if (!withDoors) {
					EXPECT_EQ(memory.work, truth.work) << where;
					EXPECT_EQ(memory.clearanceSearches, 0) << where;
				}
			}
		}
	}
	EXPECT_GT(reached, 120) << "of 240 pairs";
	EXPECT_GT(mixedApexes, 0);
}
