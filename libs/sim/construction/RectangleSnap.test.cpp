#include "RectangleSnap.h"

#include "ConstructionWorld.h"
#include "SnapTestFixtures.h"
#include "DrawingAids.h"

#include <assets/ConstructionRegistry.h>

#include <gtest/gtest.h>
#include <optional>
#include <vector>

using namespace construction;
using assets::SnappingConfig;
using ::cedar::Vec2;

namespace {

	constexpr float kTolerance = 1e-5F;

	void addFoundation(ConstructionWorld& world, const std::vector<Vec2>& ring) {
		ASSERT_TRUE(world.commitFoundation(ring, "Wood").ok());
	}

	// The oracle's single 4 x 3 building.
	ConstructionWorld shackWorld() {
		ConstructionWorld world;
		addFoundation(world, {{0.0F, 0.0F}, {4.0F, 0.0F}, {4.0F, 3.0F}, {0.0F, 3.0F}});
		return world;
	}

	RectangleCornerSnap snapCorner(
		const ConstructionWorld& world,
		Vec2					 cursor,
		std::optional<Vec2>		 firstCorner = std::nullopt,
		bool					 roundLengths = true,
		bool					 freeform = false
	) {
		const SnappingConfig snapping;
		DrawingAids			 aids;
		aids.roundLengths = roundLengths;
		return snapRectangleCorner(world, snap_test::landingFrame(), snapping, aids, cursor, firstCorner, freeform);
	}

} // namespace

// The first corner goes where the pointer is, and with Round lengths on the second
// corner's sides round to 0.1 m from the first corner, either way from it.
TEST(RectangleSnap, TheCornersGoWhereThePointerIsWithTheSidesRoundedFromTheFirst) {
	const ConstructionWorld	  world = shackWorld();
	const RectangleCornerSnap first = snapCorner(world, {6.37F, 0.83F});
	EXPECT_EQ(first.kind, RectangleSnapKind::None);
	EXPECT_FLOAT_EQ(first.point.x, 6.37F);
	EXPECT_FLOAT_EQ(first.point.y, 0.83F);

	const RectangleCornerSnap second = snapCorner(world, {10.33F, 3.81F}, first.point);
	EXPECT_EQ(second.kind, RectangleSnapKind::Rounded);
	EXPECT_NEAR(second.point.x, 10.37F, kTolerance);
	EXPECT_NEAR(second.point.y, 3.83F, kTolerance);
	const auto shape = rectangleFromCorners(snap_test::landingFrame(), first.point, second.point);
	ASSERT_TRUE(shape.has_value());
	EXPECT_EQ(shape->label, "4 m x 3 m");

	const RectangleCornerSnap backward = snapCorner(world, {2.41F, -2.14F}, first.point);
	EXPECT_EQ(backward.kind, RectangleSnapKind::Rounded);
	EXPECT_NEAR(backward.point.x, 2.37F, kTolerance);
	EXPECT_NEAR(backward.point.y, -2.17F, kTolerance);

	const RectangleCornerSnap unrounded = snapCorner(world, {10.33F, 3.81F}, first.point, /*roundLengths=*/false);
	EXPECT_EQ(unrounded.kind, RectangleSnapKind::None);
	EXPECT_FLOAT_EQ(unrounded.point.x, 10.33F);
	EXPECT_FLOAT_EQ(unrounded.point.y, 3.81F);
}

// Existing corners and edges catch either corner, through the freeform tool's queries and radii,
// before any rounding; the edge's point is the foot, not rounded along the edge.
TEST(RectangleSnap, BothCornersTakeAnExistingCornerOrEdgeBeforeRounding) {
	const ConstructionWorld world = shackWorld();
	const SnappingConfig	snapping;
	for (const std::optional<Vec2> firstCorner : {std::optional<Vec2>{}, std::optional<Vec2>{Vec2{8.37F, 7.11F}}}) {
		SCOPED_TRACE(firstCorner ? "the second corner" : "the first corner");
		const RectangleCornerSnap corner = snapCorner(world, {4.2F, 0.25F}, firstCorner);
		EXPECT_EQ(corner.kind, RectangleSnapKind::Vertex);
		EXPECT_FLOAT_EQ(corner.point.x, 4.0F);
		EXPECT_FLOAT_EQ(corner.point.y, 0.0F);

		const RectangleCornerSnap edge = snapCorner(world, {2.43F, 3.2F}, firstCorner);
		EXPECT_EQ(edge.kind, RectangleSnapKind::Edge);
		EXPECT_NEAR(edge.point.x, 2.43F, kTolerance);
		EXPECT_NEAR(edge.point.y, 3.0F, kTolerance);

		// Just past the freeform radii, nothing catches.
		const RectangleCornerSnap pastCorner =
			snapCorner(world, {4.0F + snapping.vertexSnapRadiusMeters + 0.05F, -0.35F}, firstCorner, false);
		EXPECT_EQ(pastCorner.kind, RectangleSnapKind::None);
		const RectangleCornerSnap pastEdge = snapCorner(world, {2.0F, 3.0F + snapping.edgeSnapRadiusMeters + 0.05F}, firstCorner, false);
		EXPECT_EQ(pastEdge.kind, RectangleSnapKind::None);
	}
}

// Alt places the raw pointer, an existing corner and the rounding with it.
TEST(RectangleSnap, AltPlacesTheRawPointer) {
	const ConstructionWorld	  world = shackWorld();
	const RectangleCornerSnap raw = snapCorner(world, {4.2F, 0.25F}, Vec2{8.37F, 7.11F}, true, /*freeform=*/true);
	EXPECT_EQ(raw.kind, RectangleSnapKind::None);
	EXPECT_FLOAT_EQ(raw.point.x, 4.2F);
	EXPECT_FLOAT_EQ(raw.point.y, 0.25F);
}

