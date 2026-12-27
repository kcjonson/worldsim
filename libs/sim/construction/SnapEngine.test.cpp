#include "SnapEngine.h"
#include <construction/ConstructionPoints.test.h>

#include "ConstructionValidator.h"
#include "ConstructionWorld.h"
#include "CourtyardFloor.test.h"
#include "RectangleSnap.h"
#include "RoomDetection.h"
#include "SnapGuidesDetail.h"
#include "SnapTestFixtures.h"
#include "WallHostInvariant.test.h"
#include "WallJoin.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>
#include <offset/WallOffset.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <gtest/gtest.h>
#include <limits>
#include <numeric>
#include <numbers>
#include <optional>
#include <sstream>
#include <string>
#include <test-support/RepoRoot.h>
#include <tuple>
#include <utility>
#include <vector>

using namespace construction;
using assets::ConstructionRegistry;
using assets::SnappingConfig;
using ::cedar::Vec2;

namespace {

	// Defaults match assets/config/construction/snapping.xml: angle 15 deg,
	// vertexSnapRadius 0.4 m, edgeSnapRadius 0.3 m, originCloseRadius 0.5 m.
	SnappingConfig defaults() {
		return SnappingConfig{};
	}

	float dist(Vec2 a, Vec2 b) {
		return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
	}

	// Every helper on unless a case says otherwise (D12, Tests), set here so no test depends
	// on the player's defaults.
	const DrawingAids kAllAids = snap_test::guideAidsOn();

	SnapInput input(bool freeform = false, float originCloseRadiusMeters = -1.0F, const DrawingAids& aids = kAllAids) {
		return SnapInput{.aids = aids, .freeform = freeform, .originCloseRadiusMeters = originCloseRadiusMeters};
	}

	bool isGuide(SnapKind kind) {
		return kind == SnapKind::GuideLine || kind == SnapKind::GuideCrossing;
	}

	SnapInput wallInput(bool freeform, std::int64_t wallHalfThicknessMm, float originCloseRadiusMeters = -1.0F) {
		return SnapInput{
			.aids = kAllAids,
			.freeform = freeform,
			.originCloseRadiusMeters = originCloseRadiusMeters,
			.wallHalfThicknessMm = wallHalfThicknessMm,
		};
	}

} // namespace

TEST(SnapEngine, InputBuiltFromATemporaryAidsSurvivesACopy) {
	SnapInput built = input(/*freeform=*/false, /*originCloseRadiusMeters=*/-1.0F, DrawingAids{.angleSteps = true});
	SnapInput copy;
	copy = built;
	built.aids = DrawingAids{};
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	const auto		  r = engine.snap({{0.0F, 0.0F}}, {5.0F, 0.4F}, copy);
	EXPECT_EQ(r.kind, SnapKind::Angle);
}

TEST(SnapEngine, FirstPointFreeWhenNoGeometry) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	auto			  r = engine.snap({}, {3.3F, 2.7F}, input(/*freeform=*/false));
	EXPECT_EQ(r.kind, SnapKind::None);
	EXPECT_FLOAT_EQ(r.point.x, 3.3F);
	EXPECT_FLOAT_EQ(r.point.y, 2.7F);
}

TEST(SnapEngine, AngleSnapsToAxis) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// One point at origin; cursor near +x but a few degrees off. With no previous
	// segment the reference is the +x axis, so it should snap to 0 deg.
	std::vector<Vec2> points = {{0.0F, 0.0F}};
	const float		  len = 5.0F;
	const float		  off = 5.0F * (std::numbers::pi_v<float> / 180.0F); // 5 deg
	Vec2			  cursor{len * std::cos(off), len * std::sin(off)};
	auto			  r = engine.snap(points, cursor, input(/*freeform=*/false));
	EXPECT_EQ(r.kind, SnapKind::Angle);
	EXPECT_NEAR(r.point.y, 0.0F, 1e-3F); // snapped onto the axis
	EXPECT_NEAR(r.point.x, len, 1e-3F);	 // distance preserved
}

TEST(SnapEngine, GuideRightAngleOffPreviousSegment) {
	SnappingConfig	  config = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(config, world, snap_test::landingFrame());
	// The 90-degree turn off the previous edge is the shape's perpendicular through the
	// previous point, caught by angle (2.9 degrees off it as seen from (6, 0)).
	std::vector<Vec2> points = {{0.0F, 0.0F}, {6.0F, 0.0F}};
	auto			  result = engine.snap(points, {6.2F, 4.0F}, input(/*freeform=*/false));
	EXPECT_EQ(result.kind, SnapKind::GuideLine);
	EXPECT_NEAR(result.point.x, 6.0F, 1e-3F);
	EXPECT_NEAR(result.point.y, 4.0F, 1e-3F);
	ASSERT_EQ(result.guideCount, 1U);
	EXPECT_EQ(result.guides[0].source, GuideSource::DrawnShape);
	EXPECT_TRUE(result.guides[0].rightAngle);
}

TEST(SnapEngine, FreeformSuppressesGuidesAndAngleSteps) {
	SnappingConfig	  config = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(config, world, snap_test::landingFrame());
	// One cursor on the north-south guide through the point, one a few degrees off +x that
	// only the angle step takes. Freeform (Alt) leaves both raw.
	const std::vector<Vec2>			points = {{0.0F, 0.0F}};
	const std::pair<Vec2, SnapKind> cases[] = {{{0.2F, 5.0F}, SnapKind::GuideLine}, {{5.0F, 0.44F}, SnapKind::Angle}};
	for (const auto& [cursor, snapped] : cases) {
		EXPECT_EQ(engine.snap(points, cursor, input(/*freeform=*/false)).kind, snapped);
		const SnapResult result = engine.snap(points, cursor, input(/*freeform=*/true));
		EXPECT_EQ(result.kind, SnapKind::None);
		EXPECT_EQ(result.guideCount, 0U);
		EXPECT_FLOAT_EQ(result.point.x, cursor.x);
		EXPECT_FLOAT_EQ(result.point.y, cursor.y);
	}
}

TEST(SnapEngine, OriginCloseWithinRadius) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	std::vector<Vec2> points = {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 5.0F}};
	// Cursor 0.3 m from origin, inside the 0.5 m close radius.
	auto r = engine.snap(points, {0.3F, 0.0F}, input(/*freeform=*/false));
	EXPECT_EQ(r.kind, SnapKind::Origin);
	EXPECT_TRUE(r.closesShape());
	EXPECT_FLOAT_EQ(r.point.x, 0.0F);
	EXPECT_FLOAT_EQ(r.point.y, 0.0F);
}

TEST(SnapEngine, NoOriginCloseBeforeThreePoints) {
	SnappingConfig	  config = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(config, world, snap_test::landingFrame());
	// The shape's first edge line catches it instead.
	std::vector<Vec2> points = {{0.0F, 0.0F}, {6.0F, 0.0F}};
	auto			  result = engine.snap(points, {0.3F, 0.2F}, input(/*freeform=*/false));
	EXPECT_EQ(result.kind, SnapKind::GuideLine);
	EXPECT_NEAR(result.point.x, 0.3F, 1e-4F);
	EXPECT_NEAR(result.point.y, 0.0F, 1e-4F);
}

TEST(SnapEngine, OriginCloseRadiusOverrideEnlargesCatchRange) {
	SnappingConfig	  cfg = defaults(); // originCloseRadius 0.5 m
	ConstructionWorld world;
	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	std::vector<Vec2> points = {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 5.0F}};
	// 0.7 m from origin: outside the 0.5 m default, inside a 1.5 m override (the
	// zoom-stable radius the foundation tool passes so closing stays reachable when
	// zoomed out).
	auto r = engine.snap(points, {0.7F, 0.0F}, input(/*freeform=*/false, /*originCloseRadiusMeters=*/1.5F));
	EXPECT_EQ(r.kind, SnapKind::Origin);
	EXPECT_TRUE(r.closesShape());
}

TEST(SnapEngine, OriginCloseRadiusDefaultIgnoresOverride) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	std::vector<Vec2> points = {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 5.0F}};
	// Same 0.7 m cursor with no override (negative -> config 0.5 m): no close. Proves
	// the wider radius is an explicit per-call override, not a silent global change.
	auto r = engine.snap(points, {0.7F, 0.0F}, input(/*freeform=*/false));
	EXPECT_NE(r.kind, SnapKind::Origin);
}

TEST(SnapEngine, SnapsToExistingVertex) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	// Commit a square; its vertices become snap targets.
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 5.0F}, {0.0F, 5.0F}};
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood").ok());

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor 0.2 m from the (5,5) corner, inside the 0.4 m vertex radius. No
	// in-progress points, so vertex snap wins.
	auto r = engine.snap({}, {5.15F, 5.1F}, input(/*freeform=*/false));
	EXPECT_EQ(r.kind, SnapKind::Vertex);
	EXPECT_FLOAT_EQ(r.point.x, 5.0F);
	EXPECT_FLOAT_EQ(r.point.y, 5.0F);
}

TEST(SnapEngine, SnapsToExistingEdge) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 5.0F}, {0.0F, 5.0F}};
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood").ok());

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor just outside the bottom edge midpoint (y = -0.2), within 0.3 m edge
	// radius but outside any vertex radius.
	auto r = engine.snap({}, {2.5F, -0.2F}, input(/*freeform=*/false));
	EXPECT_EQ(r.kind, SnapKind::Edge);
	EXPECT_NEAR(r.point.y, 0.0F, 1e-4F);
	EXPECT_NEAR(r.point.x, 2.5F, 1e-4F);
	EXPECT_LT(dist(r.point, {2.5F, 0.0F}), 1e-3F);
}

// --- Guides ------------------------------------------------------------------
// The north and south lock is that guide pair through each node; the cases are the
// tuned prototype's (D12, Tests). The rest of the guide cases are in SnapGuides.test.cpp.

TEST(SnapEngine, GuideShapeLinesCrossAtSquareCorner) {
	SnappingConfig	  config = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(config, world, snap_test::landingFrame());
	std::vector<Vec2> points = {{0.0F, 0.0F}, {6.0F, 0.0F}, {6.0F, 6.0F}};
	auto			  result = engine.snap(points, {0.15F, 5.9F}, input());
	EXPECT_EQ(result.kind, SnapKind::GuideCrossing);
	EXPECT_NEAR(result.point.x, 0.0F, 1e-4F);
	EXPECT_NEAR(result.point.y, 6.0F, 1e-4F);
	ASSERT_EQ(result.guideCount, 2U);
	EXPECT_EQ(result.guides[0].source, GuideSource::DrawnShape);
	EXPECT_EQ(result.guides[1].source, GuideSource::DrawnShape);
}

TEST(SnapEngine, GuideToleranceBoundary) {
	SnappingConfig	  config = defaults(); // tolerance 0.3 m
	ConstructionWorld world;
	snap_test::WorldSnaps engine(config, world, snap_test::landingFrame());
	// 0.35 m off the north-south line through the point: past the tolerance, so the angle step.
	auto result = engine.snap({{0.0F, 0.0F}}, {0.35F, 5.0F}, input());
	EXPECT_EQ(result.kind, SnapKind::Angle);
	EXPECT_NEAR(result.point.x, 0.0F, 1e-4F);
	EXPECT_NEAR(result.point.y, 5.012235F, 1e-4F);
}

TEST(SnapEngine, GuideCommittedCornersFollowAlignToExisting) {
	SnappingConfig	  config = defaults();
	ConstructionWorld world;
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(std::vector<Vec2>{{3.0F, 10.0F}, {6.0F, 10.0F}, {6.0F, 12.0F}, {3.0F, 12.0F}}), "Wood").ok());
	snap_test::WorldSnaps engine(config, world, snap_test::landingFrame());
	auto	   result = engine.snap({}, {-2.0F, 10.2F}, input());
	EXPECT_EQ(result.kind, SnapKind::GuideLine);
	EXPECT_NEAR(result.point.x, -2.0F, 1e-4F);
	EXPECT_NEAR(result.point.y, 10.0F, 1e-4F);
	DrawingAids alignOff = kAllAids;
	alignOff.alignToExistingBuildings = false;
	EXPECT_EQ(engine.snap({}, {-2.0F, 10.2F}, input(/*freeform=*/false, /*originCloseRadiusMeters=*/-1.0F, alignOff)).kind, SnapKind::None);
}

TEST(SnapEngine, GuideRangeExcludesFarCorners) {
	SnappingConfig	  config = defaults(); // guide range 8 m
	ConstructionWorld world;
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(std::vector<Vec2>{{3.0F, 10.0F}, {6.0F, 10.0F}, {6.0F, 12.0F}, {3.0F, 12.0F}}), "Wood").ok());
	snap_test::WorldSnaps engine(config, world, snap_test::landingFrame());
	// The nearest corner, (3, 10), is 9 m away.
	EXPECT_EQ(engine.snap({}, {-6.0F, 10.2F}, input()).kind, SnapKind::None);
}

TEST(SnapEngine, AngleStepsOffFallsToRaw) {
	SnappingConfig	  config = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(config, world, snap_test::landingFrame());
	// The AngleSnapsToAxis cursor, 5 degrees off +x: with angle steps off it stays raw.
	std::vector<Vec2> points = {{0.0F, 0.0F}};
	const Vec2		  cursor{5.0F * std::cos(0.0873F), 5.0F * std::sin(0.0873F)};
	DrawingAids		  aids = kAllAids;
	aids.angleSteps = false;
	auto result = engine.snap(points, cursor, input(/*freeform=*/false, /*originCloseRadiusMeters=*/-1.0F, aids));
	EXPECT_EQ(result.kind, SnapKind::None);
	EXPECT_EQ(result.guideCount, 0U);
	EXPECT_FLOAT_EQ(result.point.x, cursor.x);
	EXPECT_FLOAT_EQ(result.point.y, cursor.y);
}

TEST(SnapEngine, NorthAndSouthGuidesOffLeaveTheAngleStep) {
	SnappingConfig	  config = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(config, world, snap_test::landingFrame());
	// 0.15 m off the north-south line through the only point: with the north and south guides off
	// nothing else draws a line there, and the angle step takes it (90 degrees off +x,
	// distance kept).
	std::vector<Vec2> points = {{0.0F, 0.0F}};
	const Vec2		  cursor{0.15F, 3.0F};
	DrawingAids		  aids = kAllAids;
	aids.guidesFromNorthAndSouth = false;
	auto result = engine.snap(points, cursor, input(/*freeform=*/false, /*originCloseRadiusMeters=*/-1.0F, aids));
	EXPECT_EQ(result.kind, SnapKind::Angle);
	EXPECT_NEAR(result.point.x, 0.0F, 1e-4F);
	EXPECT_NEAR(result.point.y, dist(cursor, points.front()), 1e-4F);
	ASSERT_EQ(result.guideCount, 1U);
	EXPECT_EQ(result.guides[0].relation, GuideRelation::AngleStep);
	EXPECT_EQ(result.guides[0].source, GuideSource::NorthAndSouth);
	EXPECT_TRUE(result.guides[0].throughPreviousPoint);

	// Both off: nothing but the raw cursor.
	aids.angleSteps = false;
	EXPECT_EQ(engine.snap(points, cursor, input(/*freeform=*/false, /*originCloseRadiusMeters=*/-1.0F, aids)).kind, SnapKind::None);
}

TEST(SnapEngine, NearestFoundationCornerAndEdgeNameTheirFoundation) {
	ConstructionWorld world;
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(std::vector<Vec2>{{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 5.0F}, {0.0F, 5.0F}}), "Wood").ok());
	const auto second = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(std::vector<Vec2>{{10.0F, 0.0F}, {15.0F, 0.0F}, {15.0F, 5.0F}, {10.0F, 5.0F}}), "Wood");
	ASSERT_TRUE(second.ok());

	const auto corner = nearestShapeCorner(foundationSnapShapes(world, snap_test::landingFrame()), {15.1F, 5.2F}, 0.4F);
	ASSERT_TRUE(corner.has_value());
	EXPECT_EQ(corner->shape.id, second.id);
	EXPECT_EQ(geometry::quantize(corner->point), world.get(second.id)->ringMillimeters[corner->vertexIndex]);
	EXPECT_FALSE(nearestShapeCorner(foundationSnapShapes(world, snap_test::landingFrame()), {7.5F, 2.5F}, 0.4F).has_value());

	const auto edge = nearestShapeEdge(foundationSnapShapes(world, snap_test::landingFrame()), {12.5F, -0.2F}, 0.3F);
	ASSERT_TRUE(edge.has_value());
	EXPECT_EQ(edge->shape.id, second.id);
	EXPECT_NEAR(edge->point.x, 12.5F, 1e-4F);
	EXPECT_NEAR(edge->point.y, 0.0F, 1e-4F);
	EXPECT_NEAR(edge->distanceMeters, 0.2F, 1e-4F);
	EXPECT_FALSE(nearestShapeEdge(foundationSnapShapes(world, snap_test::landingFrame()), {7.5F, 2.5F}, 0.3F).has_value());
}

// A courtyard's corners and edges are caught as the outer ones are, from the open ground and from the floor: a floor's
// point lands on them, a wall's on the floor beside them, flush.
TEST(SnapEngine, ACourtyardsCornersAndEdgesAreCaughtLikeTheOuterOnes) {
	const SnappingConfig cfg;
	for (const world::test::TestPlace& place : world::test::kTestPlaces) {
		const world::Frame frame = world::Frame::at(construction::test::buildableAt(place));
		for (const construction::test::Lay& lay : construction::test::kLays) {
			SCOPED_TRACE(std::string(place.name) + ", " + std::to_string(lay.degrees) + " degrees");
			const geometry::RegionPolygon floor = construction::test::courtyardFloor(lay);
			const geometry::Ring&		  hole = floor.holes[0];
			ConstructionWorld			  world;
			const FoundationId			  id = construction::test::placeFloor(world, frame, floor);
			const snap_test::WorldSnaps	  engine(cfg, world, frame);
			for (std::size_t index = 0; index < hole.size(); ++index) {
				const std::size_t	  next = (index + 1) % hole.size();
				const geometry::Vec2d along = world::differenceMillimeters(hole[index], hole[next]);
				const geometry::Vec2d ontoFloor = geometry::Vec2d{-along.y, along.x} * (1.0 / geometry::length(along));
				for (const double off : {-150.0, 150.0}) {
					const Vec2 besideEdge = metersFloatOf(world::rounded(hole[index], along * 0.5 + ontoFloor * off));
					const auto edge = nearestShapeEdge(foundationSnapShapes(world, frame), besideEdge, cfg.edgeSnapRadiusMeters);
					ASSERT_TRUE(edge.has_value());
					EXPECT_EQ(edge->shape.id, id);
					EXPECT_EQ(edge->ringIndex, 1U);
					EXPECT_EQ(edge->edgeIndex, index);
					EXPECT_EQ(engine.snap({}, besideEdge, input()).kind, SnapKind::Edge);
					EXPECT_TRUE(geometry::vertexTouchesRing(committedPoint(engine.snap({}, besideEdge, input())), hole, 1));

					const SnapResult	  wall = engine.snapWall({}, besideEdge, wallInput(false, 100));
					const geometry::Vec2d from = world::differenceMillimeters(hole[index], committedPoint(wall));
					EXPECT_EQ(wall.kind, SnapKind::Edge);
					EXPECT_NEAR(from.x * ontoFloor.x + from.y * ontoFloor.y, 102.0, 1.0) << "on the floor side";

					const Vec2 besideCorner = metersFloatOf(world::rounded(hole[index], ontoFloor * off));
					const auto corner = nearestShapeCorner(foundationSnapShapes(world, frame), besideCorner, cfg.vertexSnapRadiusMeters);
					ASSERT_TRUE(corner.has_value());
					EXPECT_EQ(corner->ringIndex, 1U);
					EXPECT_EQ(corner->corner, hole[index]);
					EXPECT_EQ(committedPoint(engine.snap({}, besideCorner, input())), hole[index]);
					EXPECT_EQ(
						snapRectangleCorner(foundationSnapShapes(world, frame), cfg, kAllAids, besideCorner, std::nullopt, false).placed,
						hole[index]
					);
				}
				// A wall drawn from corner to corner stands on the floor the whole way.
				const auto end = [&](std::size_t at) {
					return committedPoint(engine.snapWall({}, metersFloatOf(hole[at]), wallInput(false, 100)));
				};
				EXPECT_NE(end(index), hole[index]);
				EXPECT_TRUE(bandContainedInRing(end(index), end(next), 100, floor));
			}
		}
	}
}

// The helpers' points keep to the same rule at a hole's edge as at the outer edge, with nothing catching the edge itself.
TEST(SnapEngine, AWallEndBesideACourtyardGoesOntoItsInsetLine) {
	SnappingConfig cfg;
	cfg.vertexSnapRadiusMeters = 0.001F;
	cfg.edgeSnapRadiusMeters = 0.001F;
	for (const construction::test::Lay& lay : construction::test::kLays) {
		SCOPED_TRACE(lay.degrees);
		ConstructionWorld world;
		construction::test::placeFloor(world, snap_test::landingFrame(), construction::test::courtyardFloor(lay));
		const snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
		const SnapInput	 helpersOff{.aids = snap_test::allAidsOff(), .wallHalfThicknessMm = 100};
		const auto		 landed = [&](double x, double y) {
			  return world::differenceMillimeters(
				  lay.point(0, 0), committedPoint(engine.snapWall({}, metersFloatOf(lay.point(x, y)), helpersOff))
			  );
		};
		const geometry::Vec2d onTheLine = world::differenceMillimeters(lay.point(0, 0), lay.point(3898, 7000));
		EXPECT_LT(geometry::length(landed(3950, 7000) - onTheLine), 2.0);
		const geometry::Vec2d byTheCorner = world::differenceMillimeters(lay.point(0, 0), lay.point(3950, 3898));
		EXPECT_LT(geometry::length(landed(3950, 3930) - byTheCorner), 2.0) << "onto the nearer line";
		const geometry::Vec2d clear = world::differenceMillimeters(lay.point(0, 0), lay.point(3000, 7000));
		EXPECT_LT(geometry::length(landed(3000, 7000) - clear), 1.0) << "deep on the floor it stays";
	}
}

