#include "GeometryIndex.h"
#include <construction/ConstructionPoints.test.h>

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionWorld.h>
#include <construction/OpeningGeometry.h>
#include <offset/WallOffset.h>
#include <predicates/Predicates.h>
#include <visibility/Visibility.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

using ecs::GeometryIndex;
using assets::ConstructionRegistry;
using construction::ConstructionWorld;
using construction::FoundationState;
using construction::kInvalidFoundation;
using construction::kInvalidOpening;
using construction::OpeningId;
using construction::SegmentCommitResult;
using construction::SegmentId;
using geometry::OccluderSegment;
using geometry::Vec2i64;

namespace {

	// Far past every wall in these tests, so the sight radius never decides a ray.
	constexpr std::int64_t kFarSightMm = 100000;

	std::string constructionConfigFolder() {
		return (test_support::repoRoot() / "assets" / "config" / "construction").string();
	}

	// Build a single built wall segment (every created sub-segment marked Built).
	SegmentId buildWall(ConstructionWorld& world, Vec2i64 a, Vec2i64 b, const std::string& thickness = "Standard") {
		SegmentCommitResult r = world.commitSegment(construction::test::at(a), construction::test::at(b), "Wood", thickness, kInvalidFoundation, world.version());
		EXPECT_TRUE(r.ok());
		for (SegmentId id : r.createdSegments) {
			world.setSegmentState(id, FoundationState::Built);
		}
		return r.id;
	}

	// Add a BUILT opening at parameter t.
	OpeningId addBuiltOpening(ConstructionWorld& world, SegmentId seg, float t, const std::string& type) {
		OpeningId op = world.addOpening(seg, t, type, "Wood", "Regular");
		EXPECT_NE(op, kInvalidOpening);
		EXPECT_TRUE(world.setOpeningState(op, FoundationState::Built));
		return op;
	}

	std::int64_t halfThickness(const ConstructionWorld& world) {
		return construction::halfThicknessMm(world.segments().front());
	}

	std::vector<OccluderSegment> occludersOf(const ConstructionWorld& world) {
		GeometryIndex index;
		index.setConstructionWorld(&world);
		index.rebuildIfStale();
		std::vector<OccluderSegment> occluders;
		index.queryOccluders({0, 0}, kFarSightMm, occluders);
		return occluders;
	}

	bool sees(const std::vector<OccluderSegment>& occluders, Vec2i64 from, Vec2i64 to) {
		return geometry::hasLineOfSight(from, to, kFarSightMm, occluders);
	}

	// The solid stretches of each wall's centerline: the wall less the spans its built
	// transparent openings leave open.
	std::vector<std::pair<Vec2i64, Vec2i64>> solidCenterlines(const ConstructionWorld& world, const GeometryIndex& index) {
		std::vector<std::pair<Vec2i64, Vec2i64>> solid;
		for (const construction::WallSegment& wall : world.segments()) {
			const Vec2i64		 start = construction::test::millimeters(world.getVertex(wall.v0)->point);
			const Vec2i64		 end = construction::test::millimeters(world.getVertex(wall.v1)->point);
			std::vector<Vec2i64> cuts  = {start};
			for (const GeometryIndex::OpeningRecord& opening : index.builtOpenings()) {
				if (opening.segment == wall.id && opening.transparentToSight) {
					// Midway between the face spans, to the millimetre, are the jambs.
					const auto jamb = [](Vec2i64 left, Vec2i64 right) { return Vec2i64{(left.x + right.x) / 2, (left.y + right.y) / 2}; };
					cuts.push_back(jamb(opening.leftFace.start, opening.rightFace.start));
					cuts.push_back(jamb(opening.leftFace.end, opening.rightFace.end));
				}
			}
			cuts.push_back(end);
			std::sort(cuts.begin() + 1, cuts.end() - 1, [&](const Vec2i64& first, const Vec2i64& second) {
				return geometry::dot(first - start, first - start) < geometry::dot(second - start, second - start);
			});
			for (std::size_t cut = 0; cut + 1 < cuts.size(); cut += 2) {
				solid.emplace_back(cuts[cut], cuts[cut + 1]);
			}
		}
		return solid;
	}

	// Every straight line between two points clear of every wall's band that crosses the
	// solid stretch of a wall's centerline passes through the walls' joined shape, so the
	// far point must lie outside the near one's visibility polygon, built from the facing
	// occluders. Points on a `gridMm` grid over the box, a margin clear of each band. The
	// polygon is the test, not hasLineOfSight, which lets a line through a bare vertex pass
	// (its rule for grazing a wall's tip), and so a line exactly through two vertices of
	// one outline.
	void expectNoLeak(const ConstructionWorld& world, Vec2i64 low, Vec2i64 high, std::int64_t gridMm = 250) {
		constexpr std::int64_t kClearOfTheBandMm = 2; // past the millimetre the offset rounds to
		GeometryIndex		   index;
		index.setConstructionWorld(&world);
		index.rebuildIfStale();
		std::vector<std::pair<Vec2i64, Vec2i64>> centerlines;
		for (const construction::WallSegment& wall : world.segments()) {
			centerlines.emplace_back(construction::test::millimeters(world.getVertex(wall.v0)->point), construction::test::millimeters(world.getVertex(wall.v1)->point));
		}
		const std::vector<std::pair<Vec2i64, Vec2i64>> solid = solidCenterlines(world, index);
		const std::int64_t							   half = halfThickness(world);
		std::vector<Vec2i64>						   points;
		for (std::int64_t x = low.x; x <= high.x; x += gridMm) {
			for (std::int64_t y = low.y; y <= high.y; y += gridMm) {
				bool clear = true;
				for (const auto& [start, end] : centerlines) {
					clear = clear && !geometry::withinDistanceOfSegment({x, y}, start, end, half + kClearOfTheBandMm);
				}
				if (clear) {
					points.push_back({x, y});
				}
			}
		}
		std::vector<OccluderSegment> occluders;
		int							 leaks = 0;
		for (std::size_t first = 0; first < points.size(); ++first) {
			index.queryFacingOccluders(points[first], kFarSightMm, occluders);
			const geometry::Ring polygon = geometry::computeVisibilityPolygon(points[first], kFarSightMm, occluders);
			for (std::size_t second = 0; second < points.size(); ++second) {
				if (second == first) {
					continue;
				}
				bool crossesAWall = false;
				for (const auto& [start, end] : solid) {
					crossesAWall = crossesAWall || geometry::intersectSegments(points[first], points[second], start, end).relation !=
													   geometry::SegmentRelation::Disjoint;
				}
				if (crossesAWall && geometry::pointInPolygon(points[second], polygon) != geometry::PointInPolygon::Outside) {
					if (++leaks <= 5) {
						ADD_FAILURE() << "sight leaks from (" << points[first].x << ", " << points[first].y << ") to (" << points[second].x
									  << ", " << points[second].y << ")";
					}
				}
			}
		}
		EXPECT_EQ(leaks, 0);
	}

