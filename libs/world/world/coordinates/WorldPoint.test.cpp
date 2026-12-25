#include "world/coordinates/WorldPoint.h"

#include "world/coordinates/Nanometers.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <worldgen/data/PhysicalConstants.h>

#include <gtest/gtest.h>

#include <limits>
#include <unordered_set>

using namespace world;

namespace {

	constexpr double kChunkMeters = kChunkSize;
	constexpr double kSmallWidthMeters = test::kSmallSheetColumns * kChunkMeters;

	class SmallSheetPointTest : public ::testing::Test {
	  protected:
		WorldGrid::Scope	   grid{test::smallWrappingSheet()};
		const test::TestPoints at{test::origin()};
	};

	class EarthSheetPointTest : public ::testing::Test {
	  protected:
		WorldGrid::Scope	   grid{test::earthSheet()};
		const test::TestPoints at{test::origin()};
	};

} // namespace

TEST_F(EarthSheetPointTest, APointNotYetGivenAPlaceIsNowhere) {
	const WorldPoint nowhere;
	EXPECT_FALSE(nowhere.isSomewhere());
	EXPECT_EQ(nowhere, WorldPoint{});
	EXPECT_TRUE(at(0.0, 0.0).isSomewhere());
	EXPECT_NE(nowhere, at(0.0, 0.0));
	EXPECT_EQ(sizeof(WorldPoint), 16U);
}

TEST_F(SmallSheetPointTest, OneEncodingPerPlaceAcrossTheWrap) {
	const WorldPoint place = WorldPoint::fromCorner(ChunkCoordinate(Sheet::Main, 3, 2), glm::dvec2(1.5, 2.25));
	const WorldPoint aroundOnce = WorldPoint::fromCorner(ChunkCoordinate(Sheet::Main, 3 + test::kSmallSheetColumns, 2), glm::dvec2(1.5, 2.25));
	const WorldPoint aroundBack = WorldPoint::fromCorner(ChunkCoordinate(Sheet::Main, 3 - test::kSmallSheetColumns, 2), glm::dvec2(1.5, 2.25));
	const WorldPoint byOffset = place + glm::dvec2(kSmallWidthMeters, 0.0);

	EXPECT_EQ(place, aroundOnce);
	EXPECT_EQ(place, aroundBack);
	EXPECT_EQ(place, byOffset);
	EXPECT_EQ(std::hash<WorldPoint>{}(place), std::hash<WorldPoint>{}(aroundOnce));
	EXPECT_EQ(std::hash<WorldPoint>{}(place), std::hash<WorldPoint>{}(byOffset));
	EXPECT_EQ(aroundOnce.chunk(), ChunkCoordinate(Sheet::Main, 3, 2));

	const std::unordered_set<WorldPoint> places = {place, aroundOnce, aroundBack, byOffset};
	EXPECT_EQ(places.size(), 1U);
}

TEST_F(SmallSheetPointTest, MetersInChunkAndChunkRoundTrip) {
	const WorldPoint place = WorldPoint::fromCorner(ChunkCoordinate(Sheet::Main, 7, -4), glm::dvec2(100.25, 3.5));
	EXPECT_EQ(place.chunk(), ChunkCoordinate(Sheet::Main, 7, -4));
	EXPECT_EQ(place.metersFromCorner(), glm::dvec2(100.25, 3.5));
	EXPECT_EQ(WorldPoint::fromCorner(place.chunk(), place.metersFromCorner()), place);
}

TEST_F(SmallSheetPointTest, OffsetGoesTheShortWayAcrossTheSeam) {
	const WorldPoint westOfSeam = at(-1.0, 0.0);
	const WorldPoint eastOfSeam = at(2.0, 4.0);
	EXPECT_EQ(offset(westOfSeam, eastOfSeam), glm::vec2(3.0F, 4.0F));
	EXPECT_EQ(offset(eastOfSeam, westOfSeam), glm::vec2(-3.0F, -4.0F));
	EXPECT_DOUBLE_EQ(distanceMeters(westOfSeam, eastOfSeam), 5.0);
	EXPECT_EQ(directionTo(westOfSeam, eastOfSeam), glm::dvec2(0.6, 0.8));
	EXPECT_EQ(directionTo(westOfSeam, westOfSeam), glm::dvec2(0.0));
}