// --- Wall snapping --------------------------------------------------------

namespace {

	geometry::Vec2i64 mm(float x, float y) {
		return geometry::quantize(Vec2{x, y});
	}

	// A 10x10 m foundation plus one interior wall from (2,2) to (8,2), Wood/Standard.
	// Returns the host foundation id via `host`.
	void buildHostAndWall(ConstructionWorld& world, FoundationId& host) {
		std::vector<Vec2> sq = {{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}, {0.0F, 10.0F}};
		auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
		ASSERT_TRUE(f.ok());
		host = f.id;
		auto seg = world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 2.0F), mm(8.0F, 2.0F), "Wood", "Standard", host, world.version());
		ASSERT_TRUE(seg.ok());
	}

} // namespace

TEST(SnapEngine, WallSnapFirstPointFreeWhenNoGeometry) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	auto			  r = engine.snapWall({}, {3.3F, 7.1F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(r.kind, SnapKind::None);
	EXPECT_FLOAT_EQ(r.point.x, 3.3F);
	EXPECT_FLOAT_EQ(r.point.y, 7.1F);
}

TEST(SnapEngine, WallSnapsToWallEndpoint) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = kInvalidFoundation;
	buildHostAndWall(world, host);

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor 0.2 m from the wall endpoint (8,2), inside the 0.4 m vertex radius.
	auto r = engine.snapWall({}, {8.15F, 2.1F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(r.kind, SnapKind::WallEndpoint);
	EXPECT_FLOAT_EQ(r.point.x, 8.0F);
	EXPECT_FLOAT_EQ(r.point.y, 2.0F);
	// The hit vertex is read by the WallTool to join the existing wall exactly.
	EXPECT_NE(r.hitVertex, kInvalidVertex);
	EXPECT_EQ(r.hitSegment, kInvalidSegment);
	EXPECT_EQ(world.getVertex(r.hitVertex)->millimeters, mm(8.0F, 2.0F));
}

TEST(SnapEngine, WallEndpointBeatsFoundationVertex) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	// Foundation corner at (0,0); a wall endpoint also at (0,0). The wall endpoint
	// must win on priority even though both are equidistant.
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}, {0.0F, 10.0F}};
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood").ok());
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(0.0F, 0.0F), mm(5.0F, 3.0F), "Wood", "Standard", 1, world.version()).ok());

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	auto	   r = engine.snapWall({}, {0.1F, 0.1F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(r.kind, SnapKind::WallEndpoint);
	EXPECT_FLOAT_EQ(r.point.x, 0.0F);
	EXPECT_FLOAT_EQ(r.point.y, 0.0F);
}

TEST(SnapEngine, WallSnapsToFoundationVertexWhenNoWallNear) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = kInvalidFoundation;
	buildHostAndWall(world, host); // wall is at y=2, far from the (10,10) corner

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor near the (10,10) foundation corner, no wall vertex within radius. The
	// wall tool insets the corner to the outer-face-flush miter (inward by the
	// 0.1 m half-thickness plus a small safety bias), so the snapped centerline sits
	// ON the foundation rather than on the perimeter. The miter of a right-angle
	// corner is inset equally on both axes: ~(9.9, 9.9), strictly inside the ring.
	auto r = engine.snapWall({}, {10.1F, 9.9F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(r.kind, SnapKind::Vertex);
	EXPECT_LT(r.point.x, 10.0F);
	EXPECT_LT(r.point.y, 10.0F);
	EXPECT_NEAR(r.point.x, 9.9F, 0.02F);
	EXPECT_NEAR(r.point.y, 9.9F, 0.02F);
	EXPECT_EQ(geometry::pointInPolygon(geometry::quantize(r.point), world.get(host)->ringMillimeters), geometry::PointInPolygon::Inside);
}

TEST(SnapEngine, WallSnapsToPointOnWallSegment) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = kInvalidFoundation;
	buildHostAndWall(world, host); // wall (2,2)->(8,2)

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor 0.2 m off the wall midpoint (5,2), within edge radius, far from both
	// endpoints and from any foundation vertex/edge. T-junction target.
	auto r = engine.snapWall({}, {5.0F, 2.2F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(r.kind, SnapKind::WallSegment);
	EXPECT_NEAR(r.point.x, 5.0F, 1e-3F);
	EXPECT_NEAR(r.point.y, 2.0F, 1e-3F);
	// hitSegment != kInvalidSegment is how the WallTool detects a T-junction.
	EXPECT_NE(r.hitSegment, kInvalidSegment);
	EXPECT_EQ(r.hitVertex, kInvalidVertex);
}

TEST(SnapEngine, WallSegmentEndpointDoesNotReportTJunction) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = kInvalidFoundation;
	buildHostAndWall(world, host); // wall (2,2)->(8,2)

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor just past the (8,2) endpoint along the wall's axis (8.2,2): beyond the
	// 0.4 m vertex radius (0.2 m away, in radius -> would be an endpoint hit), so
	// move it OUTSIDE the vertex radius but still within edge radius of the segment's
	// end. The projection clamps to the endpoint, so this must NOT be WallSegment.
	// Place it 0.45 m past the end (outside the 0.4 m vertex radius) and 0.1 m off
	// axis: the perpendicular foot lands past t=1, so no interior point-on-wall.
	auto r = engine.snapWall({}, {8.45F, 2.1F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_NE(r.kind, SnapKind::WallSegment);
	EXPECT_EQ(r.hitSegment, kInvalidSegment);
}

TEST(SnapEngine, WallSegmentMidSpanReportsTJunction) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = kInvalidFoundation;
	buildHostAndWall(world, host); // wall (2,2)->(8,2)

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Mid-span (5,2), perpendicular foot strictly interior: a genuine T-junction.
	auto r = engine.snapWall({}, {5.0F, 2.25F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(r.kind, SnapKind::WallSegment);
	EXPECT_NE(r.hitSegment, kInvalidSegment);
	EXPECT_EQ(r.hitVertex, kInvalidVertex);
	EXPECT_NEAR(r.point.x, 5.0F, 1e-3F);
	EXPECT_NEAR(r.point.y, 2.0F, 1e-3F);
}

TEST(SnapEngine, WallVertexBeatsPointOnSegment) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = kInvalidFoundation;
	buildHostAndWall(world, host); // endpoints (2,2) and (8,2)

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Near the (2,2) endpoint: both a wall-vertex and a point-on-segment target are
	// in range, the endpoint must win.
	auto r = engine.snapWall({}, {2.1F, 2.1F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(r.kind, SnapKind::WallEndpoint);
	EXPECT_FLOAT_EQ(r.point.x, 2.0F);
	EXPECT_FLOAT_EQ(r.point.y, 2.0F);
}

TEST(SnapEngine, WallGuideRightAngleOffPreviousChainPoint) {
	SnappingConfig	  config = defaults();
	ConstructionWorld world; // empty: only the chain's own lines
	snap_test::WorldSnaps engine(config, world, snap_test::landingFrame());
	// Chain heading +y; a cursor heading +x 0.8 m off the corner's east-west line, 5.7
	// degrees off it as seen from the corner, is caught by angle on the chain's
	// perpendicular: a 90-degree turn flat off the corner.
	std::vector<Vec2> points = {{1.0F, 1.0F}, {1.0F, 6.0F}};
	auto			  result = engine.snapWall(points, {9.0F, 6.8F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(result.kind, SnapKind::GuideLine);
	EXPECT_NEAR(result.point.x, 9.0F, 1e-3F);
	EXPECT_NEAR(result.point.y, points.back().y, 1e-3F);
	ASSERT_EQ(result.guideCount, 1U);
	EXPECT_TRUE(result.guides[0].rightAngle);
}

TEST(SnapEngine, WallFreeformSuppressesGuidesAndAngleSteps) {
	SnappingConfig	  config = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(config, world, snap_test::landingFrame());
	// As FreeformSuppressesGuidesAndAngleSteps, for the wall tool.
	const std::vector<Vec2>			points = {{1.0F, 1.0F}};
	const std::pair<Vec2, SnapKind> cases[] = {{{1.2F, 6.0F}, SnapKind::GuideLine}, {{6.0F, 1.44F}, SnapKind::Angle}};
	for (const auto& [cursor, snapped] : cases) {
		EXPECT_EQ(engine.snapWall(points, cursor, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100)).kind, snapped);
		const SnapResult result = engine.snapWall(points, cursor, wallInput(/*freeform=*/true, /*wallHalfThicknessMm=*/100));
		EXPECT_EQ(result.kind, SnapKind::None);
		EXPECT_EQ(result.guideCount, 0U);
		EXPECT_FLOAT_EQ(result.point.x, cursor.x);
		EXPECT_FLOAT_EQ(result.point.y, cursor.y);
	}
}

// --- Closing a wall chain on its first point --------------------------------

namespace {

	// A chain of kMinClosingWallChainPoints or more whose first point is `first`; the rest sit far from it.
	std::vector<Vec2> chainFrom(Vec2 first) {
		return {first, {first.x + 4.0F, first.y}, {first.x + 4.0F, first.y + 4.0F}, {first.x, first.y + 4.0F}};
	}

} // namespace

TEST(SnapEngine, WallChainStartedOnAFoundationEdgeSnapsBackToItsFirstPoint) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}, {0.0F, 10.0F}};
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood").ok());
	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());

	const SnapResult start = engine.snapWall({}, {5.0F, -0.2F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	ASSERT_EQ(start.kind, SnapKind::Edge);
	const std::vector<Vec2> chain = chainFrom(start.point);
	// 0.38 m from the first point and 0.25 m from the edge: the edge would take it without the close.
	const Vec2 cursor{5.35F, 0.25F};
	ASSERT_LT(dist(cursor, chain.front()), cfg.originCloseRadiusMeters);
	const SnapResult r = engine.snapWall(chain, cursor, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(r.kind, SnapKind::Origin);
	EXPECT_TRUE(r.closesShape());
	EXPECT_EQ(r.point.x, chain.front().x);
	EXPECT_EQ(r.point.y, chain.front().y);
	EXPECT_TRUE(closesWallChain(snap_test::stored(chain), snap_test::stored(r.point)));
}

TEST(SnapEngine, WallOriginCloseHonorsTheRadius) {
	SnappingConfig			cfg = defaults(); // originCloseRadius 0.5 m
	ConstructionWorld		world;
	snap_test::WorldSnaps	engine(cfg, world, snap_test::landingFrame());
	const std::vector<Vec2> chain = chainFrom({2.0F, 2.0F});
	// 0.6 m off in x, 0.4 m off in y: outside the radius and both axis locks.
	const Vec2		 cursor{2.6F, 1.6F};
	const SnapResult outside = engine.snapWall(chain, cursor, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_NE(outside.kind, SnapKind::Origin);
	EXPECT_FALSE(closesWallChain(snap_test::stored(chain), snap_test::stored(outside.point)));
	// The wall tool passes its zoom-stable radius, as the foundation tool does.
	const SnapResult enlarged =
		engine.snapWall(chain, cursor, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100, /*originCloseRadiusMeters=*/1.0F));
	EXPECT_EQ(enlarged.kind, SnapKind::Origin);
}

TEST(SnapEngine, WallNoOriginCloseBeforeMinClosingPoints) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// 0.35 m from the first point: inside the radius, outside the X axis lock.
	const std::vector<Vec2> chain = {{2.0F, 2.0F}, {6.0F, 2.0F}};
	ASSERT_LT(chain.size(), kMinClosingWallChainPoints);
	const SnapResult r = engine.snapWall(chain, {2.35F, 2.1F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_NE(r.kind, SnapKind::Origin);
	EXPECT_NE(r.point.x, chain.front().x);
}

TEST(SnapEngine, WallFreeformSkipsOriginClose) {
	SnappingConfig			cfg = defaults();
	ConstructionWorld		world;
	snap_test::WorldSnaps	engine(cfg, world, snap_test::landingFrame());
	const std::vector<Vec2> chain = chainFrom({2.0F, 2.0F});
	const Vec2				cursor{2.35F, 2.1F};
	ASSERT_LT(dist(cursor, chain.front()), cfg.originCloseRadiusMeters);
	const SnapResult r = engine.snapWall(chain, cursor, wallInput(/*freeform=*/true, /*wallHalfThicknessMm=*/100));
	EXPECT_NE(r.kind, SnapKind::Origin);
	EXPECT_FALSE(r.closesShape());
	EXPECT_FALSE(closesWallChain(snap_test::stored(chain), snap_test::stored(r.point)));
	EXPECT_EQ(r.point.x, cursor.x);
	EXPECT_EQ(r.point.y, cursor.y);
}

TEST(SnapEngine, FoundationOriginCloseIgnoresFreeform) {
	SnappingConfig			cfg = defaults();
	ConstructionWorld		world;
	snap_test::WorldSnaps	engine(cfg, world, snap_test::landingFrame());
	const std::vector<Vec2> points = {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 5.0F}};
	EXPECT_EQ(engine.snap(points, {0.3F, 0.0F}, input(/*freeform=*/true)).kind, SnapKind::Origin);
	EXPECT_EQ(engine.snap(points, {0.3F, 0.0F}, input(/*freeform=*/false)).kind, SnapKind::Origin);
}

TEST(SnapEngine, WallOriginCloseBeatsFoundationVertex) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}, {0.0F, 10.0F}};
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood").ok());
	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// The cursor is 0.35 m from both the (0,0) corner and the first point.
	const std::vector<Vec2> chain = chainFrom({0.5F, 0.5F});
	const SnapResult		r = engine.snapWall(chain, {0.25F, 0.25F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(r.kind, SnapKind::Origin);
	EXPECT_EQ(r.point.x, chain.front().x);
	EXPECT_EQ(r.point.y, chain.front().y);
}

TEST(SnapEngine, WallOriginCloseBeatsWallEndpointAndSegment) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = kInvalidFoundation;
	buildHostAndWall(world, host); // wall (2,2)->(8,2)
	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());

	// 0.25 m from the (2,2) endpoint and from the first point.
	const std::vector<Vec2> nearEndpoint = chainFrom({2.4F, 2.3F});
	const SnapResult		overEndpoint =
		engine.snapWall(nearEndpoint, {2.2F, 2.15F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(overEndpoint.kind, SnapKind::Origin);
	EXPECT_EQ(overEndpoint.hitVertex, kInvalidVertex);

	// 0.2 m from the wall's interior and 0.3 m from the first point.
	const std::vector<Vec2> nearSegment = chainFrom({5.0F, 2.5F});
	const SnapResult overSegment = engine.snapWall(nearSegment, {5.0F, 2.2F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(overSegment.kind, SnapKind::Origin);
	EXPECT_EQ(overSegment.hitSegment, kInvalidSegment);
	EXPECT_EQ(overSegment.point.y, 2.5F);
}

// --- Outer-face-flush alignment -------------------------------------------

TEST(SnapEngine, WallSnapInsetsFromFoundationEdge) {
	SnappingConfig	  cfg = defaults(); // edgeSnapRadius 0.3 m
	ConstructionWorld world;
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}, {0.0F, 10.0F}};
	auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
	ASSERT_TRUE(f.ok());

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor 0.2 m below the bottom-edge midpoint, within edge radius and far from
	// corners. The wall snap insets inward (+y) by ~0.1 m so the band sits ON the
	// foundation, instead of landing the centerline on the perimeter (y = 0).
	auto r = engine.snapWall({}, {5.0F, -0.2F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/100));
	EXPECT_EQ(r.kind, SnapKind::Edge);
	EXPECT_NEAR(r.point.x, 5.0F, 1e-3F);
	EXPECT_GT(r.point.y, 0.0F); // pushed inward, not on the boundary
	EXPECT_NEAR(r.point.y, 0.1F, 0.02F);
	EXPECT_EQ(geometry::pointInPolygon(geometry::quantize(r.point), world.get(f.id)->ringMillimeters), geometry::PointInPolygon::Inside);
}

TEST(SnapEngine, WallSnapZeroThicknessDoesNotInset) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}, {0.0F, 10.0F}};
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood").ok());

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// A zero-thickness preset has no band to keep inside, so the snap lands exactly on
	// the edge (no inset) -- the degenerate case the validator accepts as on-boundary.
	auto r = engine.snapWall({}, {5.0F, -0.2F}, wallInput(/*freeform=*/false, /*wallHalfThicknessMm=*/0));
	EXPECT_EQ(r.kind, SnapKind::Edge);
	EXPECT_NEAR(r.point.x, 5.0F, 1e-4F);
	EXPECT_NEAR(r.point.y, 0.0F, 1e-4F);
}

TEST(SnapEngine, OuterFaceFlushCornerMitersInward) {
	ConstructionWorld world;
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}, {0.0F, 10.0F}};
	auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
	ASSERT_TRUE(f.ok());
	const auto& ring = world.get(f.id)->ringMillimeters;

	// Right-angle corner (10,10) at index 2: the miter insets equally on both axes.
	const Vec2 m = geometry::dequantize(outerFaceFlushCorner(ring, 2, /*halfThicknessMm=*/100));
	EXPECT_LT(m.x, 10.0F);
	EXPECT_LT(m.y, 10.0F);
	EXPECT_NEAR(m.x, 9.9F, 0.02F);
	EXPECT_NEAR(m.y, 9.9F, 0.02F);
	EXPECT_EQ(geometry::pointInPolygon(geometry::quantize(m), ring), geometry::PointInPolygon::Inside);

	// Zero thickness returns the raw corner unchanged.
	const Vec2 raw = geometry::dequantize(outerFaceFlushCorner(ring, 2, /*halfThicknessMm=*/0));
	EXPECT_FLOAT_EQ(raw.x, 10.0F);
	EXPECT_FLOAT_EQ(raw.y, 10.0F);
}

TEST(SnapEngine, OuterFaceFlushCornerOnDiagonalFoundationStaysInside) {
	ConstructionWorld world;
	// A diamond (square rotated 45 deg): every edge runs diagonally, so the inward
	// offset is irrational and exercises the millimeter-rounding safety bias.
	std::vector<Vec2> diamond = {{6.0F, 0.0F}, {12.0F, 6.0F}, {6.0F, 12.0F}, {0.0F, 6.0F}};
	auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(diamond), "Wood");
	ASSERT_TRUE(f.ok());
	const auto& ring = world.get(f.id)->ringMillimeters;

	for (std::size_t i = 0; i < ring.size(); ++i) {
		const Vec2 m = geometry::dequantize(outerFaceFlushCorner(ring, i, /*halfThicknessMm=*/100));
		EXPECT_EQ(geometry::pointInPolygon(geometry::quantize(m), ring), geometry::PointInPolygon::Inside)
			<< "miter for diamond corner " << i << " must be strictly inside";
	}
}


namespace {

	assets::ThicknessPreset presetOfHalfThickness(std::int64_t halfThicknessMm) {
		assets::ThicknessPreset preset;
		preset.thicknessMm = 2 * halfThicknessMm;
		preset.halfThicknessMm = halfThicknessMm;
		preset.thicknessMeters = static_cast<float>(preset.thicknessMm) / 1000.0F;
		return preset;
	}

	// The inset corner a wall of `halfThicknessMm` takes at the ring's vertex (x, y), placed to the millimetre.
	Vec2 insetCornerAt(const geometry::Ring& ring, double x, double y, std::int64_t halfThicknessMm) {
		for (std::size_t index = 0; index < ring.size(); ++index) {
			if (ring[index] == snap_test::millimeters(x, y)) {
				return geometry::dequantize(outerFaceFlushCorner(ring, index, halfThicknessMm));
			}
		}
		ADD_FAILURE() << "no corner at " << x << ", " << y;
		return {};
	}

	SnapInput wallAids(const DrawingAids& aids, std::int64_t halfThicknessMm) {
		return SnapInput{.aids = aids, .wallHalfThicknessMm = halfThicknessMm};
	}

	// Angle steps and length rounding only, so a case's point comes from the ray and the rounding.
	const DrawingAids kAngleAndRounding{.angleSteps = true, .roundLengths = true};

} // namespace