	// A closed 4 m room, a door in its north wall.
	void buildRoomWithADoor(ConstructionWorld& world) {
		const SegmentId north = buildWall(world, {0, 0}, {4000, 0});
		buildWall(world, {4000, 0}, {4000, 4000});
		buildWall(world, {4000, 4000}, {0, 4000});
		buildWall(world, {0, 4000}, {0, 0});
		addBuiltOpening(world, north, 0.5F, "Door");
	}

	// An L corner, a T junction, and a lone wall, apart.
	void buildJunctions(ConstructionWorld& world) {
		buildWall(world, {0, 0}, {4000, 0});
		buildWall(world, {4000, 0}, {4000, 3000});
		buildWall(world, {8000, 0}, {12000, 0});
		buildWall(world, {10000, 0}, {10000, 3000});
		buildWall(world, {16000, 0}, {16000, 3000});
	}

	// Every vertex of each ring within `toleranceMm` of the other's boundary.
	bool ringsAgree(const geometry::Ring& first, const geometry::Ring& second, std::int64_t toleranceMm) {
		const auto onBoundary = [&](const Vec2i64& point, const geometry::Ring& ring) {
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				if (geometry::withinDistanceOfSegment(point, ring[corner], ring[(corner + 1) % ring.size()], toleranceMm)) {
					return true;
				}
			}
			return false;
		};
		return std::ranges::all_of(first, [&](const Vec2i64& point) { return onBoundary(point, second); }) &&
			   std::ranges::all_of(second, [&](const Vec2i64& point) { return onBoundary(point, first); });
	}

	// A polygon's vertices are hits snapped to the millimetre, each up to 0.71 mm off the
	// boundary it stands for, so a vertex of one ring can lie up to twice that off the edges of
	// another built from other occluders.
	constexpr std::int64_t kSnappedRingsMm = 2;

	// Whether the visibility polygon from `eye` built from the facing occluders is the one built
	// from every occluder in range: ring for ring when `toleranceMm` is 0, else every vertex of
	// each within it of the other's boundary. The facing one goes to `culled` when given.
	bool culledSightIsTheSame(const GeometryIndex& index, Vec2i64 eye, std::int64_t sightMm, std::int64_t toleranceMm,
							  geometry::Ring* culled = nullptr) {
		std::vector<OccluderSegment> all;
		std::vector<OccluderSegment> facing;
		index.queryOccluders(eye, sightMm, all);
		index.queryFacingOccluders(eye, sightMm, facing);
		const geometry::Ring fromAll	= geometry::computeVisibilityPolygon(eye, sightMm, all);
		geometry::Ring		 fromFacing = geometry::computeVisibilityPolygon(eye, sightMm, facing);
		const bool			 same		= toleranceMm == 0 ? fromAll == fromFacing : ringsAgree(fromAll, fromFacing, toleranceMm);
		if (culled != nullptr) {
			*culled = std::move(fromFacing);
		}
		return same;
	}

	// The built walls as the offsetter takes them.
	std::vector<geometry::WallSegment> wallsOf(const ConstructionWorld& world) {
		std::vector<geometry::WallSegment> walls;
		for (const construction::WallSegment& wall : world.segments()) {
			walls.push_back({construction::test::millimeters(world.getVertex(wall.v0)->point), construction::test::millimeters(world.getVertex(wall.v1)->point), construction::halfThicknessMm(wall)});
		}
		return walls;
	}

	// The visibility polygon from every eye of a 500 mm grid over the box, from `extraEyes`, and
	// from points on the line of each occluder past both its ends (an eye looking exactly along a
	// face or an end cap), is the same built from the facing occluders as from all of them
	// (culledSightIsTheSame with `toleranceMm`). The query says it culled when
	// backFacesHiddenFrom the eye holds with an occluder in range, from those eyes and one out of
	// range of every wall.
	void expectFacingSightIsTheSame(
		const ConstructionWorld&	world,
		Vec2i64						low,
		Vec2i64						high,
		std::int64_t				toleranceMm = 0,
		const std::vector<Vec2i64>& extraEyes = {}
	) {
		constexpr std::int64_t kGridMm	= 500;
		constexpr std::int64_t kSightMm = 20000;
		GeometryIndex		   index;
		index.setConstructionWorld(&world);
		index.rebuildIfStale();
		std::vector<Vec2i64> eyes;
		for (std::int64_t x = low.x; x <= high.x; x += kGridMm) {
			for (std::int64_t y = low.y; y <= high.y; y += kGridMm) {
				eyes.push_back({x, y});
			}
		}
		for (const GeometryIndex::OccluderRecord& occluder : index.occluders()) {
			const Vec2i64 along = occluder.seg.b - occluder.seg.a;
			eyes.push_back(occluder.seg.a - along);
			eyes.push_back(occluder.seg.b + along);
		}
		eyes.insert(eyes.end(), extraEyes.begin(), extraEyes.end());
		eyes.push_back({high.x + 2 * kSightMm, high.y});
		std::vector<OccluderSegment> all;
		std::vector<OccluderSegment> facing;
		int							 differ		= 0;
		int							 misreported = 0;
		std::size_t				 culled		= 0;
		for (const Vec2i64& eye : eyes) {
			index.queryOccluders(eye, kSightMm, all);
			const bool culledHere = index.queryFacingOccluders(eye, kSightMm, facing);
			culled += all.size() - facing.size();
			if (culledHere != (!all.empty() && index.backFacesHiddenFrom(eye, kSightMm)) && ++misreported <= 5) {
				ADD_FAILURE() << "the query from (" << eye.x << ", " << eye.y << ") misreports";
			}
			if (!culledSightIsTheSame(index, eye, kSightMm, toleranceMm) && ++differ <= 5) {
				ADD_FAILURE() << "sight from (" << eye.x << ", " << eye.y << ") differs";
			}
		}
		EXPECT_EQ(differ, 0);
		EXPECT_EQ(misreported, 0);
		EXPECT_GT(culled, 0u);
	}

	class GeometryIndexTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder()));
		}
		void TearDown() override { ConstructionRegistry::Get().clear(); }
	};

} // namespace