TEST_F(SmallSheetPointTest, HalfTheWidthApartPointsEast) {
	const WorldPoint start = at(10.0, 0.0);
	const WorldPoint opposite = at(10.0 + kSmallWidthMeters / 2.0, 0.0);
	EXPECT_EQ(offsetExact(start, opposite).x, kSmallWidthMeters / 2.0);
	EXPECT_EQ(offsetExact(opposite, start).x, kSmallWidthMeters / 2.0);
	EXPECT_DOUBLE_EQ(offsetExact(start, opposite + glm::dvec2(-1e-9, 0.0)).x, 65535.999999999);
	EXPECT_DOUBLE_EQ(offsetExact(start, opposite + glm::dvec2(1e-9, 0.0)).x, -65535.999999999);
}

TEST_F(SmallSheetPointTest, AddThenOffsetRoundTripsNearTheAnchor) {
	const WorldPoint			 anchor = at(-3.0, 7.0);
	const std::vector<glm::vec2> steps = {
		{0.123F, -4.5F},
		{0.0F, 0.0F},
		{-511.75F, 300.001F},
		{1e-6F, -1e-6F},
		{2.0F / 3.0F, -0.1F},
		{37.37F, 0.016667F},
	};
	for (const glm::vec2& step : steps) {
		EXPECT_EQ(offset(anchor, anchor + step), step) << step.x << ", " << step.y;
	}
	const glm::dvec2 exactStep(1234.567891234, -0.000000123);
	const glm::dvec2 roundTrip = offsetExact(anchor, anchor + exactStep);
	EXPECT_DOUBLE_EQ(roundTrip.x, exactStep.x);
	EXPECT_DOUBLE_EQ(roundTrip.y, exactStep.y);
}

TEST_F(SmallSheetPointTest, LerpIsExactAtTheEnds) {
	const WorldPoint start = at(-100.0, 3.0);
	const WorldPoint end = at(250.123456789, -20.5);
	EXPECT_EQ(lerp(start, end, 0.0), start);
	EXPECT_EQ(lerp(start, end, 1.0), end);
	const glm::dvec2 halfway = offsetExact(start, lerp(start, end, 0.5));
	EXPECT_DOUBLE_EQ(halfway.x, 175.061728395);
	EXPECT_EQ(halfway.y, -11.75);
}

TEST(WorldPointPlanetTest, LerpIsExactAtTheEndsFarApart) {
	WorldGrid::Scope	   grid{*WorldGrid::planet(worldgen::kEarthRadiusMeters)};
	const test::TestPoints at{test::origin()};
	const WorldPoint	   start = at(-1.000000001, 1'000'000.000000003);
	const WorldPoint	   end = at(9'000'000.000000007, -2'000'000.000000001);
	EXPECT_EQ(lerp(start, end, 1.0), end);
	EXPECT_EQ(lerp(end, start, 1.0), start);
	EXPECT_EQ(lerp(start, end, 0.0), start);
}

// West of the sheet's zero is its last columns.
TEST_F(EarthSheetPointTest, ChunkIsFlooredForNegativeCoordinates) {
	const std::int32_t lastColumn = WorldGrid::active().columnsAround() - 1;
	EXPECT_EQ(at(-0.5, -512.0).chunk(), ChunkCoordinate(Sheet::Main, lastColumn, -1));
	EXPECT_EQ(at(-512.0, -512.000000001).chunk(), ChunkCoordinate(Sheet::Main, lastColumn, -2));
	EXPECT_EQ(at(-1e-9, 0.0).chunk(), ChunkCoordinate(Sheet::Main, lastColumn, 0));
	EXPECT_DOUBLE_EQ(at(-1e-9, 0.0).metersFromCorner().x, 511.999999999);
	EXPECT_EQ(at(-512.0, -1024.0).metersFromCorner(), glm::dvec2(0.0, 0.0));
}

TEST_F(EarthSheetPointTest, MillimeterRoundingTiesUp) {
	const std::int64_t widthMm = WorldGrid::active().widthNanometers() / nanometers::kPerMillimeter;
	EXPECT_EQ(at(0.0005, 0.0015).millimeters(), geometry::Vec2i64(1, 2));
	EXPECT_EQ(at(0.0015, -0.0015).millimeters(), geometry::Vec2i64(2, -1));
	EXPECT_EQ(at(0.000499999, -0.000500001).millimeters(), geometry::Vec2i64(0, -1));
	EXPECT_EQ(at(2.0006, -2.0004).millimeters(), geometry::Vec2i64(2001, -2000));
	EXPECT_EQ(at(-2.0004, 2.0006).millimeters(), geometry::Vec2i64(widthMm - 2000, 2001)) << "west of the seam";
}