// A rotated room beside a foundation whose wall offers a common length (4.451 m) a little longer
// than the room's short inset edge (4.3967 m between inset corners). Along that edge, wherever the
// pointer sits near the far corner, the wall's end never rests nearer the adjoining edge than flush,
// and the last wall of the room then closes it.
TEST(SnapEngine, WallEndNearAFoundationCornerLandsFlushSoTheRoomCloses) {
	constexpr std::int64_t kHalfThicknessMm = 100;
	// Nearer an edge than flush by more than this is short of it; quantizing a point moves it under a millimetre.
	constexpr double	   kFlushToleranceMeters = 0.001;
	snap_test::SnapWorld   built;
	const FoundationId	   host = built.addFoundation({{-38.221, -18.561}, {-35.921, -22.545}, {-30.508, -19.420}, {-32.808, -15.436}});
	built.addFoundation({{-21.342, -22.545}, {-21.342, -27.145}, {-18.242, -27.145}, {-12.542, -22.545}, {-16.122, -18.109}});
	built.addWall(
		{snap_test::millimeters(-18.278, -27.043),
		 snap_test::millimeters(-12.685, -22.53),
		 snap_test::millimeters(-16.136, -18.254),
		 snap_test::millimeters(-21.24, -22.592),
		 snap_test::millimeters(-21.24, -27.043),
		 snap_test::millimeters(-18.278, -27.043)}
	);
	const geometry::Ring&	ring = built.world.get(host)->ringMillimeters;
	const Vec2				firstCorner = insetCornerAt(ring, -35.921, -22.545, kHalfThicknessMm);
	const Vec2				farCorner = insetCornerAt(ring, -32.808, -15.436, kHalfThicknessMm);
	const Vec2				lastCorner = insetCornerAt(ring, -38.221, -18.561, kHalfThicknessMm);
	const std::vector<Vec2> chain{firstCorner, insetCornerAt(ring, -30.508, -19.420, kHalfThicknessMm)};
	const SnapInput			everyAid = wallAids(snap_test::everyAidOn(), kHalfThicknessMm);
	const double			flushInset = snap_guides::flushInsetMeters(kHalfThicknessMm);

	for (const float pixelsPerMeter : {24.0F, 40.0F, 160.0F}) {
		const SnappingConfig snapping = assets::snappingAtScale(defaults(), pixelsPerMeter);
		const snap_test::WorldSnaps engine(snapping, built.world, snap_test::landingFrame());
		int					 shortOfFlush = 0;
		for (int column = -30; column <= 30; ++column) {
			for (int row = -30; row <= 30; ++row) {
				const Vec2		 cursor{farCorner.x + 0.02F * static_cast<float>(column), farCorner.y + 0.02F * static_cast<float>(row)};
				const SnapResult result = engine.snapWall(chain, cursor, everyAid);
				if (built.world.foundationAt(construction::test::drawing::at(geometry::quantize(result.point))) != host) {
					continue;
				}
				for (std::size_t edge = 0; edge < ring.size(); ++edge) {
					const double nearest =
						geometry::distanceToSegment(geometry::quantize(result.point), ring[edge], ring[(edge + 1) % ring.size()]) / 1000.0;
					if (nearest >= flushInset - kFlushToleranceMeters) {
						continue;
					}
					if (shortOfFlush == 0) {
						ADD_FAILURE() << "at " << pixelsPerMeter << " px/m the pointer at (" << cursor.x << ", " << cursor.y
									  << ") lands at (" << result.point.x << ", " << result.point.y << "), " << nearest << " m from edge "
									  << edge;
					}
					++shortOfFlush;
				}
			}
		}
		EXPECT_EQ(shortOfFlush, 0) << pixelsPerMeter << " px/m";
	}

	// Inside the room, past the corner catch and the edge catch: the chain's guide along the edge
	// would catch the neighbour's 4.451 m, 5 cm past the inset corner. At the default view's
	// 24 px/m, as scenario 20 draws it.
	const SnappingConfig snapping = assets::snappingAtScale(defaults(), 24.0F);
	const snap_test::WorldSnaps engine(snapping, built.world, snap_test::landingFrame());
	const SnapResult	 end = engine.snapWall(chain, {-33.085F, -16.175F}, everyAid);
	EXPECT_LT(dist(end.point, farCorner), 0.001F);
	EXPECT_NEAR(dist(chain[1], end.point), 4.3967F, 0.0005F);
	EXPECT_EQ(end.lengthSnap, LengthSnapKind::None);

	// The two chains as drawn, then the last wall from the second chain's end to the first's.
	const std::uint64_t firstChain = built.world.version();
	ASSERT_TRUE(
		built.world.commitSegment(construction::test::drawing::landingFrame(), geometry::quantize(chain[0]), geometry::quantize(chain[1]), "Wood", "Standard", host, firstChain).ok()
	);
	ASSERT_TRUE(
		built.world.commitSegment(construction::test::drawing::landingFrame(), geometry::quantize(chain[1]), geometry::quantize(end.point), "Wood", "Standard", host, firstChain).ok()
	);
	ASSERT_TRUE(
		built.world
			.commitSegment(construction::test::drawing::landingFrame(), geometry::quantize(firstCorner), geometry::quantize(lastCorner), "Wood", "Standard", host, built.world.version())
			.ok()
	);
	const SnapResult closing = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
								   .snapWall({lastCorner}, {farCorner.x - 0.1F, farCorner.y}, everyAid);
	EXPECT_EQ(closing.kind, SnapKind::WallEndpoint);
	const assets::ConstraintConfig constraints;
	const ConstructionValidator	   validator(constraints, built.world, construction::test::drawing::landingFrame());
	EXPECT_TRUE(validator.validateWallPoint(snap_test::stored(std::vector<Vec2>{lastCorner}), snap_test::stored(closing.point), presetOfHalfThickness(kHalfThicknessMm), host).ok());
}

// Where a point lands in an edge's band, it goes to the inset line: 2 mm short of flush, 0.2 m from
// an edge (past flush, yet where its end overlaps a wall flush along that edge), at a 30 degree corner
// under a heavy wall from both sides of the inset line and from edge hits, and beside an L's reflex
// corner. Just past the band, a point stays.
TEST(SnapEngine, WallEndInAnEdgeBandGoesToTheInsetLine) {
	const SnappingConfig snapping = assets::snappingAtScale(defaults(), 160.0F);

	{
		constexpr std::int64_t		   kHalfThicknessMm = 100;
		snap_test::SnapWorld		   built;
		const FoundationId			   host = built.addFoundation({{0.0, 0.0}, {4.602, 0.0}, {4.602, 3.0}, {0.0, 3.0}});
		const auto&					   ring = built.world.get(host)->ringMillimeters;
		const Vec2					   start = insetCornerAt(ring, 0.0, 0.0, kHalfThicknessMm);
		const Vec2					   corner = insetCornerAt(ring, 4.602, 0.0, kHalfThicknessMm);
		const snap_test::WorldSnaps	   engine(snapping, built.world, snap_test::landingFrame());
		const SnapInput				   aids = wallAids(kAngleAndRounding, kHalfThicknessMm);
		const assets::ConstraintConfig constraints;
		const ConstructionValidator	   validator(constraints, built.world, construction::test::drawing::landingFrame());

		// 4.4 m from (0.102, 0.102) ends 0.100 m from the right edge, where flush is 0.102.
		const SnapResult shortOfFlush = engine.snapWall({start}, {4.49F, 0.15F}, aids);
		EXPECT_LT(dist(shortOfFlush.point, corner), 0.0005F) << shortOfFlush.point.x << ", " << shortOfFlush.point.y;

		// 4.3 m ends 0.200 m from it: the end clears the edge, but a wall flush along it, 0.002 to 0.202 m
		// off, would overlap it.
		const SnapResult pastFlush = engine.snapWall({start}, {4.40F, 0.15F}, aids);
		EXPECT_LT(dist(pastFlush.point, corner), 0.0005F) << pastFlush.point.x << ", " << pastFlush.point.y;
		EXPECT_EQ(pastFlush.lengthSnap, LengthSnapKind::None);

		// 4.2 m ends 0.300 m from it, clear of that wall: it stays.
		const SnapResult clear = engine.snapWall({start}, {4.30F, 0.15F}, aids);
		EXPECT_NEAR(clear.point.x, 4.302F, 0.0005F);
		EXPECT_EQ(clear.lengthSnap, LengthSnapKind::Rounded);

		// The wall to the inset corner, then the wall flush along the right edge meets it.
		const std::uint64_t version = built.world.version();
		ASSERT_TRUE(built.world.commitSegment(construction::test::drawing::landingFrame(), geometry::quantize(start), geometry::quantize(pastFlush.point), "Wood", "Standard", host, version).ok());
		const Vec2 farCorner = insetCornerAt(ring, 4.602, 3.0, kHalfThicknessMm);
		EXPECT_TRUE(validator.validateWallPoint(snap_test::stored(std::vector<Vec2>{farCorner}), snap_test::stored(corner), presetOfHalfThickness(kHalfThicknessMm), host).ok());
	}
	{
		// The 30 degree corner at (6, 0): its inset corner is 0.567 m in along the bottom edge.
		constexpr std::int64_t kHeavyHalfThicknessMm = 150;
		snap_test::SnapWorld   built;
		const FoundationId	   host = built.addFoundation({{0.0, 0.0}, {6.0, 0.0}, {0.0, 3.464}});
		const auto&			   ring = built.world.get(host)->ringMillimeters;
		const Vec2			   start = insetCornerAt(ring, 0.0, 0.0, kHeavyHalfThicknessMm);
		const Vec2			   corner = insetCornerAt(ring, 6.0, 0.0, kHeavyHalfThicknessMm);
		const snap_test::WorldSnaps	   engine(snapping, built.world, snap_test::landingFrame());
		const assets::ConstraintConfig constraints;
		const ConstructionValidator	   validator(constraints, built.world, construction::test::drawing::landingFrame());
		const SnapInput				   aids = wallAids(kAngleAndRounding, kHeavyHalfThicknessMm);

		// A rounded 5.3 m lands 0.010 m short of the hypotenuse's inset line.
		const SnapResult rounded = engine.snapWall({start}, {5.5F, start.y}, aids);
		EXPECT_LT(dist(rounded.point, corner), 0.0005F) << rounded.point.x << ", " << rounded.point.y;
		EXPECT_TRUE(validator.validateWallPoint(snap_test::stored(std::vector<Vec2>{start}), snap_test::stored(rounded.point), presetOfHalfThickness(kHeavyHalfThicknessMm), host).ok());

		// A rounded 4.8 m lands 0.392 m from the hypotenuse; coming in at 30 degrees, the end face's near
		// corner is 0.262 m from it, inside a flush wall's 0.302. It slides out 0.481 m.
		const SnapResult outward = engine.snapWall({start}, {5.0F, start.y}, aids);
		EXPECT_LT(dist(outward.point, corner), 0.0005F) << outward.point.x << ", " << outward.point.y;

		// An edge hit at (5.8, 0) moves in to (5.8, 0.152), 32 mm past the hypotenuse, and slides 0.367 m back.
		const SnapResult edgeHit = engine.snapWall({start}, {5.8F, 0.0F}, aids);
		EXPECT_EQ(edgeHit.kind, SnapKind::Edge);
		EXPECT_LT(dist(edgeHit.point, corner), 0.0005F) << edgeHit.point.x << ", " << edgeHit.point.y;
		EXPECT_EQ(edgeHit.guideCount, 0U);
		EXPECT_FALSE(edgeHit.footPoint.has_value());

		// With the corner catch out of the way, an edge hit 1 cm short of the corner slides 0.557 m, near
		// the 0.567 m reach a 30 degree corner sets.
		SnappingConfig edgeOnly = snapping;
		edgeOnly.vertexSnapRadiusMeters = 0.001F;
		const SnapResult nearReach =
			snap_test::WorldSnaps(edgeOnly, built.world, snap_test::landingFrame()).snapWall({start}, {5.99F, 0.0F}, aids);
		EXPECT_EQ(nearReach.kind, SnapKind::Edge);
		EXPECT_LT(dist(nearReach.point, corner), 0.0005F) << nearReach.point.x << ", " << nearReach.point.y;
	}
	{
		// An L: from inside the bottom edge's band up its right arm beside the reflex corner (3, 3), a
		// rounded 2.9 m ends 0.05 m from the inside edge and goes to that edge's inset line, clear of the
		// reflex corner.
		constexpr std::int64_t kHalfThicknessMm = 100;
		snap_test::SnapWorld   built;
		built.addFoundation({{0.0, 0.0}, {6.0, 0.0}, {6.0, 3.0}, {3.0, 3.0}, {3.0, 6.0}, {0.0, 6.0}});
		const SnapResult result = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
									  .snapWall({{3.1F, 0.05F}}, {3.1F, 2.92F}, wallAids(kAngleAndRounding, kHalfThicknessMm));
		EXPECT_NEAR(result.point.x, 3.1F, 0.0005F);
		EXPECT_NEAR(result.point.y, 2.898F, 0.0005F);
	}
}

// A guide crossing in an edge's band whose first line can't take it out, and an end in the bands of
// two edges that no line clears.
TEST(SnapEngine, WallEndInTwoBandsTakesTheOtherLineOrTheInsetCorner) {
	constexpr std::int64_t		   kHalfThicknessMm = 100;
	const assets::ConstraintConfig constraints;
	const assets::ThicknessPreset  standard = presetOfHalfThickness(kHalfThicknessMm);

	{
		// A host at 30 degrees beside a neighbour at 28.7: 1.3 degrees apart, both directions stay guides.
		// From the host's corner (0, 0) toward its corner up the left edge, the pointer just inside it
		// takes the crossing of the neighbour's 118.7 degree line through the start and a line through the
		// corner, 2 cm past the top edge. Back along the first line is 4 m; the second line takes it.
		snap_test::SnapWorld built;
		const FoundationId	 host = built.addFoundation(snap_test::rectangle(0.0, 0.0, 30.0, 4.0, 3.0));
		built.addFoundation(snap_test::rectangle(-0.875, -5.521, 28.7, 4.0, 2.0));
		const auto&		 ring = built.world.get(host)->ringMillimeters;
		const Vec2		 start = geometry::dequantize(outerFaceFlushCorner(ring, 0, kHalfThicknessMm));
		const Vec2		 target = geometry::dequantize(outerFaceFlushCorner(ring, 3, kHalfThicknessMm));
		const SnappingConfig snapping = assets::snappingAtScale(defaults(), 160.0F);
		const snap_test::WorldSnaps engine(snapping, built.world, snap_test::landingFrame());
		const ConstructionValidator validator(constraints, built.world, construction::test::drawing::landingFrame());
		int							crossings = 0;
		for (int column = -15; column <= 15; ++column) {
			for (int row = -15; row <= 15; ++row) {
				const Vec2 pointer{target.x + 0.01F * static_cast<float>(column), target.y + 0.01F * static_cast<float>(row)};
				if (built.world.foundationAt(construction::test::drawing::at(geometry::quantize(pointer))) != host) {
					continue;
				}
				const SnapResult result = engine.snapWall({start}, pointer, wallAids(snap_test::everyAidOn(), kHalfThicknessMm));
				if (result.kind == SnapKind::GuideLine && result.guideCount == 1 && result.guides[0].source == GuideSource::NearbyStructure) {
					++crossings;
				}
				EXPECT_TRUE(validator.validateWallPoint(snap_test::stored(std::vector<Vec2>{start}), snap_test::stored(result.point), standard, host).ok())
					<< "pointer (" << pointer.x << ", " << pointer.y << ") lands at (" << result.point.x << ", " << result.point.y << ")";
			}
		}
		EXPECT_GT(crossings, 0);
	}
	{
		// A square: a rounded 3 m on a raw line coming in 5.7 degrees off the bottom edge ends 4 mm and 8 mm
		// past flush of both edges at the corner (4, 0). Onto the bottom's inset line along that line is 4 cm
		// on, into the right edge's band, and back onto its inset line is the bottom's band again; the
		// inset corner is 9 mm away.
		snap_test::SnapWorld built;
		const FoundationId	 host = built.addFoundation({{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0}, {0.0, 4.0}});
		const Vec2			 corner = insetCornerAt(built.world.get(host)->ringMillimeters, 4.0, 0.0, kHalfThicknessMm);
		const Vec2			 end{corner.x - 0.008F, corner.y + 0.004F};
		const float			 slope = std::atan(0.1F);
		const Vec2			 inward{std::cos(slope), -std::sin(slope)};
		const Vec2			 previous{end.x - inward.x * 3.0F, end.y - inward.y * 3.0F};
		const Vec2			 pointer{end.x + inward.x * 0.004F, end.y + inward.y * 0.004F};
		const SnappingConfig snapping = assets::snappingAtScale(defaults(), 160.0F);
		const SnapResult	 result = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
									  .snapWall({previous}, pointer, wallAids(DrawingAids{.roundLengths = true}, kHalfThicknessMm));
		EXPECT_EQ(result.kind, SnapKind::Vertex);
		EXPECT_LT(dist(result.point, corner), 0.0005F) << result.point.x << ", " << result.point.y;
		EXPECT_EQ(result.lengthSnap, LengthSnapKind::None);
		EXPECT_EQ(result.guideCount, 0U);
	}
}

// Where no move along the helper's line out of the band fits, the end still goes straight onto the inset line,
// since a wall there may not hang over the edge: an end the slide would take nearer the previous point than the
// shortest segment, one it would carry past the reach, one on a line drifting off a near-axis edge, and one on a
// line that runs along an edge inside its band.
TEST(SnapEngine, WallEndNoBandMoveFitsStillGoesOntoTheInsetLine) {
	constexpr std::int64_t		   kHalfThicknessMm = 100;
	const SnappingConfig		   snapping = assets::snappingAtScale(defaults(), 160.0F);
	const DrawingAids			   roundingOnly{.roundLengths = true};
	const assets::ConstraintConfig constraints;
	const assets::ThicknessPreset  standard = presetOfHalfThickness(kHalfThicknessMm);

	{
		// 0.59 m from the bottom edge, square at it: the angle step's end 0.09 m from the edge goes to 0.102 m,
		// 0.488 m from the start, and the wall is refused as under the 0.5 m shortest segment.
		snap_test::SnapWorld built;
		const FoundationId	 host = built.addFoundation({{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0}, {0.0, 4.0}});
		const Vec2			 start{2.0F, 0.59F};
		const SnapResult	 result = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
									  .snapWall({start}, {2.0F, 0.09F}, wallAids(DrawingAids{.angleSteps = true}, kHalfThicknessMm));
		EXPECT_EQ(result.kind, SnapKind::Edge);
		EXPECT_NEAR(result.point.y, 0.102F, 0.0005F);
		EXPECT_EQ(
			ConstructionValidator(constraints, built.world, construction::test::drawing::landingFrame()).validateWallPoint(snap_test::stored(std::vector<Vec2>{start}), snap_test::stored(result.point), standard, host).code,
			ValidationCode::SegmentTooShort
		);
	}
	{
		// A raw line 2 degrees off the bottom edge, a rounded 5 m out 0.080 m from it: back to the inset line along
		// it is 0.63 m, past the 0.38 m reach, so the end goes 22 mm straight up onto the line and is no longer a
		// rounded length.
		snap_test::SnapWorld built;
		const FoundationId	 host = built.addFoundation({{0.0, 0.0}, {8.0, 0.0}, {8.0, 4.0}, {0.0, 4.0}});
		const double		 angle = 2.0 * snap_test::kRadiansPerDegree;
		const Vec2			 start{0.5F, static_cast<float>(0.08 + 5.0 * std::sin(angle))};
		const Vec2			 pointer{static_cast<float>(0.5 + 5.0 * std::cos(angle)), 0.08F};
		const SnapResult	 result = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
									  .snapWall({start}, pointer, wallAids(roundingOnly, kHalfThicknessMm));
		EXPECT_EQ(result.kind, SnapKind::Edge);
		EXPECT_EQ(result.lengthSnap, LengthSnapKind::None);
		EXPECT_LT(dist(result.point, {pointer.x, 0.102F}), 0.001F);
		EXPECT_TRUE(ConstructionValidator(constraints, built.world, construction::test::drawing::landingFrame()).validateWallPoint(snap_test::stored(std::vector<Vec2>{start}), snap_test::stored(result.point), standard, host).ok());
	}
	{
		// A foundation 0.8 degrees off the axes: the 0 degree angle step from its inset corner is off the edge there, so
		// the wall runs flush along it.
		snap_test::SnapWorld built;
		const FoundationId	 host = built.addFoundation(snap_test::rectangle(0.0, 0.0, 0.8, 6.0, 4.0));
		const Vec2			 start = geometry::dequantize(outerFaceFlushCorner(built.world.get(host)->ringMillimeters, 0, kHalfThicknessMm));
		const Vec2			 pointer{start.x + 3.0F, start.y + 0.15F};
		const SnapResult	 result = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
									  .snapWall({start}, pointer, wallAids(DrawingAids{.angleSteps = true}, kHalfThicknessMm));
		EXPECT_EQ(result.kind, SnapKind::Angle);
		EXPECT_LT(snap_test::distanceFromLine(start, 0.8, result.point), 0.001);
		EXPECT_GT(result.point.x, start.x + 2.9F);
		EXPECT_TRUE(ConstructionValidator(constraints, built.world, construction::test::drawing::landingFrame()).validateWallPoint(snap_test::stored(std::vector<Vec2>{start}), snap_test::stored(result.point), standard, host).ok());
	}
	{
		// A raw line along the bottom edge 0.08 m from it, past its edge catch: the end goes onto the inset line,
		// and the validator still refuses the wall, its start hanging over the edge.
		snap_test::SnapWorld built;
		const FoundationId	 host = built.addFoundation({{0.0, 0.0}, {8.0, 0.0}, {8.0, 4.0}, {0.0, 4.0}});
		const SnapResult	 result = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
									  .snapWall({{1.0F, 0.08F}}, {4.0F, 0.08F}, wallAids(roundingOnly, kHalfThicknessMm));
		EXPECT_NEAR(result.point.x, 4.0F, 0.0005F);
		EXPECT_NEAR(result.point.y, 0.102F, 0.0005F);
		EXPECT_EQ(
			ConstructionValidator(constraints, built.world, construction::test::drawing::landingFrame()).validateWallPoint(snap_test::stored({{1.0F, 0.08F}}), snap_test::stored(result.point), standard, host).code,
			ValidationCode::NotContainedInHostFoundation
		);
	}
}