// --- Transparency config -----------------------------------------------------

// Door and Window are both transparent to sight; pathable is independent of it
// (a window blocks movement but passes sight).
TEST_F(GeometryIndexTest, TransparencyConfigFlags) {
	const auto* door = ConstructionRegistry::Get().getOpeningType("Door");
	const auto* window = ConstructionRegistry::Get().getOpeningType("Window");
	ASSERT_NE(door, nullptr);
	ASSERT_NE(window, nullptr);

	EXPECT_TRUE(door->transparentToSight);
	EXPECT_TRUE(window->transparentToSight);

	// The two flags are independent: a window is sight-transparent but not pathable.
	EXPECT_FALSE(window->pathable);
	EXPECT_TRUE(window->transparentToSight);
	EXPECT_TRUE(door->pathable);
}

// --- Occluder extraction -----------------------------------------------------

// A straight wall's occluders are its band's four edges: both faces and both end
// caps, none of them inside the band.
TEST_F(GeometryIndexTest, StraightWallOccludersAreItsBandEdges) {
	ConstructionWorld world;
	buildWall(world, {0, 0}, {4000, 0});
	const std::int64_t half = halfThickness(world);
	ASSERT_GT(half, 0);

	const std::vector<OccluderSegment> occluders = occludersOf(world);
	EXPECT_EQ(occluders.size(), 4u);
	for (const OccluderSegment& occluder : occluders) {
		for (const Vec2i64& end : {occluder.a, occluder.b}) {
			EXPECT_TRUE(std::llabs(end.y) == half || end.x == 0 || end.x == 4000)
				<< "(" << end.x << ", " << end.y << ") is off the band's edge";
			EXPECT_LE(std::llabs(end.y), half);
		}
		const Vec2i64 middle{(occluder.a.x + occluder.b.x) / 2, (occluder.a.y + occluder.b.y) / 2};
		EXPECT_FALSE(std::llabs(middle.y) < half && middle.x > 0 && middle.x < 4000) << "an occluder runs inside the band";
	}
}

// Sight stops at the face on the observer's side, from either side, and at an end cap.
TEST_F(GeometryIndexTest, SightStopsAtTheNearFace) {
	ConstructionWorld world;
	buildWall(world, {0, 0}, {4000, 0});
	const std::int64_t				   half = halfThickness(world);
	const std::vector<OccluderSegment> occluders = occludersOf(world);

	EXPECT_TRUE(sees(occluders, {2000, 3000}, {2000, half + 1}));
	EXPECT_FALSE(sees(occluders, {2000, 3000}, {2000, half - 1})) << "the near half of the band";
	EXPECT_TRUE(sees(occluders, {2000, -3000}, {2000, -half - 1}));
	EXPECT_FALSE(sees(occluders, {2000, -3000}, {2000, -half + 1}));
	EXPECT_TRUE(sees(occluders, {-3000, 0}, {-1, 0}));
	EXPECT_FALSE(sees(occluders, {-3000, 0}, {1, 0})) << "the end cap";
	EXPECT_FALSE(sees(occluders, {-3000, 0}, {5000, 0}));
}

// An L corner and a T junction (mitre and trims) leave no line of sight across a wall.
TEST_F(GeometryIndexTest, CornerAndJunctionDoNotLeak) {
	{
		ConstructionWorld world;
		buildWall(world, {0, 0}, {4000, 0});
		buildWall(world, {4000, 0}, {4000, 4000});
		expectNoLeak(world, {-1000, -1000}, {5000, 5000});
	}
	{
		ConstructionWorld world;
		buildWall(world, {0, 0}, {4000, 0});
		buildWall(world, {2000, 0}, {2000, 3000});
		ASSERT_EQ(world.segments().size(), 3u) << "the stem splits the wall";
		expectNoLeak(world, {-1000, -1000}, {5000, 4000});
	}
}

// A door is a gap sight passes through, and its jambs block: a line into the gap
// that turns into the solid wall through a jamb is hidden.
TEST_F(GeometryIndexTest, DoorGapPassesSightAndItsJambsBlock) {
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, {0, 0}, {4000, 0});
	addBuiltOpening(world, seg, 0.5F, "Door");
	const std::int64_t				   half = halfThickness(world);
	const std::int64_t				   gapStart = construction::openingGaps(world, *world.getSegment(seg), {}).gaps.front().fromMm;
	const std::vector<OccluderSegment> occluders = occludersOf(world);

	EXPECT_TRUE(sees(occluders, {2000, 3000}, {2000, -3000})) << "straight through the door";
	EXPECT_FALSE(sees(occluders, {gapStart - 50, 3000}, {gapStart - 50, -3000})) << "through the solid wall beside it";
	// Enters the gap at the near face and ends inside the solid wall beside it,
	// crossing nothing but the jamb.
	EXPECT_TRUE(sees(occluders, {gapStart + 300, 2000}, {gapStart + 5, half - 50})) << "inside the gap";
	EXPECT_FALSE(sees(occluders, {gapStart + 300, 2000}, {gapStart - 20, half - 150})) << "through the jamb";
}

