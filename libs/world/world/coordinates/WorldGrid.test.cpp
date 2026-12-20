#include "world/coordinates/WorldGrid.h"

#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <worldgen/data/PhysicalConstants.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace world;

namespace {

	constexpr double	   kChunkMeters = 512.0;
	constexpr double	   kSmallWidthMeters = test::kSmallSheetColumns * kChunkMeters;
	constexpr std::int64_t kNanometersPerMeter = 1'000'000'000;

	bool containsChunk(const std::vector<ChunkCoordinate>& chunks, std::int32_t x, std::int32_t y) {
		return std::find(chunks.begin(), chunks.end(), ChunkCoordinate(Sheet::Main, x, y)) != chunks.end();
	}

	class SmallSheetTest : public ::testing::Test {
	  protected:
		WorldGrid::Scope	   grid{test::smallWrappingSheet()};
		const test::TestPoints at{test::origin()};
	};

} // namespace

TEST(WorldGridPlanetTest, EarthRadiusGivesTheSpecFigures) {
	const std::optional<WorldGrid> earth = WorldGrid::planet(worldgen::kEarthRadiusMeters);
	ASSERT_TRUE(earth.has_value());
	EXPECT_TRUE(earth->wraps());
	EXPECT_EQ(earth->columnsAround(), 55'296);
	EXPECT_EQ(earth->rowsEachWay(), 11'590);
	EXPECT_EQ(earth->widthNanometers(), std::int64_t{28'311'552} * kNanometersPerMeter);
	EXPECT_EQ(earth->frameReachNanometers(), (std::int64_t{1} << 29) * 1'000'000);
}

TEST(WorldGridPlanetTest, RadiusRangeEnds) {
	const std::optional<WorldGrid> smallest = WorldGrid::planet(0.1 * worldgen::kEarthRadiusMeters);
	const std::optional<WorldGrid> largest = WorldGrid::planet(10.0 * worldgen::kEarthRadiusMeters);
	ASSERT_TRUE(smallest.has_value());
	ASSERT_TRUE(largest.has_value());
	EXPECT_EQ(smallest->columnsAround(), 5'632);
	EXPECT_EQ(largest->columnsAround(), 552'960);
	EXPECT_EQ(smallest->rowsEachWay(), 1'180);
	EXPECT_EQ(largest->rowsEachWay(), 115'900);
	EXPECT_EQ(smallest->frameReachNanometers(), (std::int64_t{1} << 29) * 1'000'000);
	EXPECT_LT(largest->widthNanometers(), std::int64_t{1} << 58);
}

TEST(WorldGridPlanetTest, RefusesARadiusOutsideTheRange) {
	EXPECT_FALSE(WorldGrid::planet(0.099 * worldgen::kEarthRadiusMeters).has_value());
	EXPECT_FALSE(WorldGrid::planet(10.01 * worldgen::kEarthRadiusMeters).has_value());
	EXPECT_FALSE(WorldGrid::planet(0.0).has_value());
	EXPECT_FALSE(WorldGrid::planet(std::numeric_limits<double>::quiet_NaN()).has_value());
}

TEST(WorldGridScopeTest, InstallsForItsLifetime) {
	EXPECT_FALSE(WorldGrid::hasActive());
	{
		WorldGrid::Scope grid{test::smallWrappingSheet()};
		EXPECT_TRUE(WorldGrid::hasActive());
		EXPECT_EQ(WorldGrid::active().columnsAround(), test::kSmallSheetColumns);
		{
			WorldGrid::Scope over{WorldGrid::landingLaid()};
			EXPECT_FALSE(WorldGrid::active().wraps());
		}
		EXPECT_EQ(WorldGrid::active().columnsAround(), test::kSmallSheetColumns) << "the grid beneath is active again";
	}
	EXPECT_FALSE(WorldGrid::hasActive());
}

TEST_F(SmallSheetTest, FrameReachIsJustUnderAQuarterOfTheWidth) {
	const std::int64_t reach = WorldGrid::active().frameReachNanometers();
	EXPECT_LT(reach * 4, WorldGrid::active().widthNanometers());
	EXPECT_EQ(reach, (static_cast<std::int64_t>(kSmallWidthMeters) * kNanometersPerMeter - 1) / 4);
	EXPECT_GT(reach, std::int64_t{32'767} * kNanometersPerMeter);
}

TEST_F(SmallSheetTest, NeighborWrapsTheColumnAndStopsAtTheLastRow) {
	const WorldGrid& sheet = WorldGrid::active();
	EXPECT_EQ(sheet.neighbor({Sheet::Main, 255, 0}, 1, 0), ChunkCoordinate(Sheet::Main, 0, 0));
	EXPECT_EQ(sheet.neighbor({Sheet::Main, 0, 0}, -1, 0), ChunkCoordinate(Sheet::Main, 255, 0));
	EXPECT_EQ(sheet.neighbor({Sheet::Main, 0, 0}, 512 + 3, 0), ChunkCoordinate(Sheet::Main, 3, 0));
	EXPECT_EQ(sheet.neighbor({Sheet::Main, 10, test::kSmallSheetRows - 2}, 0, 1), ChunkCoordinate(Sheet::Main, 10, test::kSmallSheetRows - 1));
	EXPECT_FALSE(sheet.neighbor({Sheet::Main, 10, test::kSmallSheetRows - 1}, 0, 1).has_value());
	EXPECT_FALSE(sheet.neighbor({Sheet::Main, 10, -test::kSmallSheetRows}, 0, -1).has_value());
}

TEST(WorldGridLandingLaidTest, NeighborDoesNotWrap) {
	WorldGrid::Scope grid{WorldGrid::landingLaid()};
	EXPECT_FALSE(WorldGrid::active().wraps());
	EXPECT_EQ(WorldGrid::active().neighbor({Sheet::Main, 0, 0}, -5, -7), ChunkCoordinate(Sheet::Main, -5, -7));
	EXPECT_EQ(WorldGrid::active().neighbor({Sheet::Main, 0, 0}, 40'000, 0), ChunkCoordinate(Sheet::Main, 40'000, 0));
}

TEST_F(SmallSheetTest, ChebyshevDistanceTakesTheShortWayRoundTheSeam) {
	const WorldGrid& sheet = WorldGrid::active();
	EXPECT_EQ(sheet.chebyshevDistance({Sheet::Main, 255, 0}, {Sheet::Main, 1, 0}), 2);
	EXPECT_EQ(sheet.chebyshevDistance({Sheet::Main, 10, 3}, {Sheet::Main, 12, -4}), 7);
	EXPECT_EQ(sheet.chebyshevDistance({Sheet::Main, -1, 0}, {Sheet::Main, 300, 0}), 45) << "held columns more than a sheet apart";
	EXPECT_EQ(sheet.chebyshevDistance({Sheet::Main, 0, 0}, {Sheet::North, 0, 0}), std::numeric_limits<std::int32_t>::max()) << "another sheet is never near";
}

TEST_F(SmallSheetTest, HeldChunkOfNumbersFromTheSheetZeroTheShortWayRound) {
	EXPECT_EQ(heldChunkOf(at(-600.0, -0.001)), ChunkCoordinate(Sheet::Main, -2, -1)) << "floors below zero";
	EXPECT_EQ(heldChunkOf(at(511.999, 1023.999)), ChunkCoordinate(Sheet::Main, 0, 1));
	EXPECT_EQ(heldChunkOf(at(512.0, 1024.0)), ChunkCoordinate(Sheet::Main, 1, 2)) << "a chunk's west and south edges are its own";
	EXPECT_EQ(heldChunkOf(at(-0.5, 10.0)), ChunkCoordinate(Sheet::Main, -1, 0)) << "just west of the seam, where point.chunk() says 255";
	EXPECT_EQ(at(-0.5, 10.0).chunk().column(), test::kSmallSheetColumns - 1);
	const double halfWidth = kSmallWidthMeters / 2.0;
	EXPECT_EQ(heldChunkOf(at(halfWidth - 0.5, 0.0)).column(), test::kSmallSheetColumns / 2 - 1);
	EXPECT_EQ(heldChunkOf(at(halfWidth + 0.5, 0.0)).column(), -test::kSmallSheetColumns / 2) << "past the half-width line it counts west";
}

TEST_F(SmallSheetTest, HeldChunksCoveringStepOnFromTheLowCornerWithoutAWrap) {
	const std::vector<ChunkCoordinate> expected{
		{Sheet::Main, -1, -1}, {Sheet::Main, 0, -1}, {Sheet::Main, 1, -1},
		{Sheet::Main, -1, 0},	{Sheet::Main, 0, 0},  {Sheet::Main, 1, 0},
	};
	EXPECT_EQ(heldChunksCovering(at(-1.0, -1.0), glm::dvec2(513.0, 1.0)), expected);
	EXPECT_TRUE(heldChunksCovering(at(0.0, 0.0), glm::dvec2(-1.0, 4.0)).empty());

	// Eastward across the half-width line the columns run on past W/2-1, as the chunk manager's spans do, where
	// heldChunkOf of a point there counts from -W/2.
	const double					   halfWidth = kSmallWidthMeters / 2.0;
	const std::vector<ChunkCoordinate> across{
		{Sheet::Main, test::kSmallSheetColumns / 2 - 1, 0},
		{Sheet::Main, test::kSmallSheetColumns / 2, 0},
	};
	EXPECT_EQ(heldChunksCovering(at(halfWidth - 1.0, 1.0), glm::dvec2(2.0, 1.0)), across);
	EXPECT_EQ(heldChunkOf(at(halfWidth + 1.0, 1.0)).column(), -test::kSmallSheetColumns / 2);
}

TEST(WorldGridLandingLaidTest, ChebyshevDistanceDoesNotWrap) {
	WorldGrid::Scope grid{WorldGrid::landingLaid()};
	EXPECT_EQ(WorldGrid::active().chebyshevDistance({Sheet::Main, -40'000, 0}, {Sheet::Main, 40'000, 1}), 80'000);
}

TEST_F(SmallSheetTest, ChunksNearReachAcrossTheSeam) {
	const WorldPoint				   nearSeam = at(-1.0, 1.0);
	std::vector<ChunkCoordinate> chunks;
	WorldGrid::active().chunksNear(nearSeam, 10.0F, chunks);
	EXPECT_EQ(chunks.size(), 4U);
	EXPECT_TRUE(containsChunk(chunks, 255, 0));
	EXPECT_TRUE(containsChunk(chunks, 0, 0));
	EXPECT_TRUE(containsChunk(chunks, 255, -1));
	EXPECT_TRUE(containsChunk(chunks, 0, -1));
}

TEST_F(SmallSheetTest, ChunksNearTakeOnlyChunksTheDiscTouches) {
	const WorldPoint				   middle = at(256.0, 256.0);
	std::vector<ChunkCoordinate> chunks{{Sheet::Main, 9, 9}};
	WorldGrid::active().chunksNear(middle, 300.0F, chunks);
	EXPECT_EQ(chunks.size(), 5U);
	EXPECT_TRUE(containsChunk(chunks, 0, 0));
	EXPECT_FALSE(containsChunk(chunks, 1, 1));
	EXPECT_FALSE(containsChunk(chunks, 9, 9)) << "the buffer is cleared first";
}

TEST_F(SmallSheetTest, ChunksNearReportNothingPastTheLastRow) {
	const WorldPoint				   nearEdge = at(256.0, test::kSmallSheetRows * kChunkMeters - 1.0);
	std::vector<ChunkCoordinate> chunks;
	WorldGrid::active().chunksNear(nearEdge, 10.0F, chunks);
	EXPECT_EQ(chunks.size(), 1U);
	EXPECT_TRUE(containsChunk(chunks, 0, test::kSmallSheetRows - 1));
}

TEST_F(SmallSheetTest, ChunksCoveringASquareAstrideTheSeam) {
	const PointRing					   square = {at(-10.0, -10.0), at(10.0, -10.0), at(10.0, 10.0), at(-10.0, 10.0)};
	const std::vector<ChunkCoordinate> chunks = WorldGrid::active().chunksCovering(square);
	EXPECT_EQ(chunks.size(), 4U);
	EXPECT_TRUE(containsChunk(chunks, 255, -1));
	EXPECT_TRUE(containsChunk(chunks, 0, -1));
	EXPECT_TRUE(containsChunk(chunks, 255, 0));
	EXPECT_TRUE(containsChunk(chunks, 0, 0));
}

TEST_F(SmallSheetTest, ChunksCoveringSkipsAChunkOnlyTheBoundingBoxTouches) {
	// A thin L over chunks (0,0), (1,0), and (0,1); its bounding box also covers (1,1).
	const PointRing shape = {at(100.0, 100.0), at(900.0, 100.0), at(900.0, 120.0), at(120.0, 120.0), at(120.0, 900.0), at(100.0, 900.0)};
	const std::vector<ChunkCoordinate> chunks = WorldGrid::active().chunksCovering(shape);
	EXPECT_EQ(chunks.size(), 3U);
	EXPECT_TRUE(containsChunk(chunks, 0, 0));
	EXPECT_TRUE(containsChunk(chunks, 1, 0));
	EXPECT_TRUE(containsChunk(chunks, 0, 1));
	EXPECT_FALSE(containsChunk(chunks, 1, 1));
}

TEST_F(SmallSheetTest, ChunksCoveringIncludesAChunkInsideALargeRing) {
	const PointRing					   square = {at(-10.0, -10.0), at(1100.0, -10.0), at(1100.0, 1100.0), at(-10.0, 1100.0)};
	const std::vector<ChunkCoordinate> chunks = WorldGrid::active().chunksCovering(square);
	EXPECT_EQ(chunks.size(), 16U);
	EXPECT_TRUE(containsChunk(chunks, 1, 1));
}

TEST(CellSizeTest, RefusesSizesThatDoNotDivideAChunk) {
	EXPECT_FALSE(CellSize::fromMillimeters(300).has_value());
	EXPECT_FALSE(CellSize::fromMillimeters(0).has_value());
	EXPECT_FALSE(CellSize::fromMillimeters(-100).has_value());
	EXPECT_FALSE(CellSize::fromMillimeters(1'024'000).has_value());
	EXPECT_FALSE(CellSize::fromMillimeters(380'000).has_value());
	EXPECT_TRUE(CellSize::fromMillimeters(100).has_value());
	EXPECT_TRUE(CellSize::fromMillimeters(256).has_value());
	EXPECT_TRUE(CellSize::fromMillimeters(16'000).has_value());
	EXPECT_TRUE(CellSize::fromMillimeters(512'000).has_value());
}

TEST_F(SmallSheetTest, CellWrapsWithTheSheet) {
	const CellSize	decimeter = *CellSize::fromMillimeters(100);
	const WorldCell lastCell = WorldGrid::active().cell(at(-0.05, 0.05), decimeter);
	const WorldCell firstCell = WorldGrid::active().cell(at(0.05, 0.05), decimeter);
	const WorldCell wrapped = WorldGrid::active().cell(at(kSmallWidthMeters + 0.05, 0.05), decimeter);
	EXPECT_EQ(lastCell.column, static_cast<std::int64_t>(kSmallWidthMeters * 10.0) - 1);
	EXPECT_EQ(firstCell.column, 0);
	EXPECT_EQ(firstCell, wrapped);
	EXPECT_EQ(std::hash<WorldCell>{}(firstCell), std::hash<WorldCell>{}(wrapped));
	EXPECT_EQ(WorldGrid::active().cell(at(1.0, -0.05), decimeter).row, -1);
}

TEST_F(SmallSheetTest, CellsNearWrapAcrossTheSeam) {
	const CellSize				 sixteenMeters = *CellSize::fromMillimeters(16'000);
	const std::vector<WorldCell> cells = WorldGrid::active().cellsNear(at(-1.0, 8.0), 2.0F, sixteenMeters);
	const std::int64_t			 cellsAround = static_cast<std::int64_t>(kSmallWidthMeters / 16.0);
	ASSERT_EQ(cells.size(), 2U);
	EXPECT_TRUE(std::find(cells.begin(), cells.end(), WorldCell{Sheet::Main, cellsAround - 1, 0}) != cells.end());
	EXPECT_TRUE(std::find(cells.begin(), cells.end(), WorldCell{Sheet::Main, 0, 0}) != cells.end());
}

TEST_F(SmallSheetTest, BoxCoveringWalksColumnsFromTheLowCornerAcrossTheSeam) {
	const CellSize				 sixteenMeters = *CellSize::fromMillimeters(16'000);
	const std::int64_t			 cellsAround = static_cast<std::int64_t>(kSmallWidthMeters / 16.0);
	const std::vector<WorldCell> cells = WorldGrid::active().cellsCovering(at(-17.0, -1.0), glm::dvec2(17.0, 16.0), sixteenMeters);
	// Both edges count: x from -17 to 0 touches three columns, y from -1 to 15 two rows; columns outer, from the low corner's.
	const std::vector<WorldCell> expected{
		{Sheet::Main, cellsAround - 2, -1}, {Sheet::Main, cellsAround - 2, 0}, {Sheet::Main, cellsAround - 1, -1},
		{Sheet::Main, cellsAround - 1, 0},	{Sheet::Main, 0, -1},			   {Sheet::Main, 0, 0},
	};
	EXPECT_EQ(cells, expected);
	EXPECT_TRUE(WorldGrid::active().cellsCovering(at(0.0, 0.0), glm::dvec2(-1.0, 4.0), sixteenMeters).empty());
}

TEST_F(SmallSheetTest, BoxCoveringChunksGoRowByRowAndStopAtTheEdge) {
	const std::vector<ChunkCoordinate> chunks = WorldGrid::active().chunksCovering(at(-1.0, -1.0), glm::dvec2(513.0, 1.0));
	const std::vector<ChunkCoordinate> expected{
		{Sheet::Main, test::kSmallSheetColumns - 1, -1}, {Sheet::Main, 0, -1}, {Sheet::Main, 1, -1},
		{Sheet::Main, test::kSmallSheetColumns - 1, 0}, {Sheet::Main, 0, 0},  {Sheet::Main, 1, 0},
	};
	EXPECT_EQ(chunks, expected);

	const double						 northEdge = test::kSmallSheetRows * kChunkMeters;
	const std::vector<ChunkCoordinate> atEdge = WorldGrid::active().chunksCovering(at(10.0, northEdge - 10.0), glm::dvec2(1.0, 100.0));
	ASSERT_EQ(atEdge.size(), 1U);
	EXPECT_EQ(atEdge.front().row(), test::kSmallSheetRows - 1);
}

TEST_F(SmallSheetTest, LeavesAndTheEdgeClampAtTheLastRow) {
	const double	 northEdge = test::kSmallSheetRows * kChunkMeters;
	const WorldPoint nearEdge = at(100.0, northEdge - 1.0);

	EXPECT_FALSE(WorldGrid::active().leaves(nearEdge, glm::vec2(0.0F, 0.5F)));
	EXPECT_TRUE(WorldGrid::active().leaves(nearEdge, glm::vec2(0.0F, 1.0F)));
	EXPECT_TRUE(WorldGrid::active().leaves(nearEdge, glm::dvec2(0.0, 5.0)));
	EXPECT_FALSE(WorldGrid::active().leaves(at(-1.0, 0.0), glm::vec2(5.0F, 0.0F)));

	const WorldPoint clamped = nearEdge + glm::vec2(0.0F, 5.0F);
	EXPECT_EQ(clamped.chunk().row(), test::kSmallSheetRows - 1);
	EXPECT_DOUBLE_EQ(offsetExact(nearEdge, clamped).y, 0.999999999);
	EXPECT_EQ(clamped + glm::vec2(0.0F, 1.0F), clamped);

	const WorldPoint southEdge = at(100.0, -northEdge) + glm::vec2(0.0F, -3.0F);
	EXPECT_EQ(southEdge.chunk().row(), -test::kSmallSheetRows);
	EXPECT_EQ(southEdge.metersInChunk().y, 0.0);
	EXPECT_FALSE(WorldGrid::active().leaves(southEdge, glm::vec2(0.0F, 0.0F)));
	EXPECT_TRUE(WorldGrid::active().leaves(southEdge, glm::vec2(0.0F, -0.001F)));
}

TEST(WorldGridLandingLaidTest, KeepsNanometersFarFromTheLanding) {
	WorldGrid::Scope	   grid{WorldGrid::landingLaid()};
	const test::TestPoints at{test::origin()};
	const WorldPoint	   far = at(10'000'000.0, -10'000'000.0);
	const WorldPoint	   nudged = far + glm::dvec2(1e-9, -1e-9);

	EXPECT_NE(far, nudged);
	EXPECT_EQ(offsetExact(far, nudged), glm::dvec2(1e-9, -1e-9));
	EXPECT_EQ(offsetExact(at(0.0, 0.0), far), glm::dvec2(10'000'000.0, -10'000'000.0));
	EXPECT_EQ(far.chunk(), ChunkCoordinate(Sheet::Main, 19'531, -19'532));

	const Frame frame = Frame::at(far);
	EXPECT_NEAR(frame.metersExact(nudged).x - frame.metersExact(far).x, 1e-9, 1e-13);
	EXPECT_EQ(frame.point(frame.millimeters(far)), far);
}