// With the helpers off and the catches out of the way, a wall end on the foundation outside its inset ring goes
// straight onto it: onto the inset line beside an edge, onto the inset corner outside both lines at a corner.
// Inside the ring, or off the foundation, it stays.
TEST(SnapEngine, WallEndOutsideTheInsetRingGoesOntoIt) {
	constexpr std::int64_t kHalfThicknessMm = 100;
	snap_test::SnapWorld   built;
	const FoundationId	   host = built.addFoundation({{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0}, {0.0, 4.0}});
	SnappingConfig		   snapping = assets::snappingAtScale(defaults(), 160.0F);
	snapping.vertexSnapRadiusMeters = 0.001F;
	snapping.edgeSnapRadiusMeters = 0.001F;
	const snap_test::WorldSnaps engine(snapping, built.world, snap_test::landingFrame());
	const SnapInput	 helpersOff = wallAids(DrawingAids{}, kHalfThicknessMm);
	const Vec2		 corner = insetCornerAt(built.world.get(host)->ringMillimeters, 4.0, 0.0, kHalfThicknessMm);

	const SnapResult atCorner = engine.snapWall({}, {3.95F, 0.05F}, helpersOff);
	EXPECT_EQ(atCorner.kind, SnapKind::Vertex);
	EXPECT_EQ(geometry::quantize(atCorner.point), geometry::quantize(corner));
	ASSERT_TRUE(atCorner.rawCorner.has_value());
	EXPECT_EQ(geometry::quantize(*atCorner.rawCorner), geometry::quantize(Vec2{4.0F, 0.0F}));

	const SnapResult besideEdge = engine.snapWall({}, {2.0F, 0.05F}, helpersOff);
	EXPECT_EQ(besideEdge.kind, SnapKind::Edge);
	EXPECT_EQ(geometry::quantize(besideEdge.point), geometry::quantize(Vec2{2.0F, 0.102F}));

	const SnapResult inside = engine.snapWall({}, {2.0F, 0.11F}, helpersOff);
	EXPECT_EQ(inside.kind, SnapKind::None);
	EXPECT_EQ(geometry::quantize(inside.point), geometry::quantize(Vec2{2.0F, 0.11F}));

	const SnapResult offTheFoundation = engine.snapWall({}, {2.0F, -0.03F}, helpersOff);
	EXPECT_EQ(offTheFoundation.kind, SnapKind::None);
	EXPECT_EQ(geometry::quantize(offTheFoundation.point), geometry::quantize(Vec2{2.0F, -0.03F}));

	// The tip of a 30 degree corner: its inset corner is 0.381 m in along the bottom edge. Just outside both lines
	// near it, the end goes onto it; deep in the tip, farther than the flush inset from the inset ring, it stays.
	snap_test::SnapWorld triangle;
	const FoundationId	 sharp = triangle.addFoundation({{0.0, 0.0}, {6.0, 0.0}, {0.0, 3.464}});
	const snap_test::WorldSnaps sharpEngine(snapping, triangle.world, snap_test::landingFrame());
	const Vec2			 tipCorner = insetCornerAt(triangle.world.get(sharp)->ringMillimeters, 6.0, 0.0, kHalfThicknessMm);
	const SnapResult	 nearTheCorner = sharpEngine.snapWall({}, {tipCorner.x + 0.03F, tipCorner.y - 0.02F}, helpersOff);
	EXPECT_EQ(nearTheCorner.kind, SnapKind::Vertex);
	EXPECT_EQ(geometry::quantize(nearTheCorner.point), geometry::quantize(tipCorner));
	const SnapResult inTheTip = sharpEngine.snapWall({}, {5.9F, 0.02F}, helpersOff);
	EXPECT_EQ(inTheTip.kind, SnapKind::None);
	EXPECT_EQ(geometry::quantize(inTheTip.point), geometry::quantize(Vec2{5.9F, 0.02F}));
}

namespace {

	// A foundation outline given in metres, turned `degrees` about the origin and moved to (x, y).
	geometry::Ring placedRing(std::initializer_list<std::pair<double, double>> corners, double degrees, double x, double y) {
		const double   radians = degrees * snap_test::kRadiansPerDegree;
		geometry::Ring ring;
		for (const auto& [cornerX, cornerY] : corners) {
			ring.push_back(
				snap_test::millimeters(
					x + cornerX * std::cos(radians) - cornerY * std::sin(radians),
					y + cornerX * std::sin(radians) + cornerY * std::cos(radians)
				)
			);
		}
		return ring;
	}

	geometry::Ring insetRingOf(const geometry::Ring& ring, std::int64_t halfThicknessMm) {
		geometry::Ring inset;
		for (std::size_t vertex = 0; vertex < ring.size(); ++vertex) {
			inset.push_back(outerFaceFlushCorner(ring, vertex, halfThicknessMm));
		}
		return inset;
	}

	// How far outside `insetRing` the millimetre point is, zero inside or on it.
	double outsideTheInsetRing(const geometry::Ring& insetRing, geometry::Vec2i64 point) {
		if (geometry::pointInPolygon(point, insetRing) != geometry::PointInPolygon::Outside) {
			return 0.0;
		}
		double nearest = std::numeric_limits<double>::max();
		for (std::size_t vertex = 0; vertex < insetRing.size(); ++vertex) {
			const geometry::Vec2i64 start = insetRing[vertex];
			const geometry::Vec2i64 run = insetRing[(vertex + 1) % insetRing.size()] - start;
			const double			runX = static_cast<double>(run.x);
			const double			runY = static_cast<double>(run.y);
			const double			offsetX = static_cast<double>(point.x - start.x);
			const double			offsetY = static_cast<double>(point.y - start.y);
			const double along = std::clamp((offsetX * runX + offsetY * runY) / std::max(runX * runX + runY * runY, 1.0), 0.0, 1.0);
			nearest = std::min(nearest, std::hypot(offsetX - runX * along, offsetY - runY * along));
		}
		return nearest / static_cast<double>(geometry::kMillimetersPerMeter);
	}

	// The same sequence of fractions in [0, 1) on every platform, where the standard distributions differ.
	class FixedFractions {
	  public:
		explicit FixedFractions(std::uint64_t seed)
			: state(seed) {}
		double next() {
			state = state * 6364136223846793005ULL + 1442695040888963407ULL;
			return static_cast<double>(state >> 11U) * 0x1.0p-53;
		}

	  private:
		std::uint64_t state;
	};

	bool isInnerCorner(const geometry::Ring& ring, std::size_t vertex) {
		const geometry::Vec2i64 back = ring[vertex] - ring[(vertex + ring.size() - 1) % ring.size()];
		const geometry::Vec2i64 ahead = ring[(vertex + 1) % ring.size()] - ring[vertex];
		return static_cast<double>(back.x) * static_cast<double>(ahead.y) - static_cast<double>(back.y) * static_cast<double>(ahead.x) <
			   0.0;
	}

	// A U turned 28.7 degrees: two inner corners facing each other across its slot.
	geometry::Ring turnedU() {
		return placedRing(
			{{0.0, 0.0}, {5.0, 0.0}, {5.0, 5.0}, {3.5, 5.0}, {3.5, 1.5}, {1.5, 1.5}, {1.5, 5.0}, {0.0, 5.0}}, 28.7, 40.0, -25.0
		);
	}

	// A rectangle turned 61 degrees with a corner cut deep into it, its inner corner far sharper than a right angle,
	// where the rhombus behind it reaches farthest.
	geometry::Ring deepCut() {
		return placedRing({{0.0, 0.0}, {9.0, 0.0}, {9.0, 6.0}, {4.6, 1.3}, {3.6, 6.0}, {0.0, 6.0}}, 61.0, -30.0, 55.0);
	}

	// A T 180 m from the origin, turned off the axes, where a click near an inset corner both moves onto the ring and
	// settles onto that corner, and the arriving wall passes an inner corner with a millimetre to spare.
	geometry::Ring farOffT() {
		return placedRing(
			{{-159.925, -87.8},
			 {-155.334, -82.516},
			 {-156.843, -81.205},
			 {-158.483, -83.092},
			 {-161.502, -80.468},
			 {-162.814, -81.978},
			 {-159.795, -84.601},
			 {-161.434, -86.489}},
			0.0,
			0.0,
			0.0
		);
	}

	std::vector<std::size_t> innerCornersOf(const geometry::Ring& ring) {
		std::vector<std::size_t> corners;
		for (std::size_t vertex = 0; vertex < ring.size(); ++vertex) {
			if (isInnerCorner(ring, vertex)) {
				corners.push_back(vertex);
			}
		}
		return corners;
	}

	// The wall catches made too small to take a click, so the pointer reaches the inset ring move.
	SnappingConfig catchesOutOfTheWay() {
		SnappingConfig snapping = assets::snappingAtScale(defaults(), 160.0F);
		snapping.vertexSnapRadiusMeters = 0.001F;
		snapping.edgeSnapRadiusMeters = 0.001F;
		return snapping;
	}

	// Light, Standard, and Heavy walls.
	constexpr std::int64_t kSweptHalfThicknessesMm[] = {75, 100, 150};

	// Runs `visit(ring, engine, halfThicknessMm, insetRing)` for each concave foundation alone in a world, at each
	// swept thickness, with the catches out of the way.
	template <typename Visit>
	void forEachConcaveFoundation(Visit visit) {
		const SnappingConfig snapping = catchesOutOfTheWay();
		for (const geometry::Ring& ring : {turnedU(), deepCut(), farOffT()}) {
			snap_test::SnapWorld built;
			built.addFoundation(ring);
			const snap_test::WorldSnaps engine(snapping, built.world, snap_test::landingFrame());
			for (const std::int64_t halfThicknessMm : kSweptHalfThicknessesMm) {
				visit(ring, engine, halfThicknessMm, insetRingOf(ring, halfThicknessMm));
			}
		}
	}

	// How far a band move may take a point, as the engine works it out from the default constraints: the flush inset
	// over tan(a / 2) at the sharpest corner or junction a.
	double bandMoveReach(std::int64_t halfThicknessMm) {
		const assets::ConstraintConfig constraints;
		const double				   sharpest = std::min(constraints.minCornerAngleDegrees, constraints.minWallJunctionAngleDegrees);
		return snap_guides::flushInsetMeters(halfThicknessMm) / std::tan(sharpest * 0.5 * snap_test::kRadiansPerDegree);
	}

} // namespace

// Straight onto the inset ring would swing the wall arriving at the end over an L's inner corner (3, 3): from (2.6, 5.2)
// the wall to (3.3, 0.05) fits, and to (3.3, 0.102) it would cross the notch. The end goes back along the wall's own
// line onto the bottom inset line instead, 5.2 cm short of the pointer. Over the whole L, no wall that fits as drawn is
// made not to fit.
TEST(SnapEngine, TheMoveOntoTheInsetRingNeverUnfitsAWallPastAnLsInnerCorner) {
	constexpr std::int64_t		   kHalfThicknessMm = 100;
	snap_test::SnapWorld		   built;
	const FoundationId			   host = built.addFoundation({{0.0, 0.0}, {6.0, 0.0}, {6.0, 3.0}, {3.0, 3.0}, {3.0, 6.0}, {0.0, 6.0}});
	const geometry::Ring&		   ring = built.world.get(host)->ringMillimeters;
	const SnappingConfig		   snapping = catchesOutOfTheWay();
	const snap_test::WorldSnaps	   engine(snapping, built.world, snap_test::landingFrame());
	const SnapInput				   helpersOff = wallAids(DrawingAids{}, kHalfThicknessMm);
	const assets::ConstraintConfig constraints;
	const ConstructionValidator	   validator(constraints, built.world, construction::test::drawing::landingFrame());

	const Vec2		 previous{2.6F, 5.2F};
	const Vec2		 pointer{3.3F, 0.05F};
	const SnapResult result = engine.snapWall({previous}, pointer, helpersOff);
	EXPECT_TRUE(validator.validateWallPoint(snap_test::stored(std::vector<Vec2>{previous}), snap_test::stored(result.point), presetOfHalfThickness(kHalfThicknessMm), host).ok())
		<< result.point.x << ", " << result.point.y;
	EXPECT_NEAR(result.point.y, 0.102F, 0.0005F);
	EXPECT_LT(dist(result.point, pointer), 0.053F) << "5.2 cm back along its line";
	const float across =
		(result.point.x - previous.x) * (pointer.y - previous.y) - (result.point.y - previous.y) * (pointer.x - previous.x);
	EXPECT_LT(std::abs(across) / dist(previous, pointer), 0.001F) << "on the line the wall was drawn along";

	int moved = 0;
	int unfitted = 0;
	for (int previousRow = 1; previousRow < 20; ++previousRow) {
		for (int previousColumn = 1; previousColumn < 20; ++previousColumn) {
			const Vec2				start{0.3F * static_cast<float>(previousColumn), 0.3F * static_cast<float>(previousRow)};
			const geometry::Vec2i64 startMm = geometry::quantize(start);
			if (geometry::pointInPolygon(startMm, ring) != geometry::PointInPolygon::Inside ||
				!bandContainedInRing(startMm, startMm + geometry::Vec2i64{1, 0}, 200, ring)) {
				continue;
			}
			for (std::size_t edge = 0; edge < ring.size(); ++edge) {
				const Vec2	edgeStart = geometry::dequantize(ring[edge]);
				const Vec2	edgeEnd = geometry::dequantize(ring[(edge + 1) % ring.size()]);
				const Vec2	run{edgeEnd.x - edgeStart.x, edgeEnd.y - edgeStart.y};
				const float length = std::sqrt(run.x * run.x + run.y * run.y);
				const Vec2	inward{-run.y / length, run.x / length};
				for (float along = 0.075F; along < length; along += 0.15F) {
					for (const float offset : {0.03F, 0.07F}) {
						const Vec2 click{
							edgeStart.x + run.x / length * along + inward.x * offset,
							edgeStart.y + run.y / length * along + inward.y * offset
						};
						if (!bandContainedInRing(startMm, geometry::quantize(click), kHalfThicknessMm, ring)) {
							continue;
						}
						const SnapResult landed = engine.snapWall({start}, click, helpersOff);
						if (geometry::quantize(landed.point) != geometry::quantize(click)) {
							++moved;
						}
						if (!bandContainedInRing(startMm, geometry::quantize(landed.point), kHalfThicknessMm, ring)) {
							if (unfitted == 0) {
								ADD_FAILURE() << "from (" << start.x << ", " << start.y << ") the click (" << click.x << ", " << click.y
											  << ") fits and lands at (" << landed.point.x << ", " << landed.point.y << "), which doesn't";
							}
							++unfitted;
						}
					}
				}
			}
		}
	}
	EXPECT_GT(moved, 0);
	EXPECT_EQ(unfitted, 0);
}

// Clicks in an edge's strip on lines that pass an inner corner just over the wall's half thickness from it, a third of
// them within a few millimetres of an inset corner and passing within 2 mm over, where a settle onto that corner moves
// the end by a millimetre toward the inner corner. Over three concave foundations at three thicknesses, no wall that
// fits as drawn is made not to fit, by the move or the settle after it, no end moves farther than a band move reaches,
// and none leaves the strip.
TEST(SnapEngine, AWallGrazingAnInnerCornerStillFitsAndMovesNoFartherThanABandMoveReaches) {
	constexpr std::uint64_t kSeed = 5;
	constexpr int			kTriesPerFoundation = 30000;
	constexpr int			kNearCornerEvery = 3;
	constexpr double		kNearCornerSpreadMeters = 0.006;
	constexpr double		kPastTheStripMeters = 0.003;
	constexpr double		kNearCornerPassMarginMm = 2.0;
	constexpr double		kPassMarginMm = 12.0;
	// The reach's own millimetre and the rounding of the click and of the end.
	constexpr double kReachRoundingMeters = 0.003;
	int				 moved = 0;
	int				 unfitted = 0;
	int				 tooFar = 0;
	int				 outOfTheStrip = 0;
	FixedFractions	 fractions(kSeed);
	forEachConcaveFoundation(
		[&](const geometry::Ring& ring, const snap_test::WorldSnaps& engine, std::int64_t halfThicknessMm, const geometry::Ring& inset) {
			const std::vector<std::size_t> innerCorners = innerCornersOf(ring);
			ASSERT_FALSE(innerCorners.empty());
			const double	flushInset = snap_guides::flushInsetMeters(halfThicknessMm);
			const double	reach = bandMoveReach(halfThicknessMm);
			const SnapInput aids = wallAids(DrawingAids{}, halfThicknessMm);
			for (int attempt = 0; attempt < kTriesPerFoundation; ++attempt) {
				const bool		  nearCorner = attempt % kNearCornerEvery == 0;
				const std::size_t edge = static_cast<std::size_t>(fractions.next() * static_cast<double>(ring.size()));
				const Vec2		  edgeStart = geometry::dequantize(ring[edge]);
				const Vec2		  edgeEnd = geometry::dequantize(ring[(edge + 1) % ring.size()]);
				const double	  runX = edgeEnd.x - edgeStart.x;
				const double	  runY = edgeEnd.y - edgeStart.y;
				const double	  length = std::hypot(runX, runY);
				double			  along = -0.05 + fractions.next() * 1.1;
				const double	  offset = fractions.next() * (flushInset + kPastTheStripMeters);
				if (nearCorner) {
					const Vec2 corner = geometry::dequantize(inset[fractions.next() < 0.5 ? edge : (edge + 1) % ring.size()]);
					along = ((corner.x - edgeStart.x) * runX + (corner.y - edgeStart.y) * runY) / (length * length) +
							(fractions.next() - 0.5) * kNearCornerSpreadMeters / length;
				}
				const Vec2 click{
					static_cast<float>(edgeStart.x + runX * along - runY / length * offset),
					static_cast<float>(edgeStart.y + runY * along + runX / length * offset)
				};
				const geometry::Vec2i64 clickMm = geometry::quantize(click);
				if (geometry::pointInPolygon(clickMm, ring) == geometry::PointInPolygon::Outside) {
					continue;
				}
				const Vec2 innerCorner = geometry::dequantize(
					ring[innerCorners[static_cast<std::size_t>(fractions.next() * static_cast<double>(innerCorners.size()))]]
				);
				const double turn = fractions.next() * 2.0 * std::numbers::pi;
				const double margin = (nearCorner ? kNearCornerPassMarginMm : kPassMarginMm) * fractions.next();
				const double pass = (static_cast<double>(halfThicknessMm) + margin) / 1000.0;
				const double aimX = innerCorner.x + std::cos(turn) * pass;
				const double aimY = innerCorner.y + std::sin(turn) * pass;
				const double beyond = 1.05 + fractions.next() * 3.0;
				const Vec2	 start{
					  static_cast<float>(click.x + (aimX - click.x) * beyond), static_cast<float>(click.y + (aimY - click.y) * beyond)
				  };
				const geometry::Vec2i64 startMm = geometry::quantize(start);
				if (geometry::pointInPolygon(startMm, ring) == geometry::PointInPolygon::Outside || dist(start, click) < 0.5F ||
					!bandContainedInRing(startMm, clickMm, halfThicknessMm, ring)) {
					continue;
				}
				const SnapResult		landed = engine.snapWall({start}, click, aids);
				const geometry::Vec2i64 landedMm = geometry::quantize(landed.point);
				const auto				describe = [&] {
					 std::ostringstream text;
					 text << halfThicknessMm << " mm: from (" << start.x << ", " << start.y << ") the click (" << click.x << ", " << click.y
						  << ") lands at (" << landed.point.x << ", " << landed.point.y << ")";
					 return text.str();
				};
				if (landedMm != clickMm) {
					++moved;
				}
				if (!bandContainedInRing(startMm, landedMm, halfThicknessMm, ring)) {
					if (unfitted++ == 0) {
						ADD_FAILURE() << describe() << ", where the wall that fit no longer does";
					}
				}
				if (dist(landed.point, click) > reach + kReachRoundingMeters) {
					if (tooFar++ == 0) {
						ADD_FAILURE() << describe() << ", " << dist(landed.point, click) << " m away";
					}
				}
				if (outsideTheInsetRing(inset, landedMm) > flushInset) {
					if (outOfTheStrip++ == 0) {
						ADD_FAILURE() << describe() << ", out of the strip";
					}
				}
			}
		}
	);
	EXPECT_GT(moved, 0);
	EXPECT_EQ(unfitted, 0);
	EXPECT_EQ(tooFar, 0);
	EXPECT_EQ(outOfTheStrip, 0);
}

// Settling a point the ring moved onto an inset corner a millimetre off can swing the arriving wall's band over an edge
// beside an inner corner the wall passes with a millimetre to spare. On a T and an eight-sided outline far from the
// origin, both Standard, the end the ring chose stays, and the arriving wall fits it.
TEST(SnapEngine, TheSettleAfterTheInsetRingMoveKeepsTheArrivingWallFitting) {
	constexpr std::int64_t		   kHalfThicknessMm = 100;
	const SnappingConfig		   snapping = catchesOutOfTheWay();
	const assets::ConstraintConfig constraints;
	struct Case {
		geometry::Ring	  outline;
		Vec2			  previous;
		Vec2			  pointer;
		geometry::Vec2i64 lands;
	};
	const Case cases[] = {
		{farOffT(), {-158.25277709960938F, -83.42485046386719F}, {-161.5601348876953F, -80.55425262451172F}, {-161493, -80613}},
		{placedRing(
			 {{97.702, -118.141},
			  {102.829, -114.828},
			  {97.191, -113.168},
			  {89.665, -112.392},
			  {88.189, -115.908},
			  {91.176, -118.02},
			  {94.923, -120.074},
			  {98.079, -119.911}},
			 0.0,
			 0.0,
			 0.0
		 ),
		 {97.16472625732422F, -116.08407592773438F},
		 {97.9595947265625F, -119.8498306274414F},
		 {97953, -119815}},
	};
	for (const Case& tried : cases) {
		snap_test::SnapWorld built;
		const FoundationId	 host = built.addFoundation(tried.outline);
		const SnapResult	 result = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
									  .snapWall({tried.previous}, tried.pointer, wallAids(DrawingAids{}, kHalfThicknessMm));
		EXPECT_EQ(geometry::quantize(result.point), tried.lands) << result.point.x << ", " << result.point.y;
		EXPECT_TRUE(ConstructionValidator(constraints, built.world, construction::test::drawing::landingFrame())
						.validateWallPoint(snap_test::stored(std::vector<Vec2>{tried.previous}), snap_test::stored(result.point), presetOfHalfThickness(kHalfThicknessMm), host)
						.ok());
	}
}