// A window leaves the same sight gap as a door, though it is not pathable (nav
// keeps a window's band solid).
TEST_F(GeometryIndexTest, WindowGapPassesSight) {
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, {0, 0}, {4000, 0});
	addBuiltOpening(world, seg, 0.5F, "Window");
	const std::vector<OccluderSegment> occluders = occludersOf(world);
	EXPECT_TRUE(sees(occluders, {2000, 3000}, {2000, -3000}));
	EXPECT_FALSE(sees(occluders, {500, 3000}, {500, -3000}));
}

// A door and a window on one wall leave two gaps, three solid pieces between them.
TEST_F(GeometryIndexTest, DoorAndWindowOnOneWallLeaveTwoGaps) {
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, {0, 0}, {6000, 0});
	addBuiltOpening(world, seg, 0.25F, "Door");
	addBuiltOpening(world, seg, 0.75F, "Window");
	const std::vector<OccluderSegment> occluders = occludersOf(world);
	EXPECT_EQ(occluders.size(), 12u) << "three pieces, each two faces and two ends";
	EXPECT_TRUE(sees(occluders, {1500, 3000}, {1500, -3000})) << "through the door";
	EXPECT_TRUE(sees(occluders, {4500, 3000}, {4500, -3000})) << "through the window";
	for (const std::int64_t solid : {500, 3000, 5500}) {
		EXPECT_FALSE(sees(occluders, {solid, 3000}, {solid, -3000})) << "through the wall at x = " << solid;
	}
}

// A built opening whose type does not pass sight leaves its wall whole.
TEST_F(GeometryIndexTest, OpaqueOpeningLeavesTheWallSolid) {
	const std::filesystem::path folder = constructionConfigFolder();
	std::ifstream				real(folder / "materials.xml");
	std::string					materials((std::istreambuf_iterator<char>(real)), std::istreambuf_iterator<char>());
	const std::size_t			end = materials.find("</Opening>");
	ASSERT_NE(end, std::string::npos);
	materials.insert(end, R"(<Type name="Shutter">
      <material>Wood</material>
      <widthMeters>0.6</widthMeters>
      <pathable>false</pathable>
      <transparentToSight>false</transparentToSight>
      <costItems>2.0</costItems>
      <workUnits>40.0</workUnits>
    </Type>
  )");
	const test_support::TempFolder temporary("geometry-index");
	const std::filesystem::path	   path = temporary.path() / "materials.xml";
	std::ofstream(path) << materials;
	ConstructionRegistry& registry = ConstructionRegistry::Get();
	registry.clear();
	const bool loaded = registry.loadMaterials(path.string());
	ASSERT_TRUE(loaded);
	ASSERT_NE(registry.getOpeningType("Shutter"), nullptr);
	ASSERT_FALSE(registry.getOpeningType("Shutter")->transparentToSight);

	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, {0, 0}, {4000, 0});
	addBuiltOpening(world, seg, 0.5F, "Shutter");
	GeometryIndex index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();
	EXPECT_EQ(index.occluderCount(), 4u);
	ASSERT_EQ(index.builtOpenings().size(), 1u);
	EXPECT_FALSE(index.builtOpenings().front().transparentToSight);
	std::vector<OccluderSegment> occluders;
	index.queryOccluders({2000, 0}, kFarSightMm, occluders);
	EXPECT_FALSE(sees(occluders, {2000, 3000}, {2000, -3000}));
}

// --- Blueprint handling ------------------------------------------------------

