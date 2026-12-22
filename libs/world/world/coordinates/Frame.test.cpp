#include "world/coordinates/Frame.h"

#include "world/coordinates/Nanometers.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <worldgen/data/PhysicalConstants.h>

#include <gtest/gtest.h>

using namespace world;

namespace {

	constexpr double	   kChunkMeters = kChunkSize;
	constexpr double	   kSmallWidthMeters = test::kSmallSheetColumns * kChunkMeters;

	class SmallSheetFrameTest : public ::testing::Test {
	  protected:
		WorldGrid::Scope	   grid{test::smallWrappingSheet()};
		const test::TestPoints at{test::origin()};
	};

} // namespace

TEST(NanometerRoundingTest, TiesGoUp) {
	EXPECT_EQ(geometry::roundHalfUp(0.5), 1);
	EXPECT_EQ(geometry::roundHalfUp(-0.5), 0);
	EXPECT_EQ(geometry::roundHalfUp(2.5), 3);
	EXPECT_EQ(geometry::roundHalfUp(-1.5), -1);
	EXPECT_EQ(geometry::roundHalfUp(-1.6), -2);
	EXPECT_EQ(nanometers::toMillimeters(-1'500'000), -1);
	EXPECT_EQ(nanometers::toMillimeters(1'500'000), 2);
}

TEST_F(SmallSheetFrameTest, ReachIsJustUnderAQuarterOfTheWidth) {
	const Frame		   frame(ChunkCoordinate(Sheet::Main, 0, 0));
	const std::int64_t reach = WorldGrid::active().frameReachNanometers();
	const double	   quarter = kSmallWidthMeters / 4.0;

	EXPECT_TRUE(frame.reaches(at(32'767.0, 0.0)));
	EXPECT_TRUE(frame.reaches(at(quarter - 1e-9, 0.0)));
	EXPECT_FALSE(frame.reaches(at(quarter, 0.0)));
	EXPECT_TRUE(frame.reaches(at(-(quarter - 1e-9), 0.0)));
	EXPECT_FALSE(frame.reaches(at(-quarter, 0.0)));
	EXPECT_EQ(reach, static_cast<std::int64_t>(quarter * 1e9) - 1);
	// Two places on a cap, about 28 km south of the frame: 15 and 135 degrees round from it.
	EXPECT_TRUE(frame.reaches(WorldPoint::fromMillimeters(Sheet::South, {5'000'000, -19'000'000})));
	EXPECT_FALSE(frame.reaches(WorldPoint::fromMillimeters(Sheet::South, {14'000'000, 14'000'000})));
}

TEST(FramePlanetTest, ReachIsTwoToTheTwentyNinthMillimeters) {
	WorldGrid::Scope	   grid{*WorldGrid::planet(worldgen::kEarthRadiusMeters)};
	const test::TestPoints at{test::origin({Sheet::Main, 100, 20})};
	const Frame			   frame(ChunkCoordinate(Sheet::Main, 100, 20));
	const double		   reachMeters = static_cast<double>(std::int64_t{1} << 29) / 1000.0;

	EXPECT_TRUE(frame.reaches(at(reachMeters, -reachMeters)));
	EXPECT_FALSE(frame.reaches(at(reachMeters + 1e-9, 0.0)));
	EXPECT_FALSE(frame.reaches(at(0.0, -reachMeters - 1e-9)));
	EXPECT_EQ(frame.millimeters(at(reachMeters, -reachMeters)), geometry::Vec2i64(std::int64_t{1} << 29, -(std::int64_t{1} << 29)));
}

TEST_F(SmallSheetFrameTest, ConversionIsBitIdenticalUnderAWholeChunkShift) {
	const ChunkCoordinate		  anchor(Sheet::Main, 250, 3);
	const Frame					  frame(anchor);
	const test::TestPoints		  near{test::origin(anchor)};
	const std::vector<glm::dvec2> places = {
		{0.0, 0.0},
		{13.37, -2.5},
		{511.999999999, 511.999999999},
		{-700.123456789, 1234.5},
		{3000.000001, -0.000001},
		{1e-9, -1e-9},
	};

	for (const std::int32_t columnShift : {1, 6, 128, 200, -250, 256 * 3 + 5}) {
		for (const std::int32_t rowShift : {0, -40, 30}) {
			ChunkCoordinate		   shiftedAnchor(Sheet::Main, anchor.column() + columnShift, anchor.row() + rowShift);
			const Frame			   shiftedFrame(shiftedAnchor);
			const test::TestPoints shiftedNear{test::origin(shiftedAnchor)};
			for (const glm::dvec2& place : places) {
				const WorldPoint original = near(place.x, place.y);
				const WorldPoint shifted = shiftedNear(place.x, place.y);
				EXPECT_EQ(frame.meters(original), shiftedFrame.meters(shifted));
				EXPECT_EQ(frame.metersExact(original), shiftedFrame.metersExact(shifted));
				EXPECT_EQ(frame.millimeters(original), shiftedFrame.millimeters(shifted));
				EXPECT_EQ(offset(near(0.0, 0.0), original), offset(shiftedNear(0.0, 0.0), shifted));
			}
		}
	}
}

TEST_F(SmallSheetFrameTest, TwoFramesOnASheetDifferByWholeChunks) {
	const Frame				west(ChunkCoordinate(Sheet::Main, 254, 0));
	const Frame				east(ChunkCoordinate(Sheet::Main, 2, -1));
	const WorldPoint		place = at(-17.25, 3.125);
	const geometry::Vec2i64 shift = west.millimeters(place) - east.millimeters(place);
	EXPECT_EQ(shift, geometry::Vec2i64(4 * kChunkMillimeters, -1 * kChunkMillimeters));
	EXPECT_EQ(west.point(east.millimeters(place) + shift), place);
}

TEST_F(SmallSheetFrameTest, AtAnchorsAtTheSubjectsChunk) {
	const WorldPoint subject = at(-0.5, 700.0);
	const Frame		 frame = Frame::at(subject);
	EXPECT_EQ(frame.metersExact(subject), glm::dvec2(511.5, 188.0));
	EXPECT_EQ(frame.point(frame.metersExact(subject)), subject);
	EXPECT_EQ(frame.point(frame.meters(subject)), subject);
	EXPECT_EQ(frame.point(geometry::Vec2i64(-1000, 0)), at(-513.0, 512.0));
}

TEST_F(SmallSheetFrameTest, RingsConvertBothWays) {
	const PointRing		 square = {at(-10.0, -10.0), at(10.0, -10.0), at(10.0, 10.0), at(-10.0, 10.0)};
	const Frame			 frame = Frame::at(square.front());
	const geometry::Ring local = frame.millimeters(square);
	ASSERT_EQ(local.size(), 4U);
	EXPECT_EQ(local[0], geometry::Vec2i64(502'000, 502'000));
	EXPECT_EQ(local[2], geometry::Vec2i64(522'000, 522'000));
	EXPECT_EQ(frame.ring(local), square);
}