// Behind the L's inner corner (3, 3), in the square between the two inset lines and the edges run on past it, a Standard
// end goes onto the nearer inset line, and the wall from there along that line to the next inset corner fits. Around
// the inner corners of other concave foundations, at three thicknesses, no first point is left outside the inset ring
// within the flush inset of it.
TEST(SnapEngine, AnEndBehindAnInnerCornerGoesOntoTheNearerInsetLine) {
	constexpr std::int64_t kHalfThicknessMm = 100;
	snap_test::SnapWorld   built;
	const FoundationId	   host = built.addFoundation({{0.0, 0.0}, {6.0, 0.0}, {6.0, 3.0}, {3.0, 3.0}, {3.0, 6.0}, {0.0, 6.0}});
	const geometry::Ring&  ring = built.world.get(host)->ringMillimeters;
	const SnappingConfig   snapping = catchesOutOfTheWay();
	const snap_test::WorldSnaps engine(snapping, built.world, snap_test::landingFrame());
	const SnapInput		   helpersOff = wallAids(DrawingAids{}, kHalfThicknessMm);

	const SnapResult underTheLine = engine.snapWall({}, {2.95F, 2.905F}, helpersOff);
	EXPECT_EQ(geometry::quantize(underTheLine.point), (geometry::Vec2i64{2950, 2898}));
	EXPECT_TRUE(bandContainedInRing(
		geometry::quantize(underTheLine.point), geometry::quantize(insetCornerAt(ring, 6.0, 3.0, kHalfThicknessMm)), kHalfThicknessMm, ring
	));
	const SnapResult besideTheLine = engine.snapWall({}, {2.905F, 2.95F}, helpersOff);
	EXPECT_EQ(geometry::quantize(besideTheLine.point), (geometry::Vec2i64{2898, 2950}));
	EXPECT_TRUE(bandContainedInRing(
		geometry::quantize(besideTheLine.point), geometry::quantize(insetCornerAt(ring, 3.0, 6.0, kHalfThicknessMm)), kHalfThicknessMm, ring
	));

	// Off the millimetre, so the grid's points don't all fall on round distances from the corner.
	constexpr float	 kGridStepMeters = 0.0153F;
	constexpr int	 kGridHalfWidth = 12;
	constexpr double kOnTheRingMeters = 0.001;
	int				 leftOutside = 0;
	forEachConcaveFoundation(
		[&](const geometry::Ring&		 concave,
			const snap_test::WorldSnaps& concaveEngine,
			std::int64_t				 halfThicknessMm,
			const geometry::Ring&		 inset) {
			const double	flushInset = snap_guides::flushInsetMeters(halfThicknessMm);
			const SnapInput aids = wallAids(DrawingAids{}, halfThicknessMm);
			for (const std::size_t vertex : innerCornersOf(concave)) {
				const Vec2 corner = geometry::dequantize(concave[vertex]);
				for (int row = -kGridHalfWidth; row <= kGridHalfWidth; ++row) {
					for (int column = -kGridHalfWidth; column <= kGridHalfWidth; ++column) {
						const Vec2 click{
							corner.x + kGridStepMeters * static_cast<float>(column), corner.y + kGridStepMeters * static_cast<float>(row)
						};
						const geometry::Vec2i64 clickMm = geometry::quantize(click);
						const double			outside = outsideTheInsetRing(inset, clickMm);
						if (geometry::pointInPolygon(clickMm, concave) == geometry::PointInPolygon::Outside ||
							outside <= kOnTheRingMeters || outside > flushInset) {
							continue;
						}
						const SnapResult landed = concaveEngine.snapWall({}, click, aids);
						if (outsideTheInsetRing(inset, geometry::quantize(landed.point)) > kOnTheRingMeters && leftOutside++ == 0) {
							ADD_FAILURE() << halfThicknessMm << " mm: (" << click.x << ", " << click.y
										  << ") is left outside the inset ring";
						}
					}
				}
			}
		}
	);
	EXPECT_EQ(leftOutside, 0);
}

// A Heavy end back along its wall onto the inset ring would go 2.8 m from the pointer across an eight-sided outline, far
// past what any band move reaches, so it stays where the pointer put it; the wall to it fits as drawn.
TEST(SnapEngine, AnEndIsNotSlidBackFartherThanTheBandMovesReach) {
	constexpr std::int64_t kHeavyHalfThicknessMm = 150;
	const geometry::Ring   outline = placedRing(
		  {{71.788, 135.188},
		   {75.32, 136.233},
		   {77.213, 136.048},
		   {84.601, 137.928},
		   {80.806, 140.052},
		   {79.626, 139.957},
		   {72.978, 144.083},
		   {73.677, 140.779}},
		  0.0,
		  0.0,
		  0.0
	  );
	snap_test::SnapWorld built;
	const FoundationId	 host = built.addFoundation(outline);
	const Vec2			 previous{82.32952880859375F, 138.1048126220703F};
	const Vec2			 pointer{77.21487426757812F, 141.27455139160156F};
	const SnappingConfig snapping = catchesOutOfTheWay();
	const SnapResult	 result = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
								  .snapWall({previous}, pointer, wallAids(DrawingAids{}, kHeavyHalfThicknessMm));
	EXPECT_EQ(result.kind, SnapKind::None);
	EXPECT_EQ(geometry::quantize(result.point), geometry::quantize(pointer));
	EXPECT_TRUE(ConstructionValidator(assets::ConstraintConfig{}, built.world, construction::test::drawing::landingFrame())
					.validateWallPoint(snap_test::stored(std::vector<Vec2>{previous}), snap_test::stored(result.point), presetOfHalfThickness(kHeavyHalfThicknessMm), host)
					.ok());
}

// A point the inset ring moved settles as any other: a Heavy wall's end 0.11 m past the end of a wall flush along the
// bottom edge and 20 mm outside its inset line goes onto that line, within the wall's half thickness of the wall's end,
// and so onto that end.
TEST(SnapEngine, AnEndTheInsetRingMovedJoinsTheWallEndBesideIt) {
	constexpr std::int64_t kHeavyHalfThicknessMm = 150;
	snap_test::SnapWorld   built;
	const FoundationId	   host = built.addFoundation({{0.0, 0.0}, {8.0, 0.0}, {8.0, 4.0}, {0.0, 4.0}});
	const Vec2			   start = insetCornerAt(built.world.get(host)->ringMillimeters, 0.0, 0.0, kHeavyHalfThicknessMm);
	const Vec2			   wallEnd{4.0F, start.y};
	ASSERT_TRUE(
		built.world.commitSegment(construction::test::drawing::landingFrame(), geometry::quantize(start), geometry::quantize(wallEnd), "Wood", "Heavy", host, built.world.version()).ok()
	);
	const SnappingConfig snapping = assets::snappingAtScale(defaults(), 160.0F);
	const SnapResult	 result = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
								  .snapWall({}, {wallEnd.x + 0.11F, wallEnd.y - 0.02F}, wallAids(DrawingAids{}, kHeavyHalfThicknessMm));
	EXPECT_EQ(result.kind, SnapKind::WallEndpoint);
	EXPECT_EQ(geometry::quantize(result.point), geometry::quantize(wallEnd));
}

// Rooms drawn as the wall tool draws them: each wall's end checked as the hover checks it
// (validateWallPoint on the chain), then put through validateWallSegment and committed, as
// commitWallSegments does, before the next is drawn. The registry gives the walls already placed
// their thickness, so a wall overlapping one is refused.
class WallRoomDrawing : public ::testing::Test {
  protected:
	void SetUp() override {
		ConstructionRegistry::Get().clear();
		const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
		ASSERT_TRUE(ConstructionRegistry::Get().load(folder.string()));
	}
	void TearDown() override { ConstructionRegistry::Get().clear(); }

	// The Wood thickness preset every wall here is drawn at.
	std::string preset = "Standard";

	// The building's frame, which the tool draws in: the landing's, unless a test builds elsewhere.
	world::Frame frame = snap_test::landingFrame();

	[[nodiscard]] const assets::ThicknessPreset& thickness() const { return *ConstructionRegistry::Get().getThicknessPreset("Wood", preset); }

	[[nodiscard]] SnapInput aidsFor(const DrawingAids& aids) const {
		const assets::ConstraintConfig& constraints = ConstructionRegistry::Get().constraints();
		return SnapInput{
			.aids = aids,
			.wallHalfThicknessMm = thickness().halfThicknessMm,
			.minSegmentLengthMm = constraints.minSegmentLengthMm,
			.minCornerAngleDegrees = constraints.minCornerAngleDegrees,
			.minWallJunctionAngleDegrees = constraints.minWallJunctionAngleDegrees,
			.minParallelClearanceMm = constraints.minParallelClearanceMm,
		};
	}

	// Why the wall to `end` on `chain` would be refused, or nothing. With `commit`, it is then placed.
	[[nodiscard]] std::optional<std::string>
	refusal(ConstructionWorld& world, const std::vector<Vec2>& chain, Vec2 end, FoundationId host, bool commit) const {
		// Judged in the tool's frame, as the tool judges it.
		const ConstructionValidator validator(ConstructionRegistry::Get().constraints(), world, frame);
		if (const ValidationResult point = validator.validateWallPoint(nearestMillimeters(chain), nearestMillimeter(end), thickness(), host); !point.ok()) {
			return "point refused, code " + std::to_string(static_cast<int>(point.code));
		}
		if (const ValidationResult segment = validator.validateWallSegment(nearestMillimeter(chain.back()), nearestMillimeter(end), thickness(), host); !segment.ok()) {
			return "segment refused, code " + std::to_string(static_cast<int>(segment.code));
		}
		ConstructionWorld  trial = world;
		ConstructionWorld& into = commit ? world : trial;
		if (!into.commitSegment(frame, nearestMillimeter(chain.back()), nearestMillimeter(end), "Wood", preset, host, into.version()).ok()) {
			return std::string("not committed");
		}
		return std::nullopt;
	}

	// What refusal() says of a wall that leaves open ground narrower than the clearance to a wall it doesn't join.
	static std::string tooClose() { return "segment refused, code " + std::to_string(static_cast<int>(ValidationCode::WallClearanceTooSmall)); }

	[[nodiscard]] std::vector<Vec2> insetCorners(const ConstructionWorld& world, FoundationId host) const {
		const geometry::Ring& ring = world.get(host)->ringMillimeters;
		std::vector<Vec2>	  corners;
		for (std::size_t index = 0; index < ring.size(); ++index) {
			corners.push_back(metersFloatOf(outerFaceFlushCorner(ring, index, thickness().halfThicknessMm)));
		}
		return corners;
	}

	// Why the stored graph does not join at `point` as a junction of `degree` walls, or nothing.
	std::optional<std::string> notJoinedAt(const ConstructionWorld& world, const geometry::Vec2i64& point, std::size_t degree) const {
		const VertexId vertex = world.vertexAt(frame.point(point));
		if (vertex == kInvalidVertex) {
			return "no vertex at (" + std::to_string(point.x) + ", " + std::to_string(point.y) + ")";
		}
		const std::size_t walls = world.getVertex(vertex)->segments.size();
		if (walls != degree) {
			return std::to_string(walls) + " walls meet at (" + std::to_string(point.x) + ", " + std::to_string(point.y) + ")";
		}
		return std::nullopt;
	}

	// A wall flush along each edge of `host`'s outline, corner to corner, each placed.
	void wallTheRoom(ConstructionWorld& world, FoundationId host) const {
		const std::vector<Vec2> corners = insetCorners(world, host);
		for (std::size_t index = 0; index < corners.size(); ++index) {
			const auto refused = refusal(world, {corners[index]}, corners[(index + 1) % corners.size()], host, true);
			ASSERT_FALSE(refused) << "outer wall " << index << ": " << *refused;
		}
	}

	// The 4 by 3 m rectangle at 28.7 degrees, whose inset corner at its vertex (3.509, 1.921) is rounded
	// 0.646 mm toward the long edge.
	static geometry::Ring roomAt28Point7Degrees() { return {{0, 0}, {3509, 1921}, {2068, 4552}, {-1441, 2631}}; }

	// That room, then the 4 by 3 m room at every rotation through 90 degrees in steps of 1.7.
	static std::vector<std::pair<geometry::Ring, std::string>> rotatedRooms() {
		std::vector<std::pair<geometry::Ring, std::string>> rooms;
		rooms.emplace_back(roomAt28Point7Degrees(), "28.7 degrees");
		for (double degrees = 0.0; degrees <= 90.0; degrees += 1.7) {
			rooms.emplace_back(snap_test::rectangle(-30.0, -20.0, degrees, 4.0, 3.0), std::to_string(degrees) + " degrees");
		}
		return rooms;
	}

	// Where a room is built: in a building begun at `origin`, `shift` from there (whole metres).
	struct RoomPlace {
		world::WorldPoint origin = construction::test::drawing::landingFrame().origin();
		geometry::Vec2i64 shift;
		std::string		  name = "the landing";
	};

	// `outline` where `place` puts it, with the tool's frame its building's.
	geometry::Ring movedTo(geometry::Ring outline, const RoomPlace& place) {
		for (geometry::Vec2i64& vertex : outline) {
			vertex = vertex + place.shift;
		}
		frame = world::Frame::at(place.origin);
		return outline;
	}

	// The pointer at `fromRoom` millimetres from the room's origin `shift` (whole metres), on a 2^-13 m lattice: a
	// float holds it exactly within 2,048 m, so sweeps in different places point alike.
	[[nodiscard]] static Vec2 pointerAt(const geometry::Vec2i64& shift, geometry::Vec2d fromRoom) {
		constexpr double kLatticePerMeter = 8192.0;
		EXPECT_TRUE(shift.x % geometry::kMillimetersPerMeter == 0 && shift.y % geometry::kMillimetersPerMeter == 0);
		const auto onLattice = [](std::int64_t originMm, double millimeters) {
			return static_cast<float>(
				static_cast<double>(originMm / geometry::kMillimetersPerMeter) +
				std::round(millimeters / static_cast<double>(geometry::kMillimetersPerMeter) * kLatticePerMeter) / kLatticePerMeter
			);
		};
		return {onLattice(shift.x, fromRoom.x), onLattice(shift.y, fromRoom.y)};
	}

	// What one sweep tried and what came of each try, its points measured from the room so that sweeps of the
	// same room in different places compare.
	struct Sweep {
		int						 tried = 0;
		int						 refused = 0;
		int						 leaningTooNearASide = 0;
		std::vector<std::string> verdicts; // what was tried and what came of it
		std::vector<std::pair<geometry::Vec2i64, geometry::Vec2i64>> ends; // each try's start and end, from the room
	};

	[[nodiscard]] static std::string fromRoom(const geometry::Vec2i64& point, const geometry::Vec2i64& shift) {
		const geometry::Vec2i64 relative = point - shift;
		return "(" + std::to_string(relative.x) + ", " + std::to_string(relative.y) + ")";
	}

	// A walled room at every rotation through 90 degrees in steps of 1.7, and the 4 by 3 m room at 28.7, with
	// walls 0.15, 0.2, and 0.3 m thick, all at `place`: a partition from inside, square to a wall or leaning
	// 35 degrees off square, with the pointer on that wall's centre line at up to six places along its middle
	// third, those far enough from the corners that the partition keeps the clearance from the side walls.
	Sweep partitionSweep(const RoomPlace& place) {
		const geometry::Vec2i64& shift = place.shift;
		Sweep		 sweep;
		const double clearanceMeters =
			static_cast<double>(ConstructionRegistry::Get().constraints().minParallelClearanceMm) / static_cast<double>(geometry::kMillimetersPerMeter);
		for (const char* thicknessName : {"Light", "Standard", "Heavy"}) {
			preset = thicknessName;
			const SnapInput aids = aidsFor(snap_test::everyAidOn());
			const double	thicknessMeters = static_cast<double>(thickness().thicknessMeters);
			for (const auto& [unmoved, name] : rotatedRooms()) {
				const geometry::Ring outline = movedTo(unmoved, place);
				snap_test::SnapWorld walled{.frame = frame};
				const FoundationId	 host = walled.addFoundation(outline);
				wallTheRoom(walled.world, host);
				const SnappingConfig snapping = assets::snappingAtScale(defaults(), 96.0F);
				const snap_test::WorldSnaps engine(snapping, walled.world, frame);
				// The inset corners in metres from the room's origin, the same wherever the room and the frame are.
				std::vector<geometry::Vec2d> corners;
				for (std::size_t index = 0; index < outline.size(); ++index) {
					const geometry::Vec2i64 corner = outerFaceFlushCorner(outline, index, thickness().halfThicknessMm) - shift;
					corners.push_back(geometry::Vec2d{static_cast<double>(corner.x), static_cast<double>(corner.y)} * 0.001);
				}
				for (std::size_t edge = 0; edge < corners.size(); ++edge) {
					const geometry::Vec2d from = corners[edge];
					const geometry::Vec2d to = corners[(edge + 1) % corners.size()];
					const double		  span = geometry::length(to - from);
					const geometry::Vec2d along = (to - from) * (1.0 / span);
					const geometry::Vec2d inward{-along.y, along.x}; // the ring is counter-clockwise
					for (const double fraction : {0.37, 0.42, 0.47, 0.53, 0.58, 0.63}) {
						const auto clearOfTheSides = [&](double alongMeters) {
							return std::min(alongMeters, span - alongMeters) - thicknessMeters >= clearanceMeters + 0.005;
						};
						if (!clearOfTheSides(fraction * span)) {
							continue;
						}
						const geometry::Vec2d onWall = from + along * (span * fraction);
						// Leaning with its start toward the middle of the wall, away from the nearer corner, sometimes on
						// past the middle toward the other.
						const double toMiddle = fraction < 0.5 ? 1.0 : -1.0;
						for (const double leanDegrees : {0.0, 35.0}) {
							const double lean = leanDegrees * snap_test::kRadiansPerDegree;
							if (!clearOfTheSides(fraction * span + toMiddle * 0.9 * std::sin(lean))) {
								++sweep.leaningTooNearASide;
								continue;
							}
							const geometry::Vec2d out = inward * std::cos(lean) + along * (toMiddle * std::sin(lean));
							// The start as a click places it: on the millimetre.
							const Vec2		 start = metersFloatOf(nearestMillimeter(pointerAt(shift, (onWall + out * 0.9) * 1000.0)));
							const SnapResult end = engine.snapWall({start}, pointerAt(shift, onWall * 1000.0), aids);
							// The end as a click places it, from the snap's construction.
							const geometry::Vec2i64 placedEnd = committedPoint(end);
							ConstructionWorld		world = walled.world;
							++sweep.tried;
							std::optional<std::string> why;
							if (end.kind != SnapKind::WallSegment) {
								why = "snapped as kind " + std::to_string(static_cast<int>(end.kind));
							} else if (auto refusedWhy = refusal(world, {start}, metersFloatOf(placedEnd), host, true)) {
								why = std::move(refusedWhy);
							} else {
								why = notJoinedAt(world, placedEnd, 3);
							}
							if (!why && !wall_host_test::wallsInsideHostsAndOpeningsOnWalls(world)) {
								why = "a split wall reaches outside the foundation";
							}
							const std::string label = preset + ", " + name + ", wall " + std::to_string(edge) + " at " + std::to_string(fraction) +
													  ", leaning " + std::to_string(leanDegrees) + ": from " + fromRoom(nearestMillimeter(start), shift) +
													  " to " + fromRoom(placedEnd, shift);
							sweep.verdicts.push_back(
								preset + ", " + name + ", wall " + std::to_string(edge) + " at " + std::to_string(fraction) + ", leaning " +
								std::to_string(leanDegrees) + (why ? ": " + *why : std::string(": joined"))
							);
							sweep.ends.emplace_back(nearestMillimeter(start) - shift, placedEnd - shift);
							if (why && sweep.refused++ < 8) {
								ADD_FAILURE() << place.name << ": " << label << " " << *why;
							}
						}
					}
				}
			}
		}
		return sweep;
	}