// A blueprint segment contributes no occluder; a blueprint opening does NOT cut
// the wall (only built transparent openings make gaps).
TEST_F(GeometryIndexTest, BlueprintSegmentAndOpeningContributeNoCut) {
	// Blueprint wall: commit but leave state Blueprint -> no occluder.
	{
		ConstructionWorld	world;
		SegmentCommitResult r = world.commitSegment(construction::test::at({0, 0}), construction::test::at({4000, 0}), "Wood", "Standard", kInvalidFoundation, world.version());
		ASSERT_TRUE(r.ok());
		// Deliberately do NOT mark Built.

		GeometryIndex index;
		index.setConstructionWorld(&world);
		index.rebuildIfStale();
		EXPECT_EQ(index.occluderCount(), 0u);
	}

	// Built wall + blueprint opening: the opening is not Built, so the wall stays solid.
	{
		ConstructionWorld world;
		SegmentId		  seg = buildWall(world, {0, 0}, {4000, 0});
		OpeningId		  op = world.addOpening(seg, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(op, kInvalidOpening);
		// Opening left Blueprint.

		const std::vector<OccluderSegment> occluders = occludersOf(world);
		EXPECT_EQ(occluders.size(), 4u);
		EXPECT_FALSE(sees(occluders, {2000, 3000}, {2000, -3000})) << "blueprint opening must not cut the wall";
	}
}

// A graph the band offsetter rejects occludes as each wall's untrimmed band.
TEST_F(GeometryIndexTest, RejectedGraphOccludesAsRawBands) {
	ConstructionWorld world;
	// Two sharp corners round a 50 mm wall, which the offsetter rejects (as nav's test).
	const std::vector<geometry::WallSegment> rejected = {
		{{19000, 500}, {20000, 0}, 150}, {{20000, 0}, {20050, 0}, 150}, {{20050, 0}, {21050, 500}, 150}};
	ASSERT_NE(geometry::resolveWallBands(rejected, geometry::kDefaultMiterLimit).status, geometry::OffsetStatus::Ok);
	for (const geometry::WallSegment& wall : rejected) {
		buildWall(world, wall.a, wall.b, "Heavy");
	}
	GeometryIndex index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();
	ASSERT_EQ(index.occluderCount(), 12u) << "four edges a wall";
	for (const GeometryIndex::OccluderRecord& occluder : index.occluders()) {
		const construction::WallSegment* wall = world.getSegment(occluder.source);
		ASSERT_NE(wall, nullptr);
		const geometry::Ring band = geometry::band(construction::test::millimeters(world.getVertex(wall->v0)->point), construction::test::millimeters(world.getVertex(wall->v1)->point), 150);
		EXPECT_NE(std::find(band.begin(), band.end(), occluder.seg.a), band.end());
		EXPECT_NE(std::find(band.begin(), band.end(), occluder.seg.b), band.end());
	}
}

// --- Bodies -------------------------------------------------------------------

// The shortest wall the tools allow is a soft body: left out of every sight query, so sight passes it
// and a point inside it is not inside the solid, while queryOccluders still holds its four edges for
// StoreOrDrop. A 2 m wall is opaque, and so is the stub once the threshold falls below its diameter.
TEST_F(GeometryIndexTest, WallStubIsSoftAndLeftOutOfSight) {
	ConstructionWorld world;
	buildWall(world, {0, 0}, {500, 0});
	buildWall(world, {5000, 0}, {7000, 0});
	GeometryIndex index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();
	ASSERT_EQ(index.bodies().size(), 2U) << "one body a connected graph";
	const auto stubIndex = static_cast<std::size_t>(index.bodies()[0].low.x < 1000 ? 0 : 1);
	const GeometryIndex::WallBody& stub = index.bodies()[stubIndex];
	EXPECT_EQ(stub.kind, vision::BodyKind::Soft) << "diameter " << stub.diameterMm;
	EXPECT_EQ(index.bodies()[1 - stubIndex].kind, vision::BodyKind::Opaque);

	const Vec2i64				 eye{250, -1000};
	std::vector<OccluderSegment> facing;
	EXPECT_FALSE(index.queryFacingOccluders(eye, 1500, facing));
	EXPECT_TRUE(facing.empty()) << "the visibility polygon never sees a stub";
	EXPECT_TRUE(sees(facing, eye, {250, 1000}));
	EXPECT_FALSE(index.insideSolid({250, 0}));
	EXPECT_TRUE(index.insideSolid({6000, 0}));
	std::vector<OccluderSegment> all;
	index.queryOccluders(eye, 1500, all);
	EXPECT_EQ(all.size(), 4U) << "StoreOrDrop's walls keep it";
	std::vector<std::size_t> near;
	index.bodiesWithin(eye, 1500, near);
	EXPECT_EQ(near, std::vector<std::size_t>{stubIndex});

	const std::uint64_t generation = index.generation();
	index.setOpaqueLeastDiameterMm(500);
	index.rebuildIfStale();
	EXPECT_GT(index.generation(), generation) << "a threshold change rebuilds";
	EXPECT_EQ(index.bodies()[stubIndex].kind, vision::BodyKind::Opaque);
	index.queryFacingOccluders(eye, 1500, facing);
	EXPECT_FALSE(facing.empty());
}

// A graph the offsetter rejects is one body of all its walls' raw bands, its diameter taken over all
// their corners, so it takes the kind its walls take together: the 50 mm wall in it, a soft stub on
// its own, occludes with the rest. An accepted graph of the same corner without that wall is within a
// band's width of its diameter, and away from the threshold both take one kind.
TEST_F(GeometryIndexTest, RejectedGraphIsOneBodyOfItsWalls) {
	const std::vector<geometry::WallSegment> rejected = {
		{{19000, 500}, {20000, 0}, 150}, {{20000, 0}, {20050, 0}, 150}, {{20050, 0}, {21050, 500}, 150}};
	const std::vector<geometry::WallSegment> accepted = {{{19000, 500}, {20000, 0}, 150}, {{20000, 0}, {21050, 500}, 150}};
	ASSERT_NE(geometry::resolveWallBands(rejected, geometry::kDefaultMiterLimit).status, geometry::OffsetStatus::Ok);
	ASSERT_TRUE(geometry::bandsAccepted(geometry::resolveWallBands(accepted, geometry::kDefaultMiterLimit)));

	const auto bodiesOf = [](const std::vector<geometry::WallSegment>& walls, std::int64_t leastMm) {
		auto world = std::make_unique<ConstructionWorld>();
		for (const geometry::WallSegment& wall : walls) {
			buildWall(*world, wall.a, wall.b, "Heavy");
		}
		GeometryIndex index;
		index.setOpaqueLeastDiameterMm(leastMm);
		index.setConstructionWorld(world.get());
		index.rebuildIfStale();
		return index.bodies();
	};
	const std::vector<GeometryIndex::WallBody> together = bodiesOf(rejected, 600);
	ASSERT_EQ(together.size(), 1U);
	EXPECT_EQ(together[0].edges.size(), 12U) << "four edges a wall";
	std::vector<Vec2i64> corners;
	for (const geometry::WallSegment& wall : rejected) {
		const geometry::Ring band = geometry::band(wall.a, wall.b, 150);
		corners.insert(corners.end(), band.begin(), band.end());
	}
	EXPECT_EQ(together[0].diameterSquared, vision::diameterSquared(corners));
	EXPECT_EQ(together[0].kind, vision::BodyKind::Opaque);

	const std::vector<GeometryIndex::WallBody> joined = bodiesOf(accepted, 600);
	ASSERT_EQ(joined.size(), 1U);
	EXPECT_NEAR(static_cast<double>(together[0].diameterMm), static_cast<double>(joined[0].diameterMm), 300.0);
	EXPECT_EQ(joined[0].kind, vision::BodyKind::Opaque);
	EXPECT_EQ(bodiesOf(rejected, 3000)[0].kind, vision::BodyKind::Soft);
	EXPECT_EQ(bodiesOf(accepted, 3000)[0].kind, vision::BodyKind::Soft);
}

// In a rejected graph two collinear walls' raw bands share their corners where they meet, yet each
// corner's previous edge is its own band's: walking back from any edge goes round its band.
TEST_F(GeometryIndexTest, RejectedGraphCornersKeepTheirOwnBandsPreviousEdge) {
	ConstructionWorld world;
	for (const geometry::WallSegment& wall : std::vector<geometry::WallSegment>{
			 {{19000, 500}, {20000, 0}, 150}, {{20000, 0}, {20050, 0}, 150}, {{20050, 0}, {21050, 500}, 150}, {{21050, 500}, {22050, 1000}, 150}}) {
		buildWall(world, wall.a, wall.b, "Heavy");
	}
	GeometryIndex index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();
	ASSERT_EQ(index.bodies().size(), 1U);
	const GeometryIndex::WallBody& body = index.bodies()[0];
	ASSERT_EQ(body.edges.size(), 16U) << "four raw bands";
	for (std::uint32_t edge = 0; edge < body.edges.size(); ++edge) {
		EXPECT_EQ(body.edges[body.previousEdge[edge]].b, body.edges[edge].a);
		std::uint32_t walked = edge;
		for (int step = 0; step < 4; ++step) {
			walked = body.previousEdge[walked];
		}
		EXPECT_EQ(walked, edge) << "edge " << edge << " walks back into another band";
	}
}

// A graph the offsetter rejects still passes sight through its doors and windows: a
// closed room with a door and a window, and a stem outside meeting its north wall 150 mm
// short of a corner, which leaves a piece shorter than its trims.
TEST_F(GeometryIndexTest, RejectedGraphPassesSightThroughItsOpenings) {
	ConstructionWorld world;
	buildWall(world, {0, 0}, {4000, 0});
	buildWall(world, {4000, 0}, {4000, 4000});
	const SegmentId south = buildWall(world, {4000, 4000}, {0, 4000});
	const SegmentId west = buildWall(world, {0, 4000}, {0, 0});
	addBuiltOpening(world, west, 0.5F, "Door");
	addBuiltOpening(world, south, 0.5F, "Window");
	buildWall(world, {3850, 0}, {2000, -3000});
	std::vector<geometry::WallSegment> walls;
	for (const construction::WallSegment& wall : world.segments()) {
		walls.push_back({construction::test::millimeters(world.getVertex(wall.v0)->point), construction::test::millimeters(world.getVertex(wall.v1)->point), construction::halfThicknessMm(wall)});
	}
	ASSERT_EQ(geometry::resolveWallBands(walls, geometry::kDefaultMiterLimit).status, geometry::OffsetStatus::TrimOverrunsSegment);

	const std::vector<OccluderSegment> occluders = occludersOf(world);
	EXPECT_TRUE(sees(occluders, {-3000, 2000}, {2000, 2000})) << "through the door";
	EXPECT_TRUE(sees(occluders, {2000, 7000}, {2000, 2000})) << "through the window";
	EXPECT_FALSE(sees(occluders, {-3000, 1000}, {2000, 1000})) << "through the west wall beside the door";
	EXPECT_FALSE(sees(occluders, {1000, 7000}, {1000, 2000})) << "through the south wall beside the window";
	EXPECT_FALSE(sees(occluders, {2000, -1000}, {2000, 2000})) << "through the north wall";
	expectNoLeak(world, {-1000, -3000}, {5000, 5000}, 350);
}

// --- queryOccluders range ----------------------------------------------------

// An observer within radius gets the nearby occluders; one far beyond it gets none.
TEST_F(GeometryIndexTest, QueryRespectsRadius) {
	ConstructionWorld world;
	buildWall(world, {0, 0}, {4000, 0});

	GeometryIndex index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();

	std::vector<OccluderSegment> near;
	index.queryOccluders({2000, 500}, 1000, near); // 400 mm off the near face, 1 m radius
	EXPECT_EQ(near.size(), 2u) << "both faces, neither cap";

	std::vector<OccluderSegment> far;
	index.queryOccluders({2000, 50000}, 1000, far); // 50 m off the wall, 1 m radius
	EXPECT_TRUE(far.empty());
}

// --- Facing occluders --------------------------------------------------------

// South of a straight wall only its south face faces the eye; both caps and the north
// face are back faces.
TEST_F(GeometryIndexTest, FacingOccludersLeaveOutBackFaces) {
	ConstructionWorld world;
	buildWall(world, {0, 0}, {4000, 0});
	const std::int64_t half = halfThickness(world);
	GeometryIndex	   index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();

	std::vector<OccluderSegment> facing;
	index.queryFacingOccluders({2000, 3000}, kFarSightMm, facing);
	ASSERT_EQ(facing.size(), 1u);
	EXPECT_EQ(facing.front().a.y, half);
	EXPECT_EQ(facing.front().b.y, half);
}

// Culling the back faces changes no visibility polygon, round a room with a door and
// round an L corner, a T junction and a lone wall's end. The turned room has an eye
// 0.12 mm off a face's outline edge (0.5 mm off the exact face, whose corners the outline
// rounds to the millimetre), whose ray into the wall snaps its hit onto the eye.
TEST_F(GeometryIndexTest, FacingOccludersGiveTheSameSight) {
	{
		ConstructionWorld world;
		buildRoomWithADoor(world);
		expectFacingSightIsTheSame(world, {-1500, -1500}, {5500, 5500});
	}
	{
		ConstructionWorld world;
		buildJunctions(world);
		ASSERT_EQ(world.segments().size(), 6u) << "the stem splits the T's wall";
		expectFacingSightIsTheSame(world, {-1500, -1500}, {17500, 4500});
	}
	{
		// The room turned 30 degrees: a ray at a back face's hidden end rounds its hit on a
		// slanted face to the millimetre, a vertex the facing polygon has no need of.
		ConstructionWorld world;
		const SegmentId	  north = buildWall(world, {0, 0}, {3464, 2000});
		buildWall(world, {3464, 2000}, {1464, 5464});
		buildWall(world, {1464, 5464}, {-2000, 3464});
		buildWall(world, {-2000, 3464}, {0, 0});
		addBuiltOpening(world, north, 0.5F, "Door");
		expectFacingSightIsTheSame(world, {-3500, -1500}, {5000, 7000}, kSnappedRingsMm, {{-750, 1500}});
	}
}

// An eye 0.4 mm off the line of a face it looks along, at the edge of its sight beside a 14
// degree T: its rays snap their hits onto the face's line, where the back faces stop them, so
// the query keeps the back faces, or the polygon would lose floor the eye sees. The T's stem
// band also overlaps the wall's away from their joint, so the crossing guard keeps them too.
TEST_F(GeometryIndexTest, FacingOccludersKeepBackFacesForAnEyeAlongAFaceLine) {
	ConstructionWorld world;
	buildWall(world, {107, 1145}, {2659, 2827}, "Light");
	buildWall(world, {2659, 2827}, {4354, 4665}, "Light");
	buildWall(world, {2659, 2827}, {3407, 3320}, "Light");
	buildWall(world, {3407, 3320}, {5422, 4800}, "Heavy");
	GeometryIndex index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();
	EXPECT_TRUE(culledSightIsTheSame(index, {8156, 6995}, 6000, kSnappedRingsMm));
}

// The same beside a lone slanted wall, where nothing crosses: an eye 0.32 mm off the outline
// edge of its left face, outside it, whose near hits snap onto the eye and drop, so the far face
// is what stops those rays.
TEST_F(GeometryIndexTest, FacingOccludersKeepBackFacesForAnEyeAlongALoneWallsFace) {
	ConstructionWorld world;
	buildWall(world, {0, 0}, {3000, 1000});
	GeometryIndex index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();
	for (const GeometryIndex::OccluderRecord& occluder : index.occluders()) {
		ASSERT_FALSE(occluder.crossesAnotherOccluder);
	}
	EXPECT_FALSE(index.insideSolid({1467, 595}));
	EXPECT_TRUE(culledSightIsTheSame(index, {1467, 595}, 10000, kSnappedRingsMm));
}

// Occluders that cross keep their back faces: a graph the offsetter rejects (three walls at a
// corner, one of them 0.48 m long to a fourth), whose raw bands overlap at each joint, two
// walls of separate graphs whose bands overlap, and the same two walls joined into one graph.
// Culled, the first polygon loses floor beside the stem that a line of sight over every
// occluder reaches; the others cut a sliver off along the overlap.
TEST_F(GeometryIndexTest, FacingOccludersKeepBackFacesWhereLoopsCross) {
	const auto expectSameSight = [](const ConstructionWorld& world, Vec2i64 eye, std::int64_t sightMm) {
		GeometryIndex index;
		index.setConstructionWorld(&world);
		index.rebuildIfStale();
		geometry::Ring culled;
		EXPECT_TRUE(culledSightIsTheSame(index, eye, sightMm, kSnappedRingsMm, &culled));
		return culled;
	};
	{
		ConstructionWorld world;
		buildWall(world, {6771, 7724}, {7583, 9552}, "Heavy");
		buildWall(world, {7122, 8049}, {6771, 7724}, "Heavy");
		buildWall(world, {6771, 7724}, {4962, 6049}, "Heavy");
		buildWall(world, {7122, 8049}, {7813, 5130});
		ASSERT_NE(geometry::resolveWallBands(wallsOf(world), geometry::kDefaultMiterLimit).status, geometry::OffsetStatus::Ok);
		const Vec2i64 eye{2824, 3859};
		const Vec2i64 floor{7083, 7672};
		ASSERT_TRUE(sees(occludersOf(world), eye, floor));
		EXPECT_NE(geometry::pointInPolygon(floor, expectSameSight(world, eye, 6000)), geometry::PointInPolygon::Outside);
	}
	{
		ConstructionWorld world;
		buildWall(world, {0, 0}, {3970, 487});
		buildWall(world, {988, 159}, {4958, 646}, "Heavy");
		ASSERT_EQ(geometry::connectedWallGraphs(wallsOf(world)).size(), 2u);
		expectSameSight(world, {-2708, 30284}, 30500);
	}
	{
		// The same two walls joined into one graph round a far loop: the offsetter cancels
		// edges only between rings meeting at a vertex, so their outlines still cross.
		ConstructionWorld world;
		buildWall(world, {0, 0}, {3970, 487});
		buildWall(world, {988, 159}, {4958, 646}, "Heavy");
		buildWall(world, {0, 0}, {0, -3000});
		buildWall(world, {0, -3000}, {4958, -3000});
		buildWall(world, {4958, -3000}, {4958, 646});
		ASSERT_EQ(geometry::connectedWallGraphs(wallsOf(world)).size(), 1u);
		ASSERT_EQ(geometry::resolveWallBands(wallsOf(world), geometry::kDefaultMiterLimit).status, geometry::OffsetStatus::Ok);
		expectSameSight(world, {-2708, 30284}, 30500);
	}
}

// The solid is what the outline loops wind round: a band's inside and its edge, not a
// closed room's floor or the open ground.
TEST_F(GeometryIndexTest, InsideSolidIsTheBandNotTheRoom) {
	ConstructionWorld world;
	buildRoomWithADoor(world);
	const std::int64_t half = halfThickness(world);
	GeometryIndex	   index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();
	EXPECT_TRUE(index.insideSolid({1000, 0}));
	EXPECT_TRUE(index.insideSolid({1000, half}));
	EXPECT_TRUE(index.insideSolid({0, 0}));
	EXPECT_TRUE(index.insideSolid({4000, 4000}));
	EXPECT_FALSE(index.insideSolid({2000, 0})) << "the doorway";
	EXPECT_FALSE(index.insideSolid({1000, half + 1}));
	EXPECT_FALSE(index.insideSolid({2000, 2000})) << "the room's floor";
	EXPECT_FALSE(index.insideSolid({-3000, 2000}));
}

// --- rebuildIfStale version gating -------------------------------------------

// After a rebuild, mutating the world (adding a door bumps version) is reflected by
// the next rebuildIfStale; a call with unchanged version does not rebuild.
TEST_F(GeometryIndexTest, RebuildIfStaleTracksVersion) {
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, {0, 0}, {4000, 0});

	GeometryIndex index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();
	ASSERT_EQ(index.occluderCount(), 4u); // solid wall
	const std::uint64_t generation = index.generation();

	// No mutation: another rebuildIfStale is a no-op and the cache is unchanged.
	const std::uint64_t versionBefore = world.version();
	index.rebuildIfStale();
	EXPECT_EQ(index.occluderCount(), 4u);
	EXPECT_EQ(index.generation(), generation);

	// Cut a built door: version bumps, next rebuildIfStale reflects the gap.
	addBuiltOpening(world, seg, 0.5F, "Door");
	EXPECT_NE(world.version(), versionBefore);

	index.rebuildIfStale();
	EXPECT_EQ(index.occluderCount(), 8u) << "two pieces, each two faces, a cap, and a jamb";

	std::vector<OccluderSegment> occluders;
	index.queryOccluders({2000, 0}, kFarSightMm, occluders);
	EXPECT_TRUE(sees(occluders, {2000, 3000}, {2000, -3000})) << "rebuild should now show the door gap";
}

