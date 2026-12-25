#include "world/coordinates/WorldPoint.h"

#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>

#include <cmath>
#include <functional>
#include <limits>

using namespace world;

namespace {

	class WorldPointAt : public ::testing::TestWithParam<test::TestPlace> {
	  protected:
		WorldGrid::Scope	   grid{test::earth()};
		const test::TestPoints at{test::pointAt(GetParam())};
	};

	INSTANTIATE_TEST_SUITE_P(Places, WorldPointAt, ::testing::ValuesIn(test::kTestPlaces), [](const auto& place) { return place.param.name; });

} // namespace

TEST(WorldPointTest, APointNotYetGivenAPlaceIsNowhere) {
	const WorldGrid::Scope grid{test::earth()};
	const WorldPoint	   nowhere;
	EXPECT_FALSE(nowhere.isSomewhere());
	EXPECT_EQ(nowhere, WorldPoint{});
	EXPECT_NE(nowhere, test::origin());
	EXPECT_TRUE(test::origin().isSomewhere());
	EXPECT_EQ(std::hash<WorldPoint>{}(nowhere), 0U);
}

TEST_P(WorldPointAt, MetersInItsChunkFindItAgain) {
	for (const glm::dvec2 away : {glm::dvec2(0.0), glm::dvec2(100.25, 3.5), glm::dvec2(-31.7, 88.123)}) {
		const WorldPoint point = at(away.x, away.y);
		EXPECT_LT(distanceMeters(WorldPoint::fromMiddle(point.chunk(), point.metersFromMiddle()), point), 0.0015);
	}
}

// The place is kept to a millimetre, so what is added comes back to within one, whichever way it went.
TEST_P(WorldPointAt, WhatIsAddedIsTheOffset) {
	for (const glm::dvec2 step : {glm::dvec2(0.123, -4.5), glm::dvec2(-250.75, 0.0), glm::dvec2(3.0, 4.0), glm::dvec2(1999.5, -873.25)}) {
		const WorldPoint there = at.origin + step;
		EXPECT_LT(glm::length(offsetExact(at.origin, there) - step), 0.0011);
		EXPECT_NEAR(distanceMeters(at.origin, there), glm::length(step), 0.0011);
		const glm::dvec2 way = directionTo(at.origin, there);
		EXPECT_NEAR(glm::length(way), 1.0, 1e-9);
		EXPECT_GT(glm::dot(way, glm::normalize(step)), 0.9999);
	}
	EXPECT_EQ(at.origin + glm::dvec2(0.0), at.origin);
	EXPECT_EQ(directionTo(at.origin, at.origin), glm::dvec2(0.0));
}

TEST_P(WorldPointAt, LerpIsExactAtTheEndsAndEvenBetween) {
	const WorldPoint start = at(-100.0, 3.0);
	const WorldPoint end = at(250.123, -20.5);
	EXPECT_EQ(lerp(start, end, 0.0), start);
	EXPECT_EQ(lerp(start, end, 1.0), end);
	const WorldPoint quarter = lerp(start, end, 0.25);
	EXPECT_NEAR(distanceMeters(start, quarter), distanceMeters(start, end) * 0.25, 0.002);
	EXPECT_NEAR(distanceMeters(quarter, end), distanceMeters(start, end) * 0.75, 0.002);
}

// East of one and west of the other, across longitude 0, longitude 180, and beside a pole.
TEST_P(WorldPointAt, TwoWaysBetweenTwoPointsAreOpposite) {
	const WorldPoint west = at(-1.5, 0.0);
	const WorldPoint east = at(1.5, 0.0);
	EXPECT_NEAR(offset(west, east).x, 3.0F, 0.002F);
	EXPECT_NEAR(offset(east, west).x, -3.0F, 0.002F);
}

// Along the ground, where the flat ground of a frame no longer serves.
TEST(WorldPointTest, DistanceIsTrueHoweverFar) {
	const WorldGrid::Scope grid{test::earth()};
	const auto			   on = [](double latitude, double longitude) {
		return test::pointAt({.name = "", .latitude = latitude, .longitude = longitude});
	};
	const double degree = worldgen::kEarthRadiusMeters * std::acos(-1.0) / 180.0;
	EXPECT_NEAR(distanceMeters(on(0.0, 0.0), on(0.0, 90.0)), 90.0 * degree, 0.01);
	EXPECT_NEAR(distanceMeters(on(80.0, 10.0), on(80.0, -170.0)), 20.0 * degree, 0.01) << "over the pole";
	EXPECT_NEAR(distanceMeters(on(10.0, 40.0), on(-10.0, -140.0)), 180.0 * degree, 0.01) << "right through";
	EXPECT_EQ(offsetExact(on(0.0, 0.0), on(0.0, 100.0)).x, std::numeric_limits<double>::infinity());
}

#ifdef NDEBUG
TEST(WorldPointTest, NonFiniteOffsetLeavesThePointUnchanged) {
	const WorldGrid::Scope grid{test::earth()};
	const WorldPoint	   place = test::origin();
	EXPECT_EQ(place + glm::vec2(std::numeric_limits<float>::quiet_NaN(), 0.0F), place);
	EXPECT_EQ(place + glm::dvec2(0.0, std::numeric_limits<double>::infinity()), place);
}
#endif