	// Partitions drawn out to an edge's flush line first, the pointer on every millimetre point within rounding
	// of it moved out square onto the edge and the end snapped onto the line, then the wall flush along that edge corner to corner, each end
	// snapped onto its inset corner (the aids off), on the 4 by 3 m room at 28.7 degrees and at 30, with walls 0.15, 0.2, and
	// 0.3 m thick, all at `place`. Every point is where a click on the snap places it.
	Sweep flushWallSweep(const RoomPlace& place) {
		const geometry::Vec2i64& shift = place.shift;
		Sweep sweep;
		for (const char* thicknessName : {"Light", "Standard", "Heavy"}) {
			preset = thicknessName;
			const std::int64_t insetMm = thickness().halfThicknessMm + snap_guides::kFlushInsetSafetyMm;
			for (const auto& [unmoved, name] : std::vector<std::pair<geometry::Ring, std::string>>{
					 {roomAt28Point7Degrees(), "28.7 degrees"},
					 {snap_test::rectangle(-30.0, -20.0, 30.0, 4.0, 3.0), "30 degrees"},
				 }) {
				const geometry::Ring outline = movedTo(unmoved, place);
				snap_test::SnapWorld bare{.frame = frame};
				const FoundationId	 host = bare.addFoundation(outline);
				const SnappingConfig snapping = assets::snappingAtScale(defaults(), 96.0F);
				const snap_test::WorldSnaps engine(snapping, bare.world, frame);
				// With the aids off, so the edge and corner hits (always on) place the ends, not a guide crossing near them.
				SnapInput aids = aidsFor(snap_test::allAidsOff());
				aids.wallFoundation = host;
				for (std::size_t edge = 0; edge < unmoved.size(); ++edge) {
					// The flush line, exactly: the ring edge moved in by the inset, worked out where the room was drawn.
					const geometry::Vec2i64& edgeStart = unmoved[edge];
					const geometry::Vec2i64& edgeEnd = unmoved[(edge + 1) % unmoved.size()];
					const double			 alongX = static_cast<double>(edgeEnd.x - edgeStart.x);
					const double			 alongY = static_cast<double>(edgeEnd.y - edgeStart.y);
					const double			 length = std::hypot(alongX, alongY);
					const double			 normalX = -alongY / length;
					const double			 normalY = alongX / length;
					const double			 lineX = static_cast<double>(edgeStart.x) + normalX * static_cast<double>(insetMm);
					const double			 lineY = static_cast<double>(edgeStart.y) + normalY * static_cast<double>(insetMm);
					const auto				 offLine = [&](double x, double y) { return std::abs((x - lineX) * normalX + (y - lineY) * normalY); };

					std::vector<geometry::Vec2i64> ends;
					for (double along = 0.2 * length; along <= 0.8 * length; along += 50.0) {
						const double x = lineX + alongX / length * along;
						const double y = lineY + alongY / length * along;
						for (const double cornerX : {std::floor(x), std::ceil(x)}) {
							for (const double cornerY : {std::floor(y), std::ceil(y)}) {
								const geometry::Vec2i64 lattice{static_cast<std::int64_t>(cornerX), static_cast<std::int64_t>(cornerY)};
								if (offLine(cornerX, cornerY) <= 0.71 && std::find(ends.begin(), ends.end(), lattice) == ends.end()) {
									ends.push_back(lattice);
								}
							}
						}
					}
					// The pointer at a point measured from the room, snapped onto the bare room after `chain`, and placed.
					const auto placedAt = [&](const std::vector<Vec2>& chain, geometry::Vec2d fromRoom) {
						const SnapResult snapped = engine.snapWall(chain, pointerAt(shift, fromRoom), aids);
						return std::pair{snapped.kind, committedPoint(snapped)};
					};
					const auto toRoom = [](const geometry::Vec2i64& point) {
						return geometry::Vec2d{static_cast<double>(point.x), static_cast<double>(point.y)};
					};
					// The pointer on each of the edge's corners, snapped onto its inset corner.
					const auto [fromKind, flushFrom] = placedAt({}, toRoom(unmoved[edge]));
					const auto [toKind, flushTo] = placedAt({metersFloatOf(flushFrom)}, toRoom(unmoved[(edge + 1) % unmoved.size()]));
					for (const geometry::Vec2i64& unmovedEnd : ends) {
						ConstructionWorld world = bare.world;
						++sweep.tried;
						const geometry::Vec2i64 start = unmovedEnd + shift +
							geometry::Vec2i64{
								static_cast<std::int64_t>(std::lround(normalX * 900.0)), static_cast<std::int64_t>(std::lround(normalY * 900.0))
							};
						// The pointer on the foundation's edge, square out from the point, as a player points at the edge.
						const auto [endKind, end] = placedAt(
							{metersFloatOf(start)},
							toRoom(unmovedEnd) - geometry::Vec2d{normalX, normalY} * static_cast<double>(insetMm)
						);
						std::optional<std::string> why;
						if (endKind != SnapKind::Edge) {
							why = "partition snapped as kind " + std::to_string(static_cast<int>(endKind));
						} else if (fromKind != SnapKind::Vertex || toKind != SnapKind::Vertex) {
							why = "flush wall snapped as kinds " + std::to_string(static_cast<int>(fromKind)) + " and " +
								  std::to_string(static_cast<int>(toKind));
						} else if (auto partition = refusal(world, {metersFloatOf(start)}, metersFloatOf(end), host, true)) {
							why = "partition " + *partition;
						} else if (auto outer = refusal(world, {metersFloatOf(flushFrom)}, metersFloatOf(flushTo), host, true)) {
							why = "flush wall " + *outer;
						} else {
							why = notJoinedAt(world, end, 3);
						}
						if (!why && !wall_host_test::wallsInsideHostsAndOpeningsOnWalls(world)) {
							why = "the flush wall reaches outside the foundation";
						}
						const std::string label = preset + ", " + name + ", edge " + std::to_string(edge) + ": partition to " + fromRoom(end, shift);
						sweep.verdicts.push_back(label + (why ? " " + *why : std::string(" joined")));
						sweep.ends.emplace_back(end - shift, end - shift);
						if (why && sweep.refused++ < 8) {
							ADD_FAILURE() << place.name << ": " << label << " " << *why;
						}
					}
				}
			}
		}
		return sweep;
	}

	// Fails with the tries of `far` whose verdict or ends differ from `here`'s, the first few of them.
	static void expectSameOutcomes(const Sweep& far, const Sweep& here, const std::string& place) {
		ASSERT_EQ(far.verdicts.size(), here.verdicts.size()) << place;
		int			differ = 0;
		std::string shown;
		for (std::size_t index = 0; index < far.verdicts.size(); ++index) {
			const auto& [farStart, farEnd] = far.ends[index];
			const auto& [hereStart, hereEnd] = here.ends[index];
			if ((far.verdicts[index] != here.verdicts[index] || farStart != hereStart || farEnd != hereEnd) && differ++ < 4) {
				shown += "\n  here: " + here.verdicts[index] + " " + fromRoom(hereStart, {}) + " to " + fromRoom(hereEnd, {}) + "\n  " + place +
						 ": " + far.verdicts[index] + " " + fromRoom(farStart, {}) + " to " + fromRoom(farEnd, {});
			}
		}
		EXPECT_EQ(differ, 0) << place << ", of " << far.verdicts.size() << shown;
	}

	// Where the drawing tools are tested away from the landing: round the planet, the room where its building was begun
	// and out toward the reach of a building's frame.
	static std::vector<RoomPlace> farPlaces() {
		return {
			{world::test::pointAt(world::test::kTestPlaces[1]), {}, "the equator"},
			{world::test::pointAt(world::test::kTestPlaces[2]), {500'000, -500'000}, "a corner of the cube, 700 m from where the building began"},
			{world::test::pointAt(world::test::kTestPlaces[4]), {-1'400'000, 1'200'000}, "longitude 180, 1.8 km from where the building began"},
			{world::test::pointAt(world::test::kTestPlaces[5]), {1'400'000, 1'200'000}, "52 km from the pole, 1.8 km from where the building began"},
		};
	}
};


// A rectangle at any rotation, its corners placed to the millimetre as a click places them, with a
// neighbour turned 1.3 degrees from it: every helper on, the pointer 10 cm short of, on, or 3 cm past
// each next inset corner, clockwise and counter-clockwise, as one chain and as one wall at a time, each
// started where the pointer on the previous corner snaps. Every wall is placed and the room closes. Short, a
// rounded length can end past flush within a wall's thickness of the next edge, where a wall flush along that
// edge would overlap it, and a wall drawn on its own from the corner could start a crack away from the one before.
TEST_F(WallRoomDrawing, ClosesWhereverThePointerMeetsEachCorner) {
	const SnapInput aids = aidsFor(snap_test::everyAidOn());

	struct Room {
		geometry::Ring				  outline;
		std::optional<geometry::Ring> neighbour;
		std::string					  name;
	};
	int closed = 0;
	const auto drawRoom = [&](const Room& room, float pixelsPerMeter, float overshoot, bool clockwise, bool wallByWall) {
		snap_test::SnapWorld built;
		const FoundationId	 host = built.addFoundation(room.outline);
		if (room.neighbour) {
			built.addFoundation(*room.neighbour);
		}
		std::vector<Vec2> corners = insetCorners(built.world, host);
		if (clockwise) {
			std::reverse(corners.begin(), corners.end());
		}
		const std::string label = room.name + " at " + std::to_string(pixelsPerMeter) + " px/m, overshoot " + std::to_string(overshoot) +
								  (clockwise ? ", clockwise" : ", counter-clockwise") + (wallByWall ? ", wall by wall" : ", one chain");
		std::vector<Vec2> chain{corners[0]};
		for (std::size_t next = 1; next <= corners.size(); ++next) {
			const SnappingConfig snapping = assets::snappingAtScale(defaults(), pixelsPerMeter);
			const snap_test::WorldSnaps engine(snapping, built.world, snap_test::landingFrame());
			if (wallByWall) {
				chain = {engine.snapWall({}, corners[next - 1], aids).point};
			}
			const Vec2		 target = corners[next % corners.size()];
			const Vec2		 from = chain.back();
			const float		 span = dist(from, target);
			const bool		 closing = next == corners.size();
			const Vec2		 pointer = closing ? target
											   : Vec2{target.x + (target.x - from.x) / span * overshoot, target.y + (target.y - from.y) / span * overshoot};
			const SnapResult result = engine.snapWall(chain, pointer, aids);
			if (const auto refused = refusal(built.world, chain, result.point, host, true)) {
				ADD_FAILURE() << label << ": wall " << next << " from (" << chain.back().x << ", " << chain.back().y << ") to (" << result.point.x << ", " << result.point.y << ") " << *refused;
				return;
			}
			chain.push_back(result.point);
		}
		++closed;
	};

	std::vector<Room> rooms;
	rooms.push_back({.outline = roomAt28Point7Degrees(), .neighbour = std::nullopt, .name = "28.7 degrees"});
	for (double degrees = 0.0; degrees < 90.0; degrees += 7.3) {
		const double along = degrees * snap_test::kRadiansPerDegree;
		rooms.push_back({
			.outline = snap_test::rectangle(-30.0, -20.0, degrees, 4.0, 3.0),
			.neighbour = snap_test::rectangle(-30.0 + 5.0 * std::cos(along), -20.0 + 5.0 * std::sin(along), degrees + 1.3, 3.0, 2.0),
			.name = std::to_string(degrees) + " degrees",
		});
	}
	for (const Room& room : rooms) {
		for (const float pixelsPerMeter : {160.0F, 24.0F}) {
			for (const float overshoot : {-0.10F, -0.05F, 0.0F, 0.03F, 0.10F}) {
				for (const bool clockwise : {false, true}) {
					for (const bool wallByWall : {false, true}) {
						drawRoom(room, pixelsPerMeter, overshoot, clockwise, wallByWall);
					}
				}
			}
		}
	}
	// 14 rooms, two scales, five overshoots, both ways round, as a chain and wall by wall.
	EXPECT_EQ(closed, 560);
}

// A rectangle at any rotation: two of its walls drawn on its inset corners, then the angle step and
// rounding take the pointer 2 cm past each next inset corner, and the room closes. An inset corner is
// rounded up to 0.71 mm off a rotated edge's inset line, so an angle step off a wall between two of
// them drifts off the next line by rounding alone.
TEST_F(WallRoomDrawing, ClosesOnARotatedRectangle) {
	const SnappingConfig snapping = assets::snappingAtScale(defaults(), 160.0F);
	const SnapInput		 aids = aidsFor(kAngleAndRounding);

	const auto closeRoom = [&](const geometry::Ring& outline, bool clockwise, const std::string& name) {
		snap_test::SnapWorld built;
		const FoundationId	 host = built.addFoundation(outline);
		std::vector<Vec2>	 corners = insetCorners(built.world, host);
		if (clockwise) {
			std::reverse(corners.begin() + 1, corners.end());
		}
		std::vector<Vec2> chain{corners[0]};
		for (std::size_t next = 1; next <= corners.size(); ++next) {
			const Vec2 target = corners[next % corners.size()];
			Vec2	   end = target;
			if (next >= 2) {
				const Vec2 from = chain.back();
				const float span = dist(from, target);
				end = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
						  .snapWall(
							  chain, {target.x + (target.x - from.x) / span * 0.02F, target.y + (target.y - from.y) / span * 0.02F}, aids
						  )
						  .point;
			}
			if (const auto refused = refusal(built.world, chain, end, host, true)) {
				ADD_FAILURE() << name << ": wall " << next << " from (" << chain.back().x << ", " << chain.back().y << ") to (" << end.x << ", " << end.y << ") " << *refused;
				return;
			}
			chain.push_back(end);
		}
	};

	// The 28.7 degree room drawn clockwise: the last wall, from the rounded inset corner, runs along the long edge.
	closeRoom(roomAt28Point7Degrees(), true, "28.7 degrees");
	for (double degrees = 0.0; degrees < 90.0; degrees += 1.7) {
		closeRoom(snap_test::rectangle(-30.0, -20.0, degrees, 4.0, 3.0), false, std::to_string(degrees) + " degrees");
	}
}

namespace {

	// An L with its reflex corner at the origin (mm): the top-left edge runs west from it, the inner edge north.
	const geometry::Ring kReflexL{{-4000, 0}, {0, 0}, {0, -4000}, {4000, -4000}, {4000, 4000}, {-4000, 4000}};

} // namespace

// Beside an L's reflex corner: a rounded 3.9 m along one edge's inset line, ending 2 mm past the other edge's line,
// where the flush wall along it runs on past the raw corner; and a rounded 1.5 m ending in that pocket between both
// edges' ends. Each end moves onto the inset corner the two flush walls end on and is placed, and the walls flush
// along both edges are then placed too.
TEST_F(WallRoomDrawing, WallEndBesideAReflexCornerClearsBothFlushWalls) {
	const SnappingConfig snapping = assets::snappingAtScale(defaults(), 160.0F);
	const auto			 drawTo = [&](Vec2 start, Vec2 pointer, const DrawingAids& aids, const std::string& label) {
		  snap_test::SnapWorld built;
		  const FoundationId   host = built.addFoundation(kReflexL);
		  const std::vector<Vec2> corners = insetCorners(built.world, host);
		  if (start.x == 0.0F && start.y == 0.0F) {
			  start = corners[0];
		  }
		  const SnapResult result =
			  snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame()).snapWall({start}, pointer, aidsFor(aids));
		  EXPECT_EQ(geometry::quantize(result.point), geometry::quantize(corners[1])) << label << ": " << result.point.x << ", " << result.point.y;
		  ASSERT_FALSE(refusal(built.world, {start}, result.point, host, true)) << label;
		  // A wall drawn along an edge is that edge's flush wall.
		  if (start != corners[0]) {
			  EXPECT_FALSE(refusal(built.world, {corners[0]}, corners[1], host, false)) << label << ": the flush wall along the top-left edge";
		  }
		  EXPECT_FALSE(refusal(built.world, {corners[1]}, corners[2], host, false)) << label << ": the flush wall along the inner edge";
	};
	drawTo({}, {0.03F, 0.11F}, kAngleAndRounding, "3.9 m along the inset line");
	drawTo({0.016F, 1.579F}, {0.098F, 0.081F}, DrawingAids{.roundLengths = true}, "1.5 m into the pocket");
}

// A wall coming in at 45 degrees on the angle step toward the same reflex corner: the snap ends it on the inner edge's
// inset line 0.181 m south of the inset corner, past the raw corner, where it is placed. Its band then comes within
// 10 mm of the top-left flush wall's band and 0.11 m of the inner flush wall's end, so both flush
// walls are refused as leaving open ground narrower than the clearance. With every helper on the snap takes the same
// pointer to the inner corner itself (Vertex), and both flush walls are accepted; this needs only the angle step on.
TEST_F(WallRoomDrawing, AFortyFiveDegreeWallEndingPastAReflexCornerLeavesBothFlushWallsTooClose) {
	const SnappingConfig	snapping = assets::snappingAtScale(defaults(), 160.0F);
	snap_test::SnapWorld	built;
	const FoundationId		host = built.addFoundation(kReflexL);
	const std::vector<Vec2> corners = insetCorners(built.world, host);
	const Vec2				start{-1.221F, 1.606F};
	const SnapResult		result = snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame())
								  .snapWall({start}, {0.1927F, 0.192F}, aidsFor(DrawingAids{.angleSteps = true}));
	EXPECT_EQ(result.kind, SnapKind::Angle);
	EXPECT_EQ(geometry::quantize(result.point), (geometry::Vec2i64{102, 283}));
	EXPECT_EQ(geometry::quantize(corners[1]), (geometry::Vec2i64{102, 102}));
	ASSERT_FALSE(refusal(built.world, {start}, result.point, host, true));
	EXPECT_EQ(refusal(built.world, {corners[0]}, corners[1], host, false), tooClose()) << "the flush wall along the top-left edge";
	EXPECT_EQ(refusal(built.world, {corners[1]}, corners[2], host, false), tooClose()) << "the flush wall along the inner edge";
}

// Two rotated rooms beside a pentagon with a wall on it, where the building began and 1.8 km out two ways: three walls
// placed on a room's inset corners, then the pointer anywhere within 14 cm along the closing wall's
// line and 3 cm across it from the last corner. Wherever it lands on the floor, the closing wall is
// placed, whatever the thickness of either wall: an end that stops a few centimetres short of the wall it closes on
// would leave a crack, and one that arrives within a millimetre of that wall's end without landing on it would
// overlap it. A wall thicker than the corner's is left out: its outer face there is off the foundation.
TEST_F(WallRoomDrawing, ClosingWallIsPlacedWhereverThePointerMeetsTheLastCorner) {
	using Outline = std::vector<std::pair<double, double>>;
	const Outline roomA{{-38.221, -18.561}, {-35.921, -22.545}, {-30.508, -19.420}, {-32.808, -15.436}};
	const Outline roomC{{-36.0, -13.0}, {-32.491, -11.079}, {-33.932, -8.448}, {-37.441, -10.369}};
	const Outline pentagon{{-21.342, -22.545}, {-21.342, -27.145}, {-18.242, -27.145}, {-12.542, -22.545}, {-16.122, -18.109}};
	const auto	  shifted = [](const Outline& outline, double dx, double dy) {
		 geometry::Ring ring;
		 for (const auto& [x, y] : outline) {
			 ring.push_back(snap_test::millimeters(x + dx, y + dy));
		 }
		 return ring;
	};

	const std::vector<std::pair<std::string, std::string>> standingThenDrawn{
		{"Light", "Light"}, {"Standard", "Light"}, {"Standard", "Standard"}, {"Heavy", "Light"}, {"Heavy", "Standard"}, {"Heavy", "Heavy"},
	};
	const std::vector<std::pair<double, double>> places{{0, 0}, {1400, 1200}, {-1400, 1200}};
	int							   placed = 0;
	std::vector<int>			   refusedAt(places.size(), 0);
	std::string					   refusedLabels;
	for (const auto& [standing, drawn] : standingThenDrawn) {
		for (std::size_t place = 0; place < places.size(); ++place) {
			const auto [dx, dy] = places[place];
			for (const bool closeA : {true, false}) {
				for (const float pixelsPerMeter : {160.0F, 96.0F, 48.0F}) {
					preset = standing;
					snap_test::SnapWorld built;
					const FoundationId	 hostA = built.addFoundation(shifted(roomA, dx, dy));
					const FoundationId	 hostB = built.addFoundation(shifted(pentagon, dx, dy));
					const FoundationId	 hostC = built.addFoundation(shifted(roomC, dx, dy));
					const std::vector<Vec2> beside = insetCorners(built.world, hostB);
					ASSERT_FALSE(refusal(built.world, {beside[0]}, beside[1], hostB, true));
					const FoundationId		host = closeA ? hostA : hostC;
					const std::vector<Vec2> corner = insetCorners(built.world, host);
					ASSERT_FALSE(refusal(built.world, {corner[0]}, corner[1], host, true));
					ASSERT_FALSE(refusal(built.world, {corner[1]}, corner[2], host, true));
					ASSERT_FALSE(refusal(built.world, {corner[0]}, corner[3], host, true));

					preset = drawn;
					const SnapInput	 aids = aidsFor(snap_test::everyAidOn());
					const SnappingConfig snapping = assets::snappingAtScale(defaults(), pixelsPerMeter);
					const snap_test::WorldSnaps engine(snapping, built.world, snap_test::landingFrame());
					const float		 span = dist(corner[3], corner[2]);
					const Vec2		 along{(corner[2].x - corner[3].x) / span, (corner[2].y - corner[3].y) / span};
					for (int step = -7; step <= 7; ++step) {
						for (const float across : {-0.03F, -0.015F, 0.0F, 0.015F, 0.03F}) {
							const float t = 0.02F * static_cast<float>(step);
							const Vec2	pointer{corner[2].x + along.x * t - along.y * across, corner[2].y + along.y * t + along.x * across};
							const SnapResult result = engine.snapWall({corner[3]}, pointer, aids);
							const auto		 why = refusal(built.world, {corner[3]}, result.point, host, false);
							if (!why) {
								++placed;
							} else {
								++refusedAt[place];
								refusedLabels += "\n  " + drawn + " onto " + standing + (closeA ? ", room A at (" : ", room C at (") + std::to_string(dx) +
												 ", " + std::to_string(dy) + "), " + std::to_string(pixelsPerMeter) + " px/m, step " +
												 std::to_string(step) + ", " + std::to_string(across) + " across: " + *why;
							}
						}
					}
				}
			}
		}
	}
	// Six pairs, three places, both rooms, three scales, 75 pointers each. The same 6 are refused at each place,
	// all a Light wall onto a Heavy corner in room C: a guide takes the pointer, and moving that point out of the
	// edge's band slides it 0.28 m away from the corner.
	EXPECT_EQ(placed + std::accumulate(refusedAt.begin(), refusedAt.end(), 0), 8100);
	for (std::size_t place = 0; place < places.size(); ++place) {
		EXPECT_LE(refusedAt[place], 6) << "place " << place << ", refused:" << refusedLabels;
	}
}