// hasWorld / no-world inertness.
TEST_F(GeometryIndexTest, NoWorldIsInert) {
	GeometryIndex index;
	EXPECT_FALSE(index.hasWorld());
	index.rebuildIfStale(); // safe no-op
	EXPECT_EQ(index.occluderCount(), 0u);
}

// A built opening's record holds its wall, its type, whether it passes sight, and the stretch
// of each wall face across it, 3 mm outside the face, from one jamb to the other.
TEST_F(GeometryIndexTest, OpeningRecordHoldsItsFaceSpansAndTransparency) {
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, {0, 0}, {4000, 0});
	addBuiltOpening(world, seg, 0.5F, "Window");

	GeometryIndex index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();

	ASSERT_EQ(index.builtOpenings().size(), 1u);
	const GeometryIndex::OpeningRecord& rec = index.builtOpenings().front();
	EXPECT_EQ(rec.segment, seg);
	EXPECT_EQ(rec.type, "Window");
	EXPECT_TRUE(rec.transparentToSight);
	const std::int64_t outside = halfThickness(world) + 3;
	EXPECT_EQ(rec.leftFace.start, (Vec2i64{1700, outside}));
	EXPECT_EQ(rec.leftFace.end, (Vec2i64{2300, outside}));
	EXPECT_EQ(rec.rightFace.start, (Vec2i64{1700, -outside}));
	EXPECT_EQ(rec.rightFace.end, (Vec2i64{2300, -outside}));
}

