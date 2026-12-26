#include "Region.h"

#include <cmath>
#include <cstdint>
#include <vector>
#include <gtest/gtest.h>

using namespace geometry;

namespace {

	Ring square(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
		return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
	}

	Ring clockwiseSquare(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
		return {{x0, y0}, {x0, y1}, {x1, y1}, {x1, y0}};
	}

	// 9 by 9 m round a 3 by 3 m hole in the middle.
	const RegionPolygon kFrame{square(0, 0, 9000, 9000), {clockwiseSquare(3000, 3000, 6000, 6000)}};

	Vec2i64 roundMm(Vec2d p) {
		return {std::llround(p.x), std::llround(p.y)};
	}

} // namespace

TEST(InteriorPoint, InsideAUWhoseCentroidIsInTheNotch) {
	// 9x9 m U open at the top: 3 m base, two 3 m arms, 3 m wide notch.
	const Ring u = {{0, 0}, {9000, 0}, {9000, 9000}, {6000, 9000}, {6000, 3000}, {3000, 3000}, {3000, 9000}, {0, 9000}};
	// Area centroid (4.5 m, ~4.07 m) sits in the notch.
	EXPECT_EQ(pointInPolygon(Vec2i64{4500, 4071}, u), PointInPolygon::Outside);
	const Vec2d p = interiorPoint(u);
	EXPECT_EQ(pointInPolygon(roundMm(p), u), PointInPolygon::Inside);
}

TEST(InteriorPoint, InsideConvexRingsOfEitherWinding) {
	EXPECT_EQ(pointInPolygon(roundMm(interiorPoint(square(0, 0, 1000, 1000))), square(0, 0, 1000, 1000)), PointInPolygon::Inside);
	EXPECT_EQ(pointInPolygon(roundMm(interiorPoint(clockwiseSquare(0, 0, 1000, 1000))), clockwiseSquare(0, 0, 1000, 1000)), PointInPolygon::Inside);
	const Ring thin = {{0, 0}, {5000, 0}, {5000, 4}, {0, 4}};
	EXPECT_EQ(pointInPolygon(roundMm(interiorPoint(thin)), thin), PointInPolygon::Inside);
}

TEST(InteriorPoint, NeverInAHole) {
	EXPECT_EQ(pointInRegion({4500, 4500}, kFrame), PointInPolygon::Outside) << "the centroid is in the hole";
	EXPECT_EQ(pointInRegion(roundMm(interiorPoint(kFrame)), kFrame), PointInPolygon::Inside);
}

TEST(RegionRings, WalksTheOuterRingThenTheHoles) {
	const RegionRings	view = kFrame;
	std::vector<Ring> walked(view.begin(), view.end());
	EXPECT_EQ(walked, (std::vector<Ring>{kFrame.outer, kFrame.holes[0]}));
	EXPECT_EQ(&view[1], &kFrame.holes[0]);
	EXPECT_EQ(view.copy(), kFrame);
	EXPECT_EQ(RegionRings(kFrame.outer).size(), 1U);
}

TEST(PointInRegion, AHoleIsOutsideAndItsOutlineIsTheBoundary) {
	EXPECT_EQ(pointInRegion({1500, 4500}, kFrame), PointInPolygon::Inside);
	EXPECT_EQ(pointInRegion({3000, 4500}, kFrame), PointInPolygon::OnBoundary);
	EXPECT_EQ(pointInRegion({3001, 4500}, kFrame), PointInPolygon::Outside);
	EXPECT_EQ(pointInRegion({0, 4500}, kFrame), PointInPolygon::OnBoundary);
	EXPECT_EQ(pointInRegion({-1, 4500}, kFrame), PointInPolygon::Outside);
}

TEST(RegionArea, LeavesTheHolesOut) {
	EXPECT_DOUBLE_EQ(regionAreaSquareMeters(kFrame), 72.0);
}

TEST(RegionsTouch, AFloorInACourtyardTouchesItsEdge) {
	EXPECT_TRUE(regionsTouch(kFrame, square(3000, 3500, 4000, 4500), 2));
	EXPECT_TRUE(regionsTouch(square(3000, 3500, 4000, 4500), kFrame, 2));
	EXPECT_FALSE(regionsTouch(kFrame, square(4000, 4000, 5000, 5000), 2));
	EXPECT_TRUE(vertexTouchesRegion({3002, 4500}, kFrame, 2));
	EXPECT_FALSE(vertexTouchesRegion({3003, 4500}, kFrame, 2));
}