// A wall drawn from a short wall's start at an angle to it: its end is nearer that wall's far end than the reach onto a
// corner, but going there would lay the one along the other, so it stays where the aids put it. The same where a branch
// has split the short wall, whose far end is then another piece's. Drawn from elsewhere, an end there goes onto the far
// end, which closes a room.
TEST_F(WallRoomDrawing, AWallIsNotPulledBackAlongTheWallItStartsFrom) {
	const SnapInput		 aids = aidsFor(snap_test::everyAidOn());
	const SnappingConfig snapping = assets::snappingAtScale(defaults(), 24.0F);
	const Vec2			 start{3.0F, 3.0F};
	struct Case {
		Vec2 farEnd;
		bool branched = false;
		Vec2 pointer;
	};
	for (const Case& tried : {
			 Case{.farEnd = {3.8F, 3.0F}, .branched = false, .pointer = {3.558F, 3.642F}},
			 Case{.farEnd = {4.1F, 3.0F}, .branched = true, .pointer = {3.6F, 3.72F}},
		 }) {
		SCOPED_TRACE(tried.branched ? "a branched wall" : "a whole wall");
		snap_test::SnapWorld built;
		const FoundationId	 host = built.addFoundation({{0.0, 0.0}, {9.0, 0.0}, {9.0, 7.0}, {0.0, 7.0}});
		ASSERT_FALSE(refusal(built.world, {start}, tried.farEnd, host, true));
		if (tried.branched) {
			ASSERT_FALSE(refusal(built.world, {{3.5F, 3.0F}}, {3.5F, 1.5F}, host, true));
		}
		const snap_test::WorldSnaps engine(snapping, built.world, snap_test::landingFrame());

		const SnapResult drawn = engine.snapWall({start}, tried.pointer, aids);
		EXPECT_NE(drawn.kind, SnapKind::WallEndpoint);
		const auto refused = refusal(built.world, {start}, drawn.point, host, false);
		EXPECT_FALSE(refused) << "the end at (" << drawn.point.x << ", " << drawn.point.y << "): " << *refused;

		const Vec2		 elsewhere{tried.farEnd.x, 5.0F};
		const SnapResult closing = engine.snapWall({elsewhere}, {tried.farEnd.x, 3.68F}, aids);
		EXPECT_EQ(closing.kind, SnapKind::WallEndpoint);
		EXPECT_EQ(geometry::quantize(closing.point), geometry::quantize(tried.farEnd));
		EXPECT_FALSE(refusal(built.world, {elsewhere}, closing.point, host, false));
	}
}

// Zoomed out, an edge catches from 0.75 m, so half of each wall more would reach past the clearance. A wall square to the
// foundation edge 0.92 m from the end of the one flush along it leaves 0.82 m between them, and stands there.
TEST_F(WallRoomDrawing, AnEndPastTheClearanceIsLeftWhereItStands) {
	const SnapInput		 aids = aidsFor(snap_test::allAidsOff());
	const SnappingConfig snapping = assets::snappingAtScale(defaults(), 16.0F);
	snap_test::SnapWorld built;
	const FoundationId	 host = built.addFoundation({{0.0, 0.0}, {9.0, 0.0}, {9.0, 7.0}, {0.0, 7.0}});
	ASSERT_FALSE(refusal(built.world, {{1.0F, 0.102F}}, {4.0F, 0.102F}, host, true));
	const Vec2		 start{4.92F, 3.0F};
	const SnapResult result =
		snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame()).snapWall({start}, {4.92F, -0.6F}, aids);
	EXPECT_EQ(result.kind, SnapKind::Edge);
	EXPECT_EQ(geometry::quantize(result.point), (geometry::Vec2i64{4920, 102}));
	EXPECT_FALSE(refusal(built.world, {start}, result.point, host, false));
}

// The foundation edge puts this end on the wall flush along it, 0.55 m from that wall's end: it joins the wall there, and
// is not carried on to the end.
TEST_F(WallRoomDrawing, AnEndRestingOnAWallJoinsItWhereItRests) {
	const SnapInput		 aids = aidsFor(snap_test::allAidsOff());
	const SnappingConfig snapping = assets::snappingAtScale(defaults(), 24.0F);
	snap_test::SnapWorld built;
	const FoundationId	 host = built.addFoundation({{0.0, 0.0}, {9.0, 0.0}, {9.0, 7.0}, {0.0, 7.0}});
	ASSERT_FALSE(refusal(built.world, {{1.0F, 0.102F}}, {6.0F, 0.102F}, host, true));
	const Vec2		 start{5.45F, 3.0F};
	const SnapResult result =
		snap_test::WorldSnaps(snapping, built.world, snap_test::landingFrame()).snapWall({start}, {5.45F, -0.45F}, aids);
	EXPECT_EQ(result.kind, SnapKind::Edge);
	EXPECT_EQ(geometry::quantize(result.point), (geometry::Vec2i64{5450, 102}));
	EXPECT_FALSE(refusal(built.world, {start}, result.point, host, false));
}

// A partition from inside to the middle of every wall of a rotated room (partitionSweep). The end lands on the wall to the millimetre, almost never exactly on the line between its
// rounded ends, and the partition joins it: the wall is split there.
TEST_F(WallRoomDrawing, PartitionsJoinTheMiddleOfEveryWallOfARotatedRoom) {
	const Sweep sweep = partitionSweep({});
	EXPECT_EQ(sweep.refused, 0) << "of " << sweep.tried;
	// The leaning partitions left out are the ones whose start would come within the clearance of a side wall: 648
	// against 6696 tried. More would mean the sweep had stopped trying what it says it tries.
	EXPECT_EQ(sweep.tried, 6696);
	EXPECT_EQ(sweep.leaningTooNearASide, 648);
}

// Partitions drawn out to an edge's flush line, then the wall flush along that edge (flushWallSweep): it runs
// past the partition's end, which sits up to a rounding off its line, and joins the partition there.
TEST_F(WallRoomDrawing, FlushWallJoinsEveryPartitionDrawnOutToItsLine) {
	const Sweep sweep = flushWallSweep({});
	EXPECT_EQ(sweep.refused, 0) << "of " << sweep.tried;
}

// Points the tools build from stored geometry, the pointer at the same point of the room in every place, over a grid around
// the 28.7 degree room and past it: a wall end on an inset edge, a guide crossing, a wall from inside the room ended on
// the crossing of the inset ring, and a rectangle corner on the room's edge. Round the planet and far out in a building
// (farPlaces), each comes out as at the landing and commits to the same millimetre, measured from the room. Past 1,024 m
// from the frame's corner a float's step is an eighth of a millimetre, so there one pointer, right on the rim of a
// snap's reach, may fall the other way. Each kind is caught often enough to count.
TEST_F(WallRoomDrawing, ConstructedPointsAreTheSameMillimetreInEveryPlace) {
	preset = "Standard";
	struct Outcome {
		int				  kind = 0;
		geometry::Vec2i64 placed;
		bool			  operator==(const Outcome&) const = default;
	};
	struct Tally {
		int insetFeet = 0;
		int crossings = 0;
		int ringCrossings = 0;
		int rectangleFeet = 0;
	};
	constexpr std::int64_t	 kStepMm = 113;
	constexpr int			 kRectangleKinds = 100; // rectangle outcomes apart from the wall tool's
	const geometry::Ring	 unmoved = roomAt28Point7Degrees();
	const geometry::Vec2i64	 inside{1034, 2276}; // near the room's middle
	const assets::SnappingConfig snapping = assets::snappingAtScale(defaults(), 96.0F);
	const auto sweep = [&](const RoomPlace& place, Tally& tally) {
		const geometry::Vec2i64&   shift = place.shift;
		std::vector<Outcome>	   outcomes;
		const geometry::Ring	   outline = movedTo(unmoved, place);
		snap_test::SnapWorld	   bare{.frame = frame};
		const FoundationId		   host = bare.addFoundation(outline);
		  const snap_test::WorldSnaps engine(snapping, bare.world, frame);
		  SnapInput				   aids = aidsFor(snap_test::everyAidOn());
		aids.wallFoundation = host;
		const std::vector<Vec2> fromInside{metersFloatOf(inside + shift)};
		for (std::int64_t y = -1'000; y <= 5'552; y += kStepMm) {
			for (std::int64_t x = -2'441; x <= 4'509; x += kStepMm) {
				const Vec2 pointer = pointerAt(shift, {static_cast<double>(x), static_cast<double>(y)});
				const bool outside = geometry::pointInPolygon(nearestMillimeter(pointer), outline) == geometry::PointInPolygon::Outside;
				const SnapResult first = engine.snapWall({}, pointer, aids);
				const SnapResult end = engine.snapWall(fromInside, pointer, aids);
				outcomes.push_back({static_cast<int>(first.kind), committedPoint(first) - shift});
				outcomes.push_back({static_cast<int>(end.kind), committedPoint(end) - shift});
				tally.insetFeet += first.kind == SnapKind::Edge ? 1 : 0;
				tally.crossings += (first.kind == SnapKind::GuideCrossing ? 1 : 0) + (end.kind == SnapKind::GuideCrossing ? 1 : 0);
				tally.ringCrossings += outside && end.kind == SnapKind::Edge ? 1 : 0;
				  const RectangleCornerSnap corner = snapRectangleCorner(
					  foundationSnapShapes(bare.world, frame), snapping, snap_test::everyAidOn(), pointer, std::nullopt, false
				  );
				  outcomes.push_back({static_cast<int>(corner.kind) + kRectangleKinds, corner.placed - shift});
				tally.rectangleFeet += corner.kind == RectangleSnapKind::Edge ? 1 : 0;
			}
		}
		return outcomes;
	};
	Tally					   tally;
	const std::vector<Outcome> here = sweep({}, tally);
	EXPECT_GE(tally.insetFeet, 20);
	EXPECT_GE(tally.crossings, 20);
	EXPECT_GE(tally.ringCrossings, 20);
	EXPECT_GE(tally.rectangleFeet, 20);
	for (const RoomPlace& place : farPlaces()) {
		Tally					   ignored;
		const std::vector<Outcome> there = sweep(place, ignored);
		ASSERT_EQ(there.size(), here.size()) << place.name;
		int			differ = 0;
		std::string shown;
		for (std::size_t index = 0; index < here.size(); ++index) {
			if (there[index] != here[index] && differ++ < 4) {
				shown += "\n  try " + std::to_string(index) + ": kind " + std::to_string(here[index].kind) + " at " + fromRoom(here[index].placed, {}) +
						 ", there kind " + std::to_string(there[index].kind) + " at " + fromRoom(there[index].placed, {});
			}
		}
		constexpr std::int64_t kFineFloatMillimeters = 1'024'000;
		constexpr int		   kOutcomesPerPointer = 3;
		const bool			   isFine = std::max(std::abs(place.shift.x), std::abs(place.shift.y)) < kFineFloatMillimeters;
		EXPECT_LE(differ, isFine ? 0 : kOutcomesPerPointer) << place.name << ", of " << here.size() << shown;
	}
}

// Both sweeps with the room round the planet and far out in a building (farPlaces): nothing is refused, and every try
// comes out as at the first place, its points, measured from the room, to the millimetre. The sweeps at the landing are
// their own tests', above, and the room's flush corners are the landing's.
TEST_F(WallRoomDrawing, PartitionsAndFlushWallsJoinAlikeInEveryFarPlace) {
	// Every room's flush corners, measured from the room, at every thickness: the walls' ends, which the
	// sweeps' points are built from.
	const auto flushCorners = [this](const geometry::Vec2i64& shift) {
		std::vector<geometry::Vec2i64> corners;
		for (const char* thicknessName : {"Light", "Standard", "Heavy"}) {
			preset = thicknessName;
			for (const auto& [unmoved, name] : rotatedRooms()) {
				geometry::Ring outline = unmoved;
				for (geometry::Vec2i64& vertex : outline) {
					vertex = vertex + shift;
				}
				for (std::size_t index = 0; index < outline.size(); ++index) {
					corners.push_back(outerFaceFlushCorner(outline, index, thickness().halfThicknessMm) - shift);
				}
			}
		}
		return corners;
	};
	const std::vector<geometry::Vec2i64> cornersHere = flushCorners({});
	const std::vector<RoomPlace>		 places = farPlaces();
	const RoomPlace&					 first = places.front();
	EXPECT_EQ(flushCorners(first.shift), cornersHere) << first.name;
	const Sweep partitionsFirst = partitionSweep(first);
	EXPECT_EQ(partitionsFirst.refused, 0) << first.name << ", of " << partitionsFirst.tried;
	const Sweep flushFirst = flushWallSweep(first);
	EXPECT_EQ(flushFirst.refused, 0) << first.name << ", of " << flushFirst.tried;
	for (std::size_t index = 1; index < places.size(); ++index) {
		const std::string& place = places[index].name;
		EXPECT_EQ(flushCorners(places[index].shift), cornersHere) << place;
		const Sweep partitions = partitionSweep(places[index]);
		EXPECT_EQ(partitions.refused, 0) << place << ", of " << partitions.tried;
		EXPECT_EQ(partitions.tried, partitionsFirst.tried) << place;
		EXPECT_EQ(partitions.leaningTooNearASide, partitionsFirst.leaningTooNearASide) << place;
		expectSameOutcomes(partitions, partitionsFirst, place);

		const Sweep flush = flushWallSweep(places[index]);
		EXPECT_EQ(flush.refused, 0) << place << ", of " << flush.tried;
		expectSameOutcomes(flush, flushFirst, place);
	}
}

// A walled room at every rotation through 90 degrees in steps of 1.7, and the 4 by 3 m room at 28.7, with a door
// on one long wall and a window on the other: a partition from the middle of one long wall to the middle of the
// other, both ends snapped onto the walls. Once built it makes two rooms, and the door and window stay where
// they were, on a piece of the wall they were on, still valid.
TEST_F(WallRoomDrawing, APartitionAcrossARotatedRoomMakesTwoRoomsAndLeavesItsOpeningsInPlace) {
	const SnapInput aids = aidsFor(snap_test::everyAidOn());
	struct Placed {
		OpeningId id = kInvalidOpening;
		Vec2	  at{};
	};
	const auto where = [](const ConstructionWorld& world, OpeningId id) {
		const Opening*	   opening = world.getOpening(id);
		const WallSegment* wall = world.getSegment(opening->segment);
		const Vec2		   from = geometry::dequantize(world.getVertex(wall->v0)->millimeters);
		const Vec2		   to = geometry::dequantize(world.getVertex(wall->v1)->millimeters);
		return Vec2{from.x + (to.x - from.x) * opening->t, from.y + (to.y - from.y) * opening->t};
	};

	for (const auto& [outline, name] : rotatedRooms()) {
		snap_test::SnapWorld built;
		const FoundationId	 host = built.addFoundation(outline);
		wallTheRoom(built.world, host);
		const std::vector<Vec2> corners = insetCorners(built.world, host);
		const auto				middleOf = [&corners](std::size_t edge) {
			 const Vec2 from = corners[edge];
			 const Vec2 to = corners[(edge + 1) % corners.size()];
			 return Vec2{(from.x + to.x) / 2.0F, (from.y + to.y) / 2.0F};
		};
		const auto wallAlong = [&built](Vec2 point) { return built.world.segmentAt(construction::test::drawing::at(geometry::quantize(point)), 2); };
		std::vector<Placed> openings;
		for (const auto& [edge, type, t] : {std::tuple{std::size_t{0}, "Door", 0.25F}, std::tuple{std::size_t{2}, "Window", 0.75F}}) {
			const SegmentId wall = wallAlong(middleOf(edge));
			ASSERT_NE(wall, kInvalidSegment) << name;
			const OpeningId id = built.world.addOpening(wall, t, type, "Wood", "Regular");
			ASSERT_TRUE(ConstructionValidator(ConstructionRegistry::Get().constraints(), built.world, construction::test::drawing::landingFrame()).validateOpening(wall, t, type, "Wood", "Regular", id).ok())
				<< name << ": " << type;
			openings.push_back({id, where(built.world, id)});
		}

		const SnappingConfig snapping = assets::snappingAtScale(defaults(), 96.0F);
		const snap_test::WorldSnaps engine(snapping, built.world, snap_test::landingFrame());
		const SnapResult start = engine.snapWall({}, middleOf(0), aids);
		const SnapResult end = engine.snapWall({start.point}, middleOf(2), aids);
		ASSERT_EQ(start.kind, SnapKind::WallSegment) << name;
		ASSERT_EQ(end.kind, SnapKind::WallSegment) << name;
		const auto refused = refusal(built.world, {start.point}, end.point, host, true);
		ASSERT_FALSE(refused) << name << ": " << *refused;
		EXPECT_FALSE(notJoinedAt(built.world, nearestMillimeter(start.point), 3)) << name;
		EXPECT_FALSE(notJoinedAt(built.world, nearestMillimeter(end.point), 3)) << name;
		EXPECT_TRUE(wall_host_test::wallsInsideHostsAndOpeningsOnWalls(built.world)) << name;

		const ConstructionValidator validator(ConstructionRegistry::Get().constraints(), built.world, construction::test::drawing::landingFrame());
		for (const Placed& placed : openings) {
			const Opening* opening = built.world.getOpening(placed.id);
			ASSERT_NE(opening, nullptr) << name;
			EXPECT_LT(dist(where(built.world, placed.id), placed.at), 0.001F) << name << ": opening " << placed.id << " moved";
			EXPECT_TRUE(validator.validateOpening(opening->segment, opening->t, opening->type, opening->material, opening->thicknessPreset, opening->id).ok()) << name;
		}

		std::vector<SegmentId> walls;
		for (const WallSegment& wall : built.world.segments()) {
			walls.push_back(wall.id);
		}
		for (const SegmentId wall : walls) {
			built.world.setSegmentState(wall, FoundationState::Built);
		}
		EXPECT_EQ(detectRooms(built.world).size(), 2U) << name;
	}
}

// An axis-aligned edge: a partition ending 1 mm inward of the flush line on x = 102, then the flush wall.
TEST_F(WallRoomDrawing, FlushWallJoinsAPartitionEndingAMillimetreInsideItsLine) {
	snap_test::SnapWorld built;
	const FoundationId	 host = built.addFoundation(geometry::Ring{{0, -2000}, {4000, -2000}, {4000, 2000}, {0, 2000}});
	const std::vector<Vec2> corners = insetCorners(built.world, host);
	ASSERT_EQ(geometry::quantize(corners[3]).x, 102);
	ASSERT_FALSE(refusal(built.world, {geometry::dequantize({1000, -161})}, geometry::dequantize({103, -161}), host, true));
	const auto refused = refusal(built.world, {corners[3]}, corners[0], host, true);
	ASSERT_FALSE(refused) << *refused;
	EXPECT_FALSE(notJoinedAt(built.world, {103, -161}, 3));
}