// --- Sight polygon -----------------------------------------------------------

// The visibility polygon of an observer beside a wall runs along the wall's near
// face, and no point of the band past that face is inside it.
TEST_F(GeometryIndexTest, SightPolygonEndsAtTheNearFace) {
	ConstructionWorld world;
	buildWall(world, {0, 0}, {4000, 0});
	const std::int64_t				   half = halfThickness(world);
	const std::vector<OccluderSegment> occluders = occludersOf(world);
	const geometry::Ring			   polygon	 = geometry::computeVisibilityPolygon({1500, 2500}, 20000, occluders);
	ASSERT_GE(polygon.size(), 3u);

	constexpr std::int64_t kOnTheFaceMm = 1; // hits are snapped to the millimetre
	bool				   alongTheFace = false;
	for (const Vec2i64& vertex : polygon) {
		if (vertex.x >= 0 && vertex.x <= 4000 && std::llabs(vertex.y) <= half + kOnTheFaceMm) {
			EXPECT_LE(std::llabs(vertex.y - half), kOnTheFaceMm)
				<< "vertex (" << vertex.x << ", " << vertex.y << ") is not on the near face";
			alongTheFace = true;
		}
	}
	EXPECT_TRUE(alongTheFace);
	for (std::int64_t x = 50; x < 4000; x += 50) {
		for (std::int64_t y = -half; y < half; y += 10) {
			EXPECT_EQ(geometry::pointInPolygon({x, y}, polygon), geometry::PointInPolygon::Outside)
				<< "(" << x << ", " << y << ") is in sight";
		}
	}
}

