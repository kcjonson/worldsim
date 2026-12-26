#include "world/coordinates/Frame.h"

#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <gtest/gtest.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <cmath>
#include <cstddef>
#include <numbers>

using namespace world;

namespace {

	class FrameAt : public ::testing::TestWithParam<test::TestPlace> {
	  protected:
		WorldGrid::Scope	   grid{test::earth()};
		const test::TestPoints at{test::pointAt(GetParam())};
	};

	INSTANTIATE_TEST_SUITE_P(Places, FrameAt, ::testing::ValuesIn(test::kTestPlaces), [](const auto& place) { return place.param.name; });

} // namespace

TEST(FrameTest, AFrameNotYetPutAnywhereReachesNothing) {
	const WorldGrid::Scope grid{test::earth()};
	EXPECT_FALSE(Frame{}.reaches(test::origin()));
	EXPECT_NE(Frame{}, Frame::at(test::origin()));
	EXPECT_EQ(Frame{}, Frame{});
}

TEST(FrameTest, ReachesAsFarAsThePlanetsRadius) {
	const WorldGrid::Scope grid{test::earth()};
	const auto			   on = [](double longitude) { return test::pointAt({.name = "", .latitude = 0.0, .longitude = longitude}); };
	const Frame			   frame = Frame::at(on(0.0));
	EXPECT_TRUE(frame.reaches(on(44.0)));
	EXPECT_FALSE(frame.reaches(on(120.0)));
	EXPECT_FALSE(frame.reaches(on(180.0)));
	EXPECT_FALSE(frame.reaches(WorldPoint{}));
}

TEST_P(FrameAt, StandsExactlyAtItsPlace) {
	const Frame frame = Frame::at(at.origin);
	EXPECT_EQ(frame.origin(), at.origin);
	EXPECT_EQ(frame.metersExact(at.origin), glm::dvec2(0.0));
	EXPECT_EQ(frame.millimeters(at.origin), geometry::Vec2i64(0, 0));
	EXPECT_EQ(frame.point(geometry::Vec2i64(0, 0)), at.origin);
}

TEST_P(FrameAt, AChunksOwnStandsAtItsMiddle) {
	const ChunkCoordinate chunk = at.origin.chunk();
	EXPECT_EQ(Frame(chunk).origin(), WorldPoint::fromMiddle(chunk));
	EXPECT_EQ(Frame(chunk).metersExact(at.origin), at.origin.metersFromMiddle());
}

TEST_P(FrameAt, RingsConvertBothWays) {
	const PointRing		 square = {at(-10.0, -10.0), at(10.0, -10.0), at(10.0, 10.0), at(-10.0, 10.0)};
	const Frame			 frame = Frame::at(square.front());
	const geometry::Ring local = frame.millimeters(square);
	ASSERT_EQ(local.size(), square.size());
	EXPECT_EQ(local.front(), geometry::Vec2i64(0, 0));
	const PointRing back = frame.ring(local);
	for (std::size_t corner = 0; corner < square.size(); ++corner) {
		EXPECT_LT(distanceMeters(back[corner], square[corner]), 0.0015);
	}
}

// A direction turned from one frame to the other points at the same thing.
TEST_P(FrameAt, TheTurnToAnotherKeepsADirection) {
	const Frame		 here = Frame::at(at.origin);
	const Frame		 there = Frame::at(at(60.0, 20.0));
	const double	 turn = here.turnTo(there);
	const glm::dvec2 step(3.0, 4.0);
	const glm::dvec2 turned(step.x * std::cos(turn) - step.y * std::sin(turn), step.x * std::sin(turn) + step.y * std::cos(turn));
	const glm::dvec2 seen = there.metersExact(here.point(step)) - there.metersExact(here.origin());
	EXPECT_LT(glm::length(seen - turned), 0.003);
	EXPECT_NEAR(std::remainder(there.turnTo(here) + turn, 2.0 * std::numbers::pi), 0.0, 1e-9);
}

TEST(FrameTest, VerticesRoundToTheNearestMillimetreTiesUp) {
	EXPECT_EQ(rounded({10, -10}, {0.5, 0.5}), geometry::Vec2i64(11, -9));
	EXPECT_EQ(rounded({10, -10}, {0.4999, -0.5001}), geometry::Vec2i64(10, -11));
}