// A place within half a millimetre below the sheet's width rounds onto the seam, which is column 0, not the width.
TEST_F(EarthSheetPointTest, MillimetersAtTheSeamAreReduced) {
	const std::int64_t widthMm = WorldGrid::active().widthNanometers() / nanometers::kPerMillimeter;
	EXPECT_EQ(at(-0.0000004, 3.0).millimeters(), geometry::Vec2i64(0, 3000)) << "0.4 um west of the seam";
	EXPECT_EQ(at(0.0000004, 3.0).millimeters(), geometry::Vec2i64(0, 3000)) << "0.4 um east of the seam";
	EXPECT_EQ(at(-0.0004, 3.0).millimeters(), geometry::Vec2i64(0, 3000)) << "0.4 mm west of the seam";
	EXPECT_EQ(at(-0.0005, 3.0).millimeters(), geometry::Vec2i64(0, 3000)) << "a tie at the seam rounds up onto it";
	EXPECT_EQ(at(-0.0006, 3.0).millimeters(), geometry::Vec2i64(widthMm - 1, 3000));
}

TEST_F(EarthSheetPointTest, FromMillimetersIsOnTheLattice) {
	const std::int64_t widthMm = WorldGrid::active().widthNanometers() / nanometers::kPerMillimeter;
	const WorldPoint   place = WorldPoint::fromMillimeters(Sheet::Main, {-12'345, 67'890});
	EXPECT_TRUE(place.onMillimeterLattice());
	EXPECT_EQ(place.millimeters(), geometry::Vec2i64(widthMm - 12'345, 67'890)) << "reduced onto the sheet";
	EXPECT_EQ(place, at(-12.345, 67.89));
	EXPECT_FALSE((place + glm::dvec2(1e-9, 0.0)).onMillimeterLattice());
}

TEST_F(EarthSheetPointTest, SheetRidesInTheTopBitsOfY) {
	const WorldPoint onCap = WorldPoint::fromMillimeters(Sheet::North, {5, -7});
	const WorldPoint onMain = WorldPoint::fromMillimeters(Sheet::Main, {5, -7});
	EXPECT_EQ(onCap.sheet(), Sheet::North);
	EXPECT_EQ(onCap.millimeters(), geometry::Vec2i64(5, -7));
	EXPECT_EQ(onCap.chunk().sheet(), Sheet::North);
	const ChunkCoordinate capChunk(Sheet::North, 0, -1);
	EXPECT_EQ(onCap.chunk(), capChunk);
	EXPECT_NE(onMain.chunk(), capChunk);
	EXPECT_NE(onCap, onMain);
	EXPECT_NE(std::hash<WorldPoint>{}(onCap), std::hash<WorldPoint>{}(onMain));
	EXPECT_EQ(WorldPoint::fromMillimeters(Sheet::South, {0, -1}).sheet(), Sheet::South);
	EXPECT_EQ(WorldPoint::fromMillimeters(Sheet::South, {0, -1}).millimeters(), geometry::Vec2i64(0, -1));
}

TEST_F(EarthSheetPointTest, AddingRoundsToTheNearestNanometer) {
	EXPECT_EQ(offsetExact(at(0.0, 0.0), at(0.0, 0.0) + glm::dvec2(0.4e-9, -0.4e-9)), glm::dvec2(0.0, 0.0));
	EXPECT_EQ(offsetExact(at(0.0, 0.0), at(0.0, 0.0) + glm::dvec2(0.6e-9, -0.6e-9)), glm::dvec2(1e-9, -1e-9));
}

#ifdef NDEBUG
TEST_F(EarthSheetPointTest, NonFiniteOffsetLeavesThePointUnchanged) {
	const WorldPoint place = at(3.0, 4.0);
	EXPECT_EQ(place + glm::vec2(std::numeric_limits<float>::quiet_NaN(), 0.0F), place);
	EXPECT_EQ(place + glm::dvec2(0.0, std::numeric_limits<double>::infinity()), place);
}
#endif
