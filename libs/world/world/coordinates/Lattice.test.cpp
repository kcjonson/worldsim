#include "world/coordinates/Lattice.h"

#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <worldgen/data/PhysicalConstants.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>

using namespace world;

namespace {

	constexpr std::int64_t kPerMeter = 1'000'000'000;
	constexpr std::int64_t kPerChunk = 512 * kPerMeter;

	std::int64_t meters(double value) {
		return static_cast<std::int64_t>(std::llround(value * static_cast<double>(kPerMeter)));
	}

	const WorldGrid kSmallSheet = test::smallWrappingSheet();
	const std::int64_t kSmallWidth = std::int64_t{test::kSmallSheetColumns} * kPerChunk;

} // namespace

TEST(LatticeTest, LandingLaidCellsAreTheNominalSizeFromZero) {
	const Lattice lattice = WorldGrid::landingLaid().lattice(12.0);
	EXPECT_EQ(lattice.cellsAround(), 0);
	EXPECT_EQ(lattice.column(meters(25.0)), (LatticeAxis{.cell = 2, .remainderMeters = 1.0}));
	EXPECT_EQ(lattice.column(meters(-1.0)), (LatticeAxis{.cell = -1, .remainderMeters = 11.0}));
	EXPECT_EQ(lattice.row(meters(-24.0)), (LatticeAxis{.cell = -2, .remainderMeters = 0.0}));
	EXPECT_EQ(lattice.wrapColumn(-7), -7);
	EXPECT_EQ(lattice.cellMetersEast(), 12.0);
	EXPECT_EQ(lattice.cellMetersNorth(), 12.0);
}

// The integer split gives what the float generation code took from whole metres: the cell is
// floor(metres / size) and the remainder whole metres, at any distance from the landing.
TEST(LatticeTest, LandingLaidMatchesTheWholeMeterSplitFarOut) {
	const Lattice		 lattice = WorldGrid::landingLaid().lattice(96.0);
	const std::int64_t	 farMeters = -3'000'017;
	const LatticeAxis	 axis = lattice.column(farMeters * kPerMeter);
	const std::int64_t	 cell = farMeters / 96 - (farMeters % 96 != 0 ? 1 : 0);
	EXPECT_EQ(axis.cell, cell);
	EXPECT_EQ(axis.remainderMeters, static_cast<double>(farMeters - cell * 96));
}

TEST(LatticeTest, ASizeThatDividesTheWidthWrapsAsItIs) {
	const Lattice lattice = kSmallSheet.lattice(16.0);
	EXPECT_EQ(lattice.cellsAround(), kSmallWidth / (16 * kPerMeter));
	EXPECT_EQ(lattice.cellMetersEast(), 16.0);
	EXPECT_EQ(lattice.column(meters(-0.5)), (LatticeAxis{.cell = lattice.cellsAround() - 1, .remainderMeters = 15.5}));
	EXPECT_EQ(lattice.column(kSmallWidth + meters(17.0)), lattice.column(meters(17.0)));
	EXPECT_EQ(lattice.wrapColumn(lattice.cellsAround()), 0);
	EXPECT_EQ(lattice.wrapColumn(-1), lattice.cellsAround() - 1);
}

TEST(LatticeTest, AnyOtherSizeTakesTheNearestWholeCountAround) {
	const Lattice lattice = kSmallSheet.lattice(380.0);
	const double  widthMeters = static_cast<double>(kSmallWidth) / static_cast<double>(kPerMeter);
	EXPECT_EQ(lattice.cellsAround(), std::llround(widthMeters / 380.0));
	EXPECT_DOUBLE_EQ(lattice.cellMetersEast(), widthMeters / static_cast<double>(lattice.cellsAround()));
	EXPECT_EQ(lattice.cellMetersNorth(), 380.0);

	// The last cell ends at the wrap and the first starts there.
	const LatticeAxis justBefore = lattice.column(kSmallWidth - 1);
	EXPECT_EQ(justBefore.cell, lattice.cellsAround() - 1);
	EXPECT_NEAR(justBefore.remainderMeters, lattice.cellMetersEast(), 1e-6);
	EXPECT_EQ(lattice.column(kSmallWidth), (LatticeAxis{.cell = 0, .remainderMeters = 0.0}));
	EXPECT_EQ(lattice.column(-1).cell, lattice.cellsAround() - 1);

	// Cell edges sit at whole multiples of the east-west size.
	const LatticeAxis tenth = lattice.column(meters(10.0 * lattice.cellMetersEast() + 1.0));
	EXPECT_EQ(tenth.cell, 10);
	EXPECT_NEAR(tenth.remainderMeters, 1.0, 1e-6);
}

TEST(LatticeTest, AClosingMultipleRoundsTheCountToIt) {
	EXPECT_EQ(kSmallSheet.lattice(30.0, 10).cellsAround() % 10, 0);
	EXPECT_EQ(kSmallSheet.lattice(7.0, 25).cellsAround() % 25, 0);
	// A size that divides the width but not into the multiple is rounded like any other.
	EXPECT_EQ(kSmallSheet.lattice(16.0, 25).cellsAround() % 25, 0);
	EXPECT_EQ(kSmallSheet.lattice(16.0, 2).cellsAround(), kSmallWidth / (16 * kPerMeter));
}

TEST(LatticeTest, TheCountIsCloseToNominalOnAPlanet) {
	const std::optional<WorldGrid> earth = WorldGrid::planet(worldgen::kEarthRadiusMeters);
	ASSERT_TRUE(earth.has_value());
	const double widthMeters = static_cast<double>(earth->widthNanometers()) / static_cast<double>(kPerMeter);
	for (const double nominal : {380.0, 113.0, 30.0, 12.0}) {
		const Lattice lattice = earth->lattice(nominal);
		EXPECT_LE(std::abs(lattice.cellMetersEast() - nominal) / nominal, nominal / (2.0 * widthMeters) + 1e-12) << nominal;
	}
}

TEST(LatticeTest, TheWidestSheetSplitsWithoutOverflow) {
	const std::optional<WorldGrid> largest = WorldGrid::planet(10.0 * worldgen::kEarthRadiusMeters);
	ASSERT_TRUE(largest.has_value());
	const Lattice	  lattice = largest->lattice(0.7);
	const LatticeAxis last = lattice.column(largest->widthNanometers() - 1);
	EXPECT_EQ(last.cell, lattice.cellsAround() - 1);
	EXPECT_GE(last.remainderMeters, 0.0);
	EXPECT_LT(last.remainderMeters, lattice.cellMetersEast());
}

TEST(LatticeTest, AChunkOriginAndAnOffsetGiveTheSameAsTheSheetPlace) {
	const Lattice		  lattice = kSmallSheet.lattice(380.0);
	const ChunkCoordinate chunk(Sheet::Main, test::kSmallSheetColumns - 1, -3);
	const LatticePlace	  origin = lattice.chunkOrigin(chunk);
	EXPECT_EQ(origin.column, lattice.column(std::int64_t{chunk.column()} * kPerChunk));
	EXPECT_EQ(origin.row, lattice.row(std::int64_t{chunk.row()} * kPerChunk));
	// An offset that reaches past the chunk, across the wrap.
	const LatticePlace past = lattice.at(chunk, meters(600.0), meters(5.0));
	EXPECT_EQ(past.column, lattice.column(meters(88.0)));
	EXPECT_EQ(past.row, lattice.row(std::int64_t{chunk.row()} * kPerChunk + meters(5.0)));
}
