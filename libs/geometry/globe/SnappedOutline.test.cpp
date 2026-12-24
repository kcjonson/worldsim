#include "SnappedOutline.h"
#include "Cutting.h"
#include "PlaceSamples.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

// An outline is asked about along lines drawn to a far-off axis. Here one of its sides points exactly at that axis: (-3, 8,
// 1), the one furthest from this ground, lies on the plane 3x + y + z = 0 with both ends of the side.
TEST(GlobeSnappedOutline, SideInLineWithTheAxis) {
	const std::int64_t radius = kEarthRadiusMillimeters;
	const Planet	   planet(radius);
	const auto		   onPlane = [radius](std::int64_t x) {
		return Place{x, -radius - 3 * x, radius};
	};
	const Place start = onPlane(-radius / 4);
	const Place end = onPlane(-radius / 4 + 5'000);
	const Place left = placeToward(planet, directionOf(start) + glm::i64vec3{9'000, 2'000, 0});
	const Place right = placeToward(planet, directionOf(start) - glm::i64vec3{9'000, 2'000, 0});
	ASSERT_EQ(sideOf(start, end, Place{-3, 8, 1}), Side::On);
	ASSERT_EQ(sideOf(start, end, left), Side::Left);
	ASSERT_EQ(sideOf(start, end, right), Side::Right);
	const std::vector<Place> leftCorners{start, end, left};
	const std::vector<Place> rightCorners{start, end, right};
	const SnappedOutline	 onLeft(planet, leftCorners);
	const SnappedOutline	 onRight(planet, rightCorners);
	for (const bool forward : {true, false}) {
		const Place& from = forward ? start : end;
		const Place& to = forward ? end : start;
		const Side	 leftSide = forward ? Side::Left : Side::Right;
		const Side	 rightSide = forward ? Side::Right : Side::Left;
		EXPECT_TRUE(onLeft.holdsBeside(leftCorners, from, to, leftSide));
		EXPECT_FALSE(onLeft.holdsBeside(leftCorners, from, to, rightSide));
		EXPECT_FALSE(onRight.holdsBeside(rightCorners, from, to, leftSide));
		EXPECT_TRUE(onRight.holdsBeside(rightCorners, from, to, rightSide));
	}
}

// The middle of a triangle can be exactly on a side, or on a corner, and an outline says so.
TEST(GlobeSnappedOutline, MiddleOnTheOutline) {
	const Planet planet(kEarthRadiusMillimeters);
	const auto	 at = [](std::int64_t y, std::int64_t z) {
		  return Place{kEarthRadiusMillimeters, y, z};
	};
	const std::vector<Place> corners{at(0, 0), at(6'000, 0), at(6'000, 6'000), at(0, 6'000)};
	const SnappedOutline	 outline(planet, corners);
	const auto				 middle = [&](std::int64_t y, std::int64_t z) {
		  return outline.middleOf(corners, at(y - 300, z - 300), at(y + 300, z), at(y, z + 300));
	};
	EXPECT_TRUE(middle(3'000, 0).on);
	EXPECT_TRUE(middle(6'000, 6'000).on);
	EXPECT_TRUE(middle(0, 0).on);
	EXPECT_FALSE(middle(3'000, 1).on);
	EXPECT_TRUE(middle(3'000, 1).inside);
	EXPECT_FALSE(middle(3'000, -1).on);
	EXPECT_FALSE(middle(3'000, -1).inside);
	EXPECT_FALSE(middle(6'001, 6'000).inside);
}