// Short partitions joined along a wall one after another, at rotations that round points along it off its line, each
// with the pointer nudged up to 10 mm along the wall to where the snap lands farthest to the partition's side of the
// wall as drawn. Two layouts: a wall flush along a walled room's 10 m edge, partitions 1.1 and 1.3 m apart on its inner
// side; and a 9 m wall across the middle of a 10 by 6 m foundation, partitions 0.55 and 0.6 m apart alternating sides,
// so each keeps the clearance from the next on its side and the wall stands between it and the ones either side of it.
// Each end snaps onto the line the wall was drawn as and rests on that line, not on the piece the last split left, so
// however many join it every vertex on the wall stays within the join tolerance of the line between its two ends, every
// piece stays inside the foundation, and a cut on the far side of the foundation takes the wall flush along that edge
// but no piece of the joined wall.
TEST_F(WallRoomDrawing, WallsJoinedAlongAWallStayOnTheLineItWasDrawnAs) {
	struct Layout {
		std::string			name;
		bool				flush;			   // along a walled room's edge, else across the middle of an unwalled foundation
		double				width;			   // the foundation's, in metres; it is 10 m long
		std::vector<double> spacings;		   // metres between partitions
		double				firstAlongMm;	   // the first partition's distance along the wall, and the room kept at its far end
		int					expectedJoined;	   // at both rotations and every spacing
	};
	const SnapInput aids = aidsFor(snap_test::everyAidOn());
	for (const Layout& layout : {Layout{"flush, one side", true, 4.0, {1.1, 1.3}, 1100.0, 2 * (7 + 6)},
								 Layout{"across the middle, both sides", false, 6.0, {0.55, 0.6}, 1000.0, 2 * (13 + 12)}}) {
		double worst = 0.0;
		int	   joined = 0;
		int	   refused = 0;
		for (const double degrees : {28.7, 34.3}) {
			for (const double spacing : layout.spacings) {
				const std::string label = layout.name + ", " + std::to_string(degrees) + " degrees, " + std::to_string(spacing) + " m apart";
				snap_test::SnapWorld built;
				const FoundationId	 host = built.addFoundation(snap_test::rectangle(-30.0, -20.0, degrees, 10.0, layout.width));
				geometry::Vec2i64	 lineStart;
				geometry::Vec2i64	 lineEnd;
				if (layout.flush) {
					wallTheRoom(built.world, host);
					const std::vector<Vec2> corners = insetCorners(built.world, host);
					lineStart = geometry::quantize(corners[0]);
					lineEnd = geometry::quantize(corners[1]);
				} else {
					const double turn = degrees * snap_test::kRadiansPerDegree;
					const auto	 inFrame = [&](double along, double across) {
						  return geometry::Vec2i64{
							  std::llround((-30.0 + along * std::cos(turn) - across * std::sin(turn)) * 1000.0),
							  std::llround((-20.0 + along * std::sin(turn) + across * std::cos(turn)) * 1000.0),
						  };
					};
					lineStart = inFrame(0.5, 3.0);
					lineEnd = inFrame(9.5, 3.0);
					ASSERT_FALSE(refusal(built.world, {geometry::dequantize(lineStart)}, geometry::dequantize(lineEnd), host, true)) << label;
				}
				const double alongX = static_cast<double>(lineEnd.x - lineStart.x);
				const double alongY = static_cast<double>(lineEnd.y - lineStart.y);
				const double lineLength = std::hypot(alongX, alongY);
				const double unitX = alongX / lineLength;
				const double unitY = alongY / lineLength;
				// Signed millimetres from the line between the wall's ends, positive toward the foundation's far edge.
				const auto offLine = [&](const geometry::Vec2i64& point) {
					return (static_cast<double>(point.y - lineStart.y) * unitX - static_cast<double>(point.x - lineStart.x) * unitY);
				};
				const auto onLine = [&](double alongMm, double acrossMm) {
					return Vec2{
						static_cast<float>((static_cast<double>(lineStart.x) + unitX * alongMm - unitY * acrossMm) / 1000.0),
						static_cast<float>((static_cast<double>(lineStart.y) + unitY * alongMm + unitX * acrossMm) / 1000.0)
					};
				};

				int index = 0;
				for (double alongMm = layout.firstAlongMm; alongMm <= lineLength - layout.firstAlongMm; alongMm += spacing * 1000.0, ++index) {
					const double side = layout.flush || index % 2 == 0 ? 1.0 : -1.0;
					// Stubs of slightly different lengths, each landing at its own angle.
					const Vec2		 start = snap_test::placed(onLine(alongMm, side * (600.0 + 7.0 * static_cast<double>(index % 5))));
					const SnappingConfig snapping = assets::snappingAtScale(defaults(), 160.0F);
					const snap_test::WorldSnaps engine(snapping, built.world, snap_test::landingFrame());
					std::optional<Vec2> end;
					double				farthest = -1e9;
					for (int nudge = -10; nudge <= 10; ++nudge) {
						const SnapResult result = engine.snapWall({start}, onLine(alongMm + nudge, 0.0), aids);
						if (result.kind != SnapKind::WallSegment) {
							continue;
						}
						if (const double off = side * offLine(geometry::quantize(result.point)); off > farthest) {
							farthest = off;
							end = result.point;
						}
					}
					if (!end) {
						if (refused++ < 8) {
							ADD_FAILURE() << label << ": partition " << index << " never snapped onto the wall";
						}
						continue;
					}
					if (const auto why = refusal(built.world, {start}, *end, host, true)) {
						if (refused++ < 8) {
							ADD_FAILURE() << label << ": partition " << index << " to (" << end->x << ", " << end->y << ") " << *why;
						}
						continue;
					}
					++joined;
				}

				std::size_t pieces = 0;
				for (const WallSegment& wall : built.world.segments()) {
					if (wall.lineStart != lineStart || wall.lineEnd != lineEnd) {
						continue;
					}
					++pieces;
					for (const VertexId vertex : {wall.v0, wall.v1}) {
						const double off = std::abs(offLine(built.world.getVertex(vertex)->millimeters));
						worst = std::max(worst, off);
						EXPECT_LE(off, std::sqrt(2.0)) << label;
					}
				}
				EXPECT_EQ(pieces, static_cast<std::size_t>(index) + 1) << label;
				EXPECT_TRUE(wall_host_test::wallsInsideHostsAndOpeningsOnWalls(built.world)) << label;

				// A wall flush along the far edge (the walled room has one), then a 3 by 1.5 m notch cut from the middle
				// of that edge.
				if (!layout.flush) {
					const std::vector<Vec2> corners = insetCorners(built.world, host);
					ASSERT_FALSE(refusal(built.world, {corners[2]}, corners[3], host, true)) << label << ": the far wall";
				}
				const geometry::Ring&	ring = built.world.get(host)->ringMillimeters;
				const geometry::Vec2i64 farStart = ring[2];
				const geometry::Vec2i64 farEnd = ring[3];
				const double			farX = static_cast<double>(farEnd.x - farStart.x);
				const double			farY = static_cast<double>(farEnd.y - farStart.y);
				const double			farLength = std::hypot(farX, farY);
				const auto				onFarEdge = [&](double alongMm, double inwardMm) {
					 const double x = static_cast<double>(farStart.x) + farX / farLength * (farLength / 2.0 + alongMm) - farY / farLength * inwardMm;
					 const double y = static_cast<double>(farStart.y) + farY / farLength * (farLength / 2.0 + alongMm) + farX / farLength * inwardMm;
					 return geometry::Vec2i64{std::llround(x), std::llround(y)};
				};
				const FoundationModifyResult cut = ConstructionValidator(ConstructionRegistry::Get().constraints(), built.world, construction::test::drawing::landingFrame())
													   .validateModify(
														   host,
														   {onFarEdge(-1500.0, 0.0), onFarEdge(-1500.0, 1500.0), onFarEdge(1500.0, 1500.0), onFarEdge(1500.0, 0.0)},
														   true,
														   nullptr
													   );
				ASSERT_TRUE(cut.ok()) << label << ": code " << static_cast<int>(cut.validation.code);
				EXPECT_FALSE(cut.takenWalls.empty()) << label << ": the cut takes the far wall";
				for (const SegmentId taken : cut.takenWalls) {
					const WallSegment* wall = built.world.getSegment(taken);
					EXPECT_FALSE(wall->lineStart == lineStart && wall->lineEnd == lineEnd) << label << ": the cut takes a piece of the joined wall";
				}
			}
		}
		EXPECT_EQ(refused, 0) << layout.name << ": of " << joined + refused;
		EXPECT_EQ(joined, layout.expectedJoined) << layout.name;
		EXPECT_LE(worst, std::sqrt(2.0)) << layout.name;
	}
}


// --- Opening snapping ------------------------------------------------------

namespace {

	// A 20x20 m foundation plus one BUILT wall (2,6)->(2+len,6), Wood/Standard.
	// Returns the segment id, promoted to Built.
	SegmentId buildBuiltWall(ConstructionWorld& world, float lengthMeters) {
		std::vector<Vec2> sq = {{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}};
		auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
		EXPECT_TRUE(f.ok());
		auto seg = world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(2.0F + lengthMeters, 6.0F), "Wood", "Standard", f.id, world.version());
		EXPECT_TRUE(seg.ok());
		EXPECT_TRUE(world.setSegmentState(seg.id, FoundationState::Built));
		return seg.id;
	}

} // namespace

TEST(SnapEngine, OpeningSnapsToNearestBuiltWall) {
	SnappingConfig	  cfg = defaults(); // edgeSnapRadius 0.3 m
	ConstructionWorld world;
	SegmentId		  seg = buildBuiltWall(world, 8.0F); // (2,6)->(10,6)

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor 0.2 m off the wall at x=6 (midpoint), within edge radius. A 0.9 m door.
	auto r = engine.snapOpening({6.0F, 6.2F}, 0.9F);
	ASSERT_TRUE(r.valid);
	EXPECT_EQ(r.segment, seg);
	// Snapped point is the centerline point at t; cursor at x=6 -> t at (6-2)/8 = 0.5.
	EXPECT_NEAR(r.t, 0.5F, 1e-3F);
	EXPECT_NEAR(r.point.x, 6.0F, 1e-3F);
	EXPECT_NEAR(r.point.y, 6.0F, 1e-3F);
}

TEST(SnapEngine, OpeningFarFromAnyWallInvalid) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	buildBuiltWall(world, 8.0F); // wall at y=6

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor 2 m off the wall, far outside the 0.3 m edge radius.
	auto r = engine.snapOpening({6.0F, 8.0F}, 0.9F);
	EXPECT_FALSE(r.valid);
}

TEST(SnapEngine, OpeningTClampedAwayFromEnds) {
	SnappingConfig	  cfg = defaults(); // openingMargin 0.3 m (struct default)
	ConstructionWorld world;
	SegmentId		  seg = buildBuiltWall(world, 6.0F); // (2,6)->(8,6)

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor right at the v0 end (x=2). Raw projection t=0, but the clamp must push
	// it inward so a 0.9 m door (half 0.45) honors the 0.3 m end margin:
	// minimum t = (0.45 + 0.3) / 6 = 0.125.
	auto r = engine.snapOpening({2.0F, 6.1F}, 0.9F);
	ASSERT_TRUE(r.valid);
	EXPECT_EQ(r.segment, seg);
	EXPECT_NEAR(r.t, 0.125F, 1e-3F);
	// Snapped point is the centerline at the clamped t, not at the raw end.
	EXPECT_NEAR(r.point.x, 2.0F + 0.125F * 6.0F, 1e-2F);
}

TEST(SnapEngine, OpeningSnapsToBlueprintWall) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	// A wall left in the default Blueprint state (NOT promoted to Built).
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}};
	auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
	ASSERT_TRUE(f.ok());
	auto seg = world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(10.0F, 6.0F), "Wood", "Standard", f.id, world.version());
	ASSERT_TRUE(seg.ok());

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	auto r = engine.snapOpening({6.0F, 6.1F}, 0.9F);
	ASSERT_TRUE(r.valid);
	EXPECT_EQ(r.segment, seg.id);
	EXPECT_NEAR(r.t, 0.5F, 1e-3F);
}

TEST(SnapEngine, OpeningSkipsWallTooShortForOpening) {
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	// A 1.0 m built wall cannot host a 0.9 m door + 2*0.3 m margins (needs 1.5 m).
	buildBuiltWall(world, 1.0F);

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor on it: no valid placement exists, so snap is invalid.
	auto r = engine.snapOpening({2.5F, 6.1F}, 0.9F);
	EXPECT_FALSE(r.valid);
}

// The snap clamps to the range the validator accepts, at corners of any angle and
// thickness, a T-junction, and a free end (WOR-864). Sliding the cursor along a
// wall, every snapped spot passes validateOpening and keeps the door's edges the
// margin clear of the band ends the renderer draws (resolveWallBands); near the
// corner it stops exactly there, and a hair closer the validator refuses.
class OpeningSnapAtCorners : public ::testing::Test {
  protected:
	void SetUp() override {
		ConstructionRegistry::Get().clear();
		const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
		ASSERT_TRUE(ConstructionRegistry::Get().load(folder.string()));
	}
	void TearDown() override { ConstructionRegistry::Get().clear(); }

	// The trims (meters) at `segment`'s v0 and v1 as the renderer resolves every wall.
	static std::pair<double, double> drawnTrims(const ConstructionWorld& world, SegmentId segment) {
		std::vector<geometry::WallSegment> walls;
		std::size_t						   target = 0;
		for (const WallSegment& s : world.segments()) {
			const auto* preset = ConstructionRegistry::Get().getThicknessPreset(s.material, s.thicknessPreset);
			if (s.id == segment) {
				target = walls.size();
			}
			walls.push_back({world.getVertex(s.v0)->millimeters, world.getVertex(s.v1)->millimeters, preset->halfThicknessMm});
		}
		const geometry::WallBands bands = geometry::resolveWallBands(walls, geometry::kDefaultMiterLimit);
		return {static_cast<double>(bands.trimAtA[target]) / 1000.0, static_cast<double>(bands.trimAtB[target]) / 1000.0};
	}

	// Slide a door along `segment`, a built wall from (x0,y) to (x0+length,y), its v0
	// at x0, with the cursor 0.1 m below it.
	static void expectSnapMatchesValidator(
		const ConstructionWorld& world,
		SegmentId				 segment,
		float					 x0,
		float					 y,
		float					 length,
		const std::string&		 label
	) {
		const auto&	 cfg = ConstructionRegistry::Get();
		const double margin = static_cast<double>(cfg.constraints().openingMarginMeters);
		const double half = 0.45;
		const auto [trimV0, trimV1] = drawnTrims(world, segment);
		snap_test::WorldSnaps engine(cfg.snapping(), world, snap_test::landingFrame());
		ConstructionValidator validator(cfg.constraints(), world, construction::test::drawing::landingFrame());

		for (float along = 0.05F; along < length - 0.04F; along += 0.05F) {
			const OpeningSnap snap = engine.snapOpening({x0 + along, y - 0.1F}, 0.9F);
			ASSERT_TRUE(snap.valid) << label << " at " << along;
			ASSERT_EQ(snap.segment, segment) << label << " at " << along;
			EXPECT_TRUE(validator.validateOpening(segment, snap.t, "Door", "Wood", "Regular").ok()) << label << " at " << along;
			const double centre = static_cast<double>(snap.t) * static_cast<double>(length);
			EXPECT_GE(centre - half - trimV0, margin - 1e-4) << label << " at " << along;
			EXPECT_GE(static_cast<double>(length) - centre - half - trimV1, margin - 1e-4) << label << " at " << along;
		}

		const OpeningSnap nearest = engine.snapOpening({x0 + 0.05F, y - 0.1F}, 0.9F);
		ASSERT_TRUE(nearest.valid) << label;
		EXPECT_NEAR(static_cast<double>(nearest.t) * static_cast<double>(length) - half - trimV0, margin, 2e-3) << label;
		const float closer = nearest.t - 0.005F / length;
		EXPECT_EQ(validator.validateOpening(segment, closer, "Door", "Wood", "Regular").code, ValidationCode::OpeningMarginTooSmall) << label;
	}

	static FoundationId host(ConstructionWorld& world) {
		std::vector<Vec2> sq = {{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}};
		auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
		EXPECT_TRUE(f.ok());
		return f.id;
	}
};

TEST_F(OpeningSnapAtCorners, SnapStopsWhereTheValidatorStops) {
	const std::vector<std::pair<std::string, std::string>> thicknesses = {
		{"Light", "Light"}, {"Standard", "Standard"}, {"Heavy", "Heavy"}, {"Heavy", "Light"}, {"Light", "Heavy"}
	};
	for (const float degrees : {30.0F, 35.0F, 45.0F, 60.0F, 90.0F, 135.0F}) {
		for (const auto& [thickness, otherThickness] : thicknesses) {
			ConstructionWorld  world;
			const FoundationId f = host(world);
			const float		   radians = degrees * std::numbers::pi_v<float> / 180.0F;
			auto			   seg = world.commitSegment(construction::test::drawing::landingFrame(), mm(4.0F, 4.0F), mm(8.0F, 4.0F), "Wood", thickness, f, world.version());
			auto			   other = world.commitSegment(
				  construction::test::drawing::landingFrame(),
				  mm(4.0F, 4.0F),
				  mm(4.0F + 4.0F * std::cos(radians), 4.0F + 4.0F * std::sin(radians)),
				  "Wood",
				  otherThickness,
				  f,
				  world.version()
			  );
			ASSERT_TRUE(seg.ok());
			ASSERT_TRUE(other.ok());
			ASSERT_TRUE(world.setSegmentState(seg.id, FoundationState::Built));
			ASSERT_TRUE(world.setSegmentState(other.id, FoundationState::Built));
			expectSnapMatchesValidator(
				world, seg.id, 4.0F, 4.0F, 4.0F, std::to_string(static_cast<int>(degrees)) + " deg " + thickness + "/" + otherThickness
			);
		}
	}
}

TEST_F(OpeningSnapAtCorners, FreeEndAndStraightJoinSnapMarginPlusHalfWidthFromTheVertex) {
	ConstructionWorld  world;
	const FoundationId f = host(world);
	auto			   first = world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(6.0F, 6.0F), "Wood", "Standard", f, world.version());
	auto			   second = world.commitSegment(construction::test::drawing::landingFrame(), mm(6.0F, 6.0F), mm(10.0F, 6.0F), "Wood", "Standard", f, world.version());
	ASSERT_TRUE(first.ok());
	ASSERT_TRUE(second.ok());
	ASSERT_TRUE(world.setSegmentState(first.id, FoundationState::Built));
	ASSERT_TRUE(world.setSegmentState(second.id, FoundationState::Built));

	const snap_test::WorldSnaps engine(ConstructionRegistry::Get().snapping(), world, snap_test::landingFrame());
	// Cursor at each wall's ends: the free end at x=2, the join at x=6 (either wall), the free end at x=10.
	const auto nearestCentre = [&](Vec2 cursor, SegmentId segment) {
		const OpeningSnap snap = engine.snapOpening(cursor, 0.9F);
		EXPECT_TRUE(snap.valid);
		EXPECT_EQ(snap.segment, segment);
		return static_cast<double>(snap.t) * 4.0;
	};
	EXPECT_NEAR(nearestCentre({2.0F, 6.1F}, first.id), 0.75, 1e-3);
	EXPECT_NEAR(nearestCentre({5.9F, 6.1F}, first.id), 4.0 - 0.75, 1e-3);
	EXPECT_NEAR(nearestCentre({6.1F, 6.1F}, second.id), 0.75, 1e-3);
	EXPECT_NEAR(nearestCentre({10.0F, 6.1F}, second.id), 4.0 - 0.75, 1e-3);
}

TEST_F(OpeningSnapAtCorners, SnapStopsWhereTheValidatorStopsAtATJunction) {
	ConstructionWorld  world;
	const FoundationId f = host(world);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(4.0F, 4.0F), mm(12.0F, 4.0F), "Wood", "Light", f, world.version()).ok());
	// A Heavy stem splits the Light wall at (8,4); the half ending there is the one under test.
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(8.0F, 4.0F), mm(8.0F, 8.0F), "Wood", "Heavy", f, world.version()).ok());
	SegmentId through = kInvalidSegment;
	for (const WallSegment& s : world.segments()) {
		ASSERT_TRUE(world.setSegmentState(s.id, FoundationState::Built));
		if (world.getVertex(s.v0)->millimeters == mm(8.0F, 4.0F) && world.getVertex(s.v1)->millimeters == mm(12.0F, 4.0F)) {
			through = s.id;
		}
	}
	ASSERT_NE(through, kInvalidSegment);
	ASSERT_GT(drawnTrims(world, through).first, 0.0);
	expectSnapMatchesValidator(world, through, 8.0F, 4.0F, 4.0F, "T-junction");
}

// A wall joined to a piece too short for its corner (placed without the validator, or left by a removal) takes a door
// as any other does: clear of the join as it is drawn (WOR-1544).
TEST_F(OpeningSnapAtCorners, AWallJoinedToAPieceTooShortForItsCornerTakesADoorClearOfTheJoin) {
	ConstructionWorld  world;
	const FoundationId f = host(world);
	const auto		   joined = world.commitSegment(construction::test::drawing::landingFrame(), mm(4.0F, 4.0F), mm(8.0F, 4.0F), "Wood", "Heavy", f, world.version());
	ASSERT_TRUE(joined.ok());
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(8.0F, 4.0F), mm(7.8F, 4.2F), "Wood", "Heavy", f, world.version()).ok());
	const auto&					cfg = ConstructionRegistry::Get();
	const snap_test::WorldSnaps engine(cfg.snapping(), world, snap_test::landingFrame());
	const ConstructionValidator validator(cfg.constraints(), world, construction::test::drawing::landingFrame());

	const OpeningSnap clear = engine.snapOpening({5.0F, 3.95F}, 0.9F);
	ASSERT_TRUE(clear.valid);
	EXPECT_EQ(clear.segment, joined.id);
	EXPECT_NEAR(clear.t, 0.25F, 1e-3F);
	EXPECT_TRUE(validator.validateOpening(clear.segment, clear.t, "Door", "Wood", "Regular").ok());

	const OpeningSnap atTheJoin = engine.snapOpening({7.95F, 3.95F}, 0.9F);
	ASSERT_TRUE(atTheJoin.valid);
	EXPECT_EQ(atTheJoin.segment, joined.id);
	EXPECT_GT(drawnTrims(world, joined.id).second, 0.0);
	EXPECT_LT(atTheJoin.t * 4.0F + 0.45F, 4.0F - drawnTrims(world, joined.id).second);
	EXPECT_TRUE(validator.validateOpening(atTheJoin.segment, atTheJoin.t, "Door", "Wood", "Regular").ok());
}

TEST(SnapEngine, FoundationSnapUnaffectedByWalls) {
	// A committed wall must not change foundation snap(): snap() ignores walls.
	SnappingConfig	  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = kInvalidFoundation;
	buildHostAndWall(world, host);

	snap_test::WorldSnaps engine(cfg, world, snap_test::landingFrame());
	// Cursor right on the wall endpoint (8,2). snap() (foundation) must NOT report a
	// wall kind; the nearest foundation feature is the bottom edge, ~2 m away and
	// outside edge radius, so it falls through to angle/none, never WallEndpoint.
	auto r = engine.snap({}, {8.0F, 2.0F}, input(/*freeform=*/false));
	EXPECT_NE(r.kind, SnapKind::WallEndpoint);
	EXPECT_NE(r.kind, SnapKind::WallSegment);
}