// An eye inside a wall's band (nav carves walls out, so only by mistake) sees the
// inside of the band and nothing past it, without failing: the facing query culls
// nothing for it, in a closed room's band too when its sight leaves out the walls
// listed before the one it is in, which the winding round it still counts.
TEST_F(GeometryIndexTest, EyeInsideTheBandSeesOnlyTheBand) {
	{
		ConstructionWorld room;
		buildRoomWithADoor(room);
		for (const construction::WallSegment& wall : room.segments()) {
			if (construction::test::millimeters(room.getVertex(wall.v0)->point) == Vec2i64{4000, 4000}) {
				addBuiltOpening(room, wall.id, 0.3F, "Window"); // the south wall, run east to west
			}
		}
		GeometryIndex roomIndex;
		roomIndex.setConstructionWorld(&room);
		roomIndex.rebuildIfStale();
		const Vec2i64				 inSouthWall{2498, 4098};
		std::vector<OccluderSegment> all;
		std::vector<OccluderSegment> facing;
		roomIndex.queryOccluders(inSouthWall, 1500, all);
		ASSERT_TRUE(roomIndex.insideSolid(inSouthWall));
		EXPECT_FALSE(roomIndex.queryFacingOccluders(inSouthWall, 1500, facing));
		EXPECT_EQ(facing.size(), all.size());
	}

	ConstructionWorld world;
	buildWall(world, {0, 0}, {4000, 0});
	const std::int64_t half = halfThickness(world);
	GeometryIndex	   index;
	index.setConstructionWorld(&world);
	index.rebuildIfStale();
	std::vector<OccluderSegment> occluders;
	index.queryFacingOccluders({2000, 0}, 20000, occluders);
	EXPECT_EQ(occluders.size(), 4u);
	const geometry::Ring polygon = geometry::computeVisibilityPolygon({2000, 0}, 20000, occluders);
	ASSERT_GE(polygon.size(), 3u);
	EXPECT_NE(geometry::pointInPolygon({2000, 0}, polygon), geometry::PointInPolygon::Outside);
	for (const Vec2i64& vertex : polygon) {
		EXPECT_LE(std::llabs(vertex.y), half);
		EXPECT_GE(vertex.x, 0);
		EXPECT_LE(vertex.x, 4000);
	}
}

