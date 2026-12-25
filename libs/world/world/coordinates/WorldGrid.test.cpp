#include "world/coordinates/WorldGrid.h"

#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <worldgen/data/PhysicalConstants.h>
#include <worldgen/sampling/ChunkSize.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <set>
#include <vector>

using namespace world;

namespace {

	constexpr double	   kChunkMeters = worldgen::kChunkMeters;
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
	const std::int32_t beneath = WorldGrid::active().columnsAround();
	{
		WorldGrid::Scope grid{test::smallWrappingSheet()};
		EXPECT_EQ(WorldGrid::active().columnsAround(), test::kSmallSheetColumns);
		{
			WorldGrid::Scope over{WorldGrid::planet(worldgen::kEarthRadiusMeters).value()};
			EXPECT_EQ(WorldGrid::active().columnsAround(), 55'296);
		}
		EXPECT_EQ(WorldGrid::active().columnsAround(), test::kSmallSheetColumns) << "the grid beneath is active again";
	}
	EXPECT_EQ(WorldGrid::active().columnsAround(), beneath) << "the test program's own grid is active again";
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

	// Every step from a chunk of the last row or the first, across the seam too, names a row of the sheet or nothing.
	for (const std::int32_t row : {test::kSmallSheetRows - 1, -test::kSmallSheetRows}) {
		for (const std::int32_t column : {0, 10, test::kSmallSheetColumns - 1}) {
			for (std::int32_t rowSteps = -3; rowSteps <= 3; ++rowSteps) {
				for (std::int32_t columnSteps = -3; columnSteps <= 3; ++columnSteps) {
					const std::optional<ChunkCoordinate> stepped = sheet.neighbor({Sheet::Main, column, row}, columnSteps, rowSteps);
					const std::int32_t					 toRow = row + rowSteps;
					const bool onTheSheet = toRow >= -test::kSmallSheetRows && toRow < test::kSmallSheetRows;
					EXPECT_EQ(stepped.has_value(), onTheSheet) << "from row " << row << " column " << column << " by " << columnSteps << ", " << rowSteps;
					if (stepped.has_value()) {
						EXPECT_EQ(stepped->row(), toRow);
						EXPECT_TRUE(sheet.contains(*stepped));
					}
				}
			}
		}
	}
}

TEST_F(SmallSheetTest, MarginNeighborWrapsTheColumnAndRunsPastTheLastRow) {
	const WorldGrid& sheet = WorldGrid::active();
	EXPECT_EQ(sheet.marginNeighbor({Sheet::Main, 255, 0}, 1, 0), ChunkCoordinate(Sheet::Main, 0, 0));
	EXPECT_EQ(sheet.marginNeighbor({Sheet::Main, 0, 0}, -1, -1), ChunkCoordinate(Sheet::Main, 255, -1));
	EXPECT_EQ(
		sheet.marginNeighbor({Sheet::Main, 10, test::kSmallSheetRows - 1}, 0, 1), ChunkCoordinate(Sheet::Main, 10, test::kSmallSheetRows)
	) << "the apron reads ground past the join line";
}

TEST_F(SmallSheetTest, NeighborsAreEveryChunkThatTouchesAndFewerAtTheEdge) {
	const WorldGrid& sheet = WorldGrid::active();
	EXPECT_EQ(
		sheet.neighbors({Sheet::Main, 0, 0}),
		(std::vector<ChunkCoordinate>{
			{Sheet::Main, 255, -1}, {Sheet::Main, 0, -1}, {Sheet::Main, 1, -1}, {Sheet::Main, 255, 0},
			{Sheet::Main, 1, 0}, {Sheet::Main, 255, 1}, {Sheet::Main, 0, 1}, {Sheet::Main, 1, 1},
		})
	);
	EXPECT_EQ(sheet.neighbors({Sheet::Main, 10, test::kSmallSheetRows - 1}).size(), 5U);
}

TEST_F(SmallSheetTest, NeighborsNameEachOther) {
	const WorldGrid&	  sheet = WorldGrid::active();
	const ChunkCoordinate chunk(Sheet::Main, 255, 7);
	for (const ChunkCoordinate& beside : sheet.neighbors(chunk)) {
		const std::vector<ChunkCoordinate> back = sheet.neighbors(beside);
		EXPECT_TRUE(std::find(back.begin(), back.end(), chunk) != back.end()) << chunkText(beside);
	}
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
	EXPECT_NE(lastCell, firstCell);
	EXPECT_EQ(firstCell, wrapped);
	EXPECT_EQ(std::hash<WorldCell>{}(firstCell), std::hash<WorldCell>{}(wrapped));
	EXPECT_NE(lastCell.drawNumber(), firstCell.drawNumber());
	EXPECT_EQ(firstCell.drawNumber(), wrapped.drawNumber());
	EXPECT_NE(cellText(lastCell), cellText(firstCell));
	EXPECT_EQ(cellText(firstCell), cellText(wrapped));
	EXPECT_EQ(WorldGrid::active().cellCenter(lastCell, decimeter), at(-0.05, 0.05));
	EXPECT_EQ(WorldGrid::active().cellCenter(WorldGrid::active().cell(at(1.0, -0.02), decimeter), decimeter), at(1.05, -0.05));
}

TEST_F(SmallSheetTest, TheDistanceToACellIsToItsNearestSpotEitherWayRound) {
	const WorldGrid& sheet = WorldGrid::active();
	const CellSize	 sixteenMeters = *CellSize::fromMillimeters(16'000);
	const WorldCell	 cell = sheet.cell(at(1.0, 1.0), sixteenMeters);
	EXPECT_EQ(sheet.metersToCell(at(15.0, 0.5), cell, sixteenMeters), 0.0F);
	EXPECT_EQ(sheet.metersToCell(at(18.0, 5.0), cell, sixteenMeters), 2.0F);
	EXPECT_EQ(sheet.metersToCell(at(-3.0, 20.0), cell, sixteenMeters), 5.0F) << "over the seam, to the corner";
	EXPECT_EQ(sheet.metersToCell(at(-3.0, -4.0), cell, sixteenMeters), 5.0F);
	EXPECT_EQ(sheet.metersToCell(at(4.0, -7.0), cell, sixteenMeters), 7.0F);
}

TEST_F(SmallSheetTest, ACellsNearListHoldsExactlyTheCellsThatNear) {
	const WorldGrid&	   sheet = WorldGrid::active();
	const CellSize		   sixteenMeters = *CellSize::fromMillimeters(16'000);
	const WorldPoint	   from = at(-5.0, 3.0);
	std::vector<WorldCell> near;
	sheet.cellsNear(from, 40.0F, sixteenMeters, near);
	for (const WorldCell& cell : sheet.cellsCovering(at(-85.0, -77.0), glm::dvec2(160.0), sixteenMeters)) {
		const bool listed = std::find(near.begin(), near.end(), cell) != near.end();
		EXPECT_EQ(listed, sheet.metersToCell(from, cell, sixteenMeters) <= 40.0F);
	}
}

TEST_F(SmallSheetTest, PiecesCoverTheChunkAndShareNoGround) {
	const WorldGrid&	  sheet = WorldGrid::active();
	const ChunkCoordinate chunk(Sheet::Main, 255, -3);
	for (const double about : {128.0, 100.0, 512.0, 3'000.0}) {
		const std::vector<ChunkPiece> pieces = sheet.pieces(chunk, about);
		double						  area = 0.0;
		for (const ChunkPiece& piece : pieces) {
			area += piece.squareMeters();
			EXPECT_EQ(piece.middle().chunk(), chunk);
			for (const ChunkPiece& other : pieces) {
				if (&other != &piece) {
					EXPECT_GE(distanceMeters(piece.middle(), other.middle()), std::sqrt(piece.squareMeters()) - 1e-6);
				}
			}
		}
		EXPECT_NEAR(area, kChunkMeters * kChunkMeters, 1e-3) << "about " << about;
	}
	const std::vector<ChunkPiece> pieces = sheet.pieces(chunk, 128.0);
	ASSERT_EQ(pieces.size(), 16U);
	EXPECT_EQ(pieces.front().at(0.0, 0.0), test::origin(chunk));
	EXPECT_EQ(pieces[1].middle(), test::origin(chunk) + glm::dvec2(192.0, 64.0)) << "west to east along the northern strip";
	EXPECT_EQ(pieces[4].middle(), test::origin(chunk) + glm::dvec2(64.0, 192.0));
	EXPECT_EQ(pieces[1].inChunkBy(0.5, 0.25, {-3.0, 4.0}), test::origin(chunk) + glm::dvec2(189.0, 36.0));
	EXPECT_EQ(pieces[3].inChunkBy(1.0, 0.0, {5.0, -5.0}).chunk(), chunk) << "past the chunk's corner it stays by it";
}

TEST_F(SmallSheetTest, ACellsNumberInItsChunkIsItsOwn) {
	const WorldGrid&		sheet = WorldGrid::active();
	const CellSize			eightMeters = *CellSize::fromMillimeters(8'000);
	std::set<std::uint32_t> numbers;
	for (double south = 4.0; south < kChunkSize; south += 8.0) {
		for (double east = 4.0; east < kChunkSize; east += 8.0) {
			const std::uint32_t number = sheet.cellInChunk(at(east - kChunkSize, south - kChunkSize), eightMeters);
			EXPECT_EQ(number, sheet.cellInChunk(at(east - kChunkSize + 3.9, south - kChunkSize - 3.9), eightMeters));
			numbers.insert(number);
		}
	}
	EXPECT_EQ(numbers.size(), 64U * 64U);
}

TEST_F(SmallSheetTest, ABoxIsTakenIntoAChunksAxesOverTheSeam) {
	const WorldGrid& sheet = WorldGrid::active();
	const BoxInChunk box = sheet.boxInChunk(test::chunkAt(0, 0), at(-3.0, 7.0), {10.0F, 2.0F});
	EXPECT_EQ(box.around.low, glm::dvec2(-3.0, 7.0));
	EXPECT_EQ(box.around.size, glm::dvec2(10.0, 2.0));
	const MeterBox beside = sheet.boxRound(at(-1.0, 1.0).chunk(), test::chunkAt(0, 0));
	EXPECT_EQ(beside.low, glm::dvec2(-512.0, 0.0));
	EXPECT_EQ(beside.size, glm::dvec2(512.0));
}

TEST(WorldGrid, CellsBetweenTwoCirclesAreThoseTheNarrowerMisses) {
	const WorldGrid		   sheet = WorldGrid::wrappingSheet(256, 4);
	const WorldGrid::Scope scope(sheet);
	const CellSize		   sixteenMeters = *CellSize::fromMillimeters(16'000);
	const WorldPoint	   from = WorldPoint::fromCorner(test::chunkAt(0, 0), glm::dvec2(3.0, 20.0)); // by the seam
	std::vector<WorldCell> narrow;
	std::vector<WorldCell> between;
	std::vector<WorldCell> wide;
	sheet.cellsNear(from, 32.0F, sixteenMeters, narrow);
	sheet.cellsBetween(from, 32.0F, 64.0F, sixteenMeters, between);
	sheet.cellsNear(from, 64.0F, sixteenMeters, wide);
	EXPECT_FALSE(between.empty());
	std::vector<WorldCell> both = narrow;
	both.insert(both.end(), between.begin(), between.end());
	std::ranges::sort(both);
	std::ranges::sort(wide);
	EXPECT_EQ(both, wide);
}

TEST(BoxInChunk, ATurnedBoxHoldsWhatIsInItAndNotItsSurroundings) {
	const double	 half = std::sqrt(0.5);
	const BoxInChunk box{.corner = {100.0, 100.0}, .east = {half, half}, .south = {-half, half}, .size = {10.0F, 2.0F}, .around = {}, .isTurned = true};
	EXPECT_TRUE(box.holds({105.0, 106.0}));
	EXPECT_FALSE(box.holds({105.0, 101.0})) << "north of it, though in the box round it";
}

TEST_F(SmallSheetTest, AChunksFrameReachesPlacesBeyondItOverTheSeam) {
	const WorldGrid& sheet = WorldGrid::active();
	EXPECT_EQ(sheet.metersFromCorner(ChunkCoordinate(Sheet::Main, 0, 0), at(-3.0, 520.0)), glm::dvec2(-3.0, 520.0));
	EXPECT_EQ(sheet.metersToChunk(ChunkCoordinate(Sheet::Main, 0, 0), at(-3.0, 516.0)), 5.0);
	EXPECT_EQ(sheet.metersToChunk(ChunkCoordinate(Sheet::Main, 0, 0), at(3.0, 500.0)), 0.0);
}

TEST_F(SmallSheetTest, AChunksOutlineRunsRoundItsCorners) {
	EXPECT_EQ(WorldGrid::active().outline(at(-3.0, 520.0).chunk()), (PointRing{at(-512.0, 512.0), at(0.0, 512.0), at(0.0, 1024.0), at(-512.0, 1024.0)}));
}

TEST_F(SmallSheetTest, AChunkIsFoundByItsBandAndNumber) {
	const WorldGrid& sheet = WorldGrid::active();
	EXPECT_EQ(at(10.0, -10.0).chunk().band(), 0) << "the first band north of the equator";
	EXPECT_EQ(at(10.0, 10.0).chunk().band(), -1);
	for (const WorldPoint& point : {at(10.0, -700.0), at(-10.0, 700.0)}) {
		const ChunkCoordinate chunk = point.chunk();
		EXPECT_EQ(sheet.chunkNamed(chunk.band(), chunk.number()), chunk);
	}
	EXPECT_EQ(chunkText(at(600.0, -700.0).chunk()), "1,1");
	EXPECT_FALSE(sheet.chunkNamed(0, test::kSmallSheetColumns).has_value());
	EXPECT_FALSE(sheet.chunkNamed(test::kSmallSheetRows, 0).has_value());
}

TEST_F(SmallSheetTest, CellsNearWrapAcrossTheSeam) {
	const CellSize				 sixteenMeters = *CellSize::fromMillimeters(16'000);
	std::vector<WorldCell>		 cells;
	WorldGrid::active().cellsNear(at(-1.0, 8.0), 2.0F, sixteenMeters, cells);
	EXPECT_EQ(cells, (std::vector{WorldGrid::active().cell(at(-8.0, 8.0), sixteenMeters), WorldGrid::active().cell(at(8.0, 8.0), sixteenMeters)}));
}

TEST_F(SmallSheetTest, BoxCoveringWalksColumnsFromTheLowCornerAcrossTheSeam) {
	const CellSize				 sixteenMeters = *CellSize::fromMillimeters(16'000);
	const std::vector<WorldCell> cells = WorldGrid::active().cellsCovering(at(-17.0, -1.0), glm::dvec2(17.0, 16.0), sixteenMeters);
	// Both edges count: x from -17 to 0 touches three columns, y from -1 to 15 two rows; columns outer, from the low corner's.
	std::vector<WorldCell> expected;
	for (const double east : {-24.0, -8.0, 8.0}) {
		for (const double south : {-8.0, 8.0}) {
			expected.push_back(WorldGrid::active().cell(at(east, south), sixteenMeters));
		}
	}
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

	const double						 southEdge = test::kSmallSheetRows * kChunkMeters;
	const std::vector<ChunkCoordinate> atEdge = WorldGrid::active().chunksCovering(at(10.0, southEdge - 10.0), glm::dvec2(1.0, 100.0));
	ASSERT_EQ(atEdge.size(), 1U);
	EXPECT_EQ(atEdge.front().row(), test::kSmallSheetRows - 1);
}

TEST_F(SmallSheetTest, LeavesAndTheEdgeClampAtTheLastRow) {
	const double	 southEdge = test::kSmallSheetRows * kChunkMeters;
	const WorldPoint nearEdge = at(100.0, southEdge - 1.0);

	EXPECT_FALSE(WorldGrid::active().leaves(nearEdge, glm::vec2(0.0F, 0.5F)));
	EXPECT_TRUE(WorldGrid::active().leaves(nearEdge, glm::vec2(0.0F, 1.0F)));
	EXPECT_TRUE(WorldGrid::active().leaves(nearEdge, glm::dvec2(0.0, 5.0)));
	EXPECT_FALSE(WorldGrid::active().leaves(at(-1.0, 0.0), glm::vec2(5.0F, 0.0F)));

	const WorldPoint clamped = nearEdge + glm::vec2(0.0F, 5.0F);
	EXPECT_EQ(clamped.chunk().row(), test::kSmallSheetRows - 1);
	EXPECT_DOUBLE_EQ(offsetExact(nearEdge, clamped).y, 0.999999999);
	EXPECT_EQ(clamped + glm::vec2(0.0F, 1.0F), clamped);

	const WorldPoint northEdge = at(100.0, -southEdge) + glm::vec2(0.0F, -3.0F);
	EXPECT_EQ(northEdge.chunk().row(), -test::kSmallSheetRows);
	EXPECT_EQ(northEdge.metersFromCorner().y, 0.0);
	EXPECT_FALSE(WorldGrid::active().leaves(northEdge, glm::vec2(0.0F, 0.0F)));
	EXPECT_TRUE(WorldGrid::active().leaves(northEdge, glm::vec2(0.0F, -0.001F)));
}

TEST(WorldGridPlanetTest, KeepsNanometersFarFromTheSheetZero) {
	WorldGrid::Scope	   grid{WorldGrid::planet(worldgen::kEarthRadiusMeters).value()};
	const test::TestPoints at{test::origin()};
	const WorldPoint	   far = at(10'000'000.0, -5'000'000.0);
	const WorldPoint	   nudged = far + glm::dvec2(1e-9, -1e-9);

	EXPECT_NE(far, nudged);
	EXPECT_EQ(offsetExact(far, nudged), glm::dvec2(1e-9, -1e-9));
	EXPECT_EQ(offsetExact(at(0.0, 0.0), far), glm::dvec2(10'000'000.0, -5'000'000.0));
	EXPECT_EQ(far.chunk(), ChunkCoordinate(Sheet::Main, 19'531, -9'766));

	const Frame frame = Frame::at(far);
	EXPECT_NEAR(frame.metersExact(nudged).x - frame.metersExact(far).x, 1e-9, 1e-13);
	EXPECT_EQ(frame.point(frame.millimeters(far)), far);
}