TEST(RectangleSnap, RectangleEdgeOnDiagonalKeepsFoot) {
	ConstructionWorld world;
	addFoundation(world, {{-6.0F, 0.0F}, {-4.0F, 2.0F}, {-6.0F, 4.0F}, {-8.0F, 2.0F}});
	// Edge (-6, 0) to (-4, 2), the line y = x + 6 reversed: x - y = -6 on it. The cursor
	// sits 0.2 m off the edge's middle, so the foot is (-5, 1) and nothing rounds.
	const RectangleCornerSnap hit = snapCorner(world, {-4.8586F, 0.8586F});
	EXPECT_EQ(hit.kind, RectangleSnapKind::Edge);
	EXPECT_NEAR(hit.point.y - hit.point.x, 6.0F, 1e-4F);
}

TEST(RectangleSnap, RectangleFromCornersOrdersTheRing) {
	const auto shape = rectangleFromCorners(snap_test::landingFrame(), {10.0F, 4.0F}, {6.0F, 1.0F});
	ASSERT_TRUE(shape.has_value());
	const geometry::Ring expected = {{6000, 1000}, {10000, 1000}, {10000, 4000}, {6000, 4000}};
	EXPECT_EQ(shape->ring, expected);
}

TEST(RectangleSnap, RectangleLabelTrimsTrailingZeros) {
	const auto fractional = rectangleFromCorners(snap_test::landingFrame(), {0.0F, 0.0F}, {3.5F, 0.125F});
	ASSERT_TRUE(fractional.has_value());
	EXPECT_EQ(fractional->label, "3.5 m x 0.125 m");
	// 4.0625 is exactly between two millimetres: it rounds up, as the prototype's toFixed does.
	const auto halfway = rectangleFromCorners(snap_test::landingFrame(), {0.0F, 0.0F}, {4.0625F, 2.0F});
	ASSERT_TRUE(halfway.has_value());
	EXPECT_EQ(halfway->label, "4.063 m x 2 m");
}

TEST(RectangleSnap, RectangleDegenerateReturnsNothing) {
	EXPECT_FALSE(rectangleFromCorners(snap_test::landingFrame(), {2.0F, 2.0F}, {2.0F, 5.0F}).has_value());
	EXPECT_FALSE(rectangleFromCorners(snap_test::landingFrame(), {2.0F, 2.0F}, {7.0F, 2.0F}).has_value());
	EXPECT_FALSE(rectangleFromCorners(snap_test::landingFrame(), {2.0F, 2.0F}, {2.0F, 2.0F}).has_value());
	EXPECT_FALSE(rectangleFromCorners(snap_test::landingFrame(), {2.0F, 2.0F}, {2.0005F, 5.0F}).has_value());
	EXPECT_TRUE(rectangleFromCorners(snap_test::landingFrame(), {2.0F, 2.0F}, {2.01F, 5.0F}).has_value());
}

TEST(RectangleSnap, RectangleMinimumSideIsLongerThanOneMillimetre) {
	// A side must be longer than 1 mm. 1 mm itself has no exact float, so the test brackets
	// it: 1.01 mm is accepted, 0.99 mm is not. Corners sit near zero where float is fine.
	EXPECT_TRUE(rectangleFromCorners(snap_test::landingFrame(), {0.0F, 0.0F}, {0.00101F, 5.0F}).has_value());
	EXPECT_TRUE(rectangleFromCorners(snap_test::landingFrame(), {0.0F, 0.0F}, {5.0F, 0.00101F}).has_value());
	EXPECT_FALSE(rectangleFromCorners(snap_test::landingFrame(), {0.0F, 0.0F}, {0.00099F, 5.0F}).has_value());
	EXPECT_FALSE(rectangleFromCorners(snap_test::landingFrame(), {0.0F, 0.0F}, {5.0F, 0.00099F}).has_value());
}

TEST(RectangleSnap, RectangleCornerTieKeepsTheLastOfEqualDistances) {
	// Two corners are 0.25 m from the cursor; the shared query keeps the last, the same
	// rule the freeform tool uses. (The prototype keeps the first: (4, 3).)
	ConstructionWorld world;
	addFoundation(world, {{0.0F, 0.0F}, {4.0F, 0.0F}, {4.0F, 3.0F}, {0.0F, 3.0F}});
	addFoundation(world, {{4.0F, 3.5F}, {8.0F, 3.5F}, {8.0F, 6.0F}, {4.0F, 6.0F}});
	const RectangleCornerSnap snapped = snapCorner(world, {4.0F, 3.25F});
	EXPECT_EQ(snapped.kind, RectangleSnapKind::Vertex);
	EXPECT_NEAR(snapped.point.x, 4.0F, kTolerance);
	EXPECT_NEAR(snapped.point.y, 3.5F, kTolerance);
}

TEST(RectangleSnap, RectangleEdgeTieKeepsTheLastOfEqualDistances) {
	// Two edges are 0.25 m from the cursor (the tie is on edges, away from every corner).
	ConstructionWorld world;
	addFoundation(world, {{0.0F, 0.0F}, {4.0F, 0.0F}, {4.0F, 3.0F}, {0.0F, 3.0F}});
	addFoundation(world, {{0.0F, 3.5F}, {4.0F, 3.5F}, {4.0F, 6.0F}, {0.0F, 6.0F}});
	const RectangleCornerSnap snapped = snapCorner(world, {2.0F, 3.25F});
	EXPECT_EQ(snapped.kind, RectangleSnapKind::Edge);
	EXPECT_NEAR(snapped.point.x, 2.0F, kTolerance);
	EXPECT_NEAR(snapped.point.y, 3.5F, kTolerance);
}
