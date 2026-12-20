// The planet sheet's noise forms: they read gradient noise's field where the cell keeps its size, and close round
// the seam.

#include "world/chunk/LatticeNoise.h"
#include "world/chunk/TerrainPolygonBuilderDetail.h"
#include "world/coordinates/Nanometers.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"
#include "world/generation/GroveField.h"

#include <random/HashNoise.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>

namespace world {

	namespace {
		constexpr std::int64_t kMeter = nanometers::kPerMeter;
		constexpr uint32_t	   kSeed = 0x5EED1234U;

		// The smallest wrapping sheet, 256 chunks around (131072 m), which 4 m and 51.2 m cells divide
		// (closing 8 and 10).
		WorldGrid smallSheet() {
			return WorldGrid::wrappingSheet(256, 4);
		}
	} // namespace

	// A cell west of the seam is gradient noise's cell at its wrapped column; the last column's east corner is the
	// first column's, which gradient noise's cell doesn't know, so it is left out here.
	TEST(LatticeNoise, PairCellIsGradientNoiseAtItsWrappedColumn) {
		constexpr std::int64_t kCellsAround = 5042;
		for (const int32_t column : {-3, -2, 0, 1, 2}) {
			const auto					wrapped = static_cast<int32_t>(column < 0 ? column + kCellsAround : column);
			const foundation::NoisePair expected = foundation::gradientNoise2PairCell(wrapped, 7, 0.3F, 0.8F, kSeed);
			const foundation::NoisePair got = wrappedPairCell(column, 7, 0.3F, 0.8F, kSeed, kCellsAround);
			EXPECT_EQ(got.first, expected.first);
			EXPECT_EQ(got.second, expected.second);
		}
	}

	TEST(LatticeNoise, FractalNoiseReadsTheLandingFieldWhereTheCellKeepsItsSize) {
		const Lattice lattice = smallSheet().lattice(4.0, 8);
		ASSERT_EQ(lattice.cellMetersEast(), 4.0);
		for (int i = 0; i < 40; ++i) {
			const std::int64_t x = (17 + 31 * i) * kMeter / 10;
			const std::int64_t y = (-90 + 23 * i) * kMeter / 10;
			const float		   landing = foundation::fractalNoise2(
				   static_cast<float>(static_cast<double>(x) / kMeter / 4.0),
				   static_cast<float>(static_cast<double>(y) / kMeter / 4.0),
				   kSeed,
				   4,
				   2.0F,
				   0.5F
			   );
			EXPECT_NEAR(latticeFractalNoise(lattice, x, y, kSeed, 4, 0.5F), landing, 1e-4F) << i;
		}
	}

	TEST(LatticeNoise, FractalNoiseClosesRoundTheSheet) {
		const WorldGrid	   sheet = smallSheet();
		const Lattice	   lattice = sheet.lattice(26.0, 2); // 131072 / 26 is not whole: the lattice takes 5042 cells
		const std::int64_t width = sheet.widthNanometers();
		for (int i = 0; i < 20; ++i) {
			const std::int64_t y = (i * 37 - 300) * kMeter;
			for (const std::int64_t x : {std::int64_t{0}, 3 * kMeter / 10, 25 * kMeter}) {
				EXPECT_EQ(latticeFractalNoise(lattice, x, y, kSeed, 2, 0.5F), latticeFractalNoise(lattice, x + width, y, kSeed, 2, 0.5F));
			}
			// Either side of the seam, a millimetre apart, the field barely moves.
			const float east = latticeFractalNoise(lattice, kMeter / 2000, y, kSeed, 2, 0.5F);
			const float west = latticeFractalNoise(lattice, width - kMeter / 2000, y, kSeed, 2, 0.5F);
			EXPECT_NEAR(east, west, 1e-3F) << i;
		}
	}

	// The shore noise on the Earth-sized main sheet, whose width 6 m cells divide, reads the float field east of the
	// sheet's zero.
	TEST(LatticeNoise, ShoreNoiseReadsTheFloatFieldWhereTheCellKeepsItsSize) {
		using terrain_detail::NoiseFrame;
		const NoiseFrame	  zero{test::earthSheet(), {Sheet::Main, 0, 0}};
		const NoiseFrame	  zeroEast{test::earthSheet(), {Sheet::Main, 1, 0}};
		const WorldGrid	  sheet = smallSheet();
		const NoiseFrame	  home{sheet, {Sheet::Main, 0, 0}};
		const NoiseFrame	  lapped{sheet, {Sheet::Main, static_cast<int32_t>(sheet.columnsAround()), 0}};
		const std::int64_t chunkMm = static_cast<std::int64_t>(kChunkSize) * TerrainPolygonBuilder::kTileMm;
		for (int i = 0; i < 20; ++i) {
			const geometry::Vec2i64 at{i * 7919 + 1000, i * 104729 % 300000 - 150000};
			const float				expected = foundation::fractalNoise2(
				static_cast<float>(static_cast<double>(at.x) / 1000.0 / 6.0),
				static_cast<float>(static_cast<double>(at.y) / 1000.0 / 6.0),
				kSeed,
				4,
				2.0F,
				TerrainPolygonBuilder::kNoiseGain
			);
			EXPECT_NEAR(terrain_detail::worldNoise(zero, at, 6.0, kSeed, 4), std::clamp(expected, -1.0F, 1.0F), 1e-4F);
			// A chunk's frame reads the same place as chunk (0, 0)'s a chunk further on, and once round the sheet.
			EXPECT_EQ(
				terrain_detail::worldNoise(zeroEast, at, 6.0, kSeed, 4),
				terrain_detail::worldNoise(zero, {at.x + chunkMm, at.y}, 6.0, kSeed, 4)
			);
			EXPECT_EQ(terrain_detail::worldNoise(home, at, 6.0, kSeed, 4), terrain_detail::worldNoise(lapped, at, 6.0, kSeed, 4));
		}
	}

	TEST(LatticeNoise, GroveNoiseClosesRoundTheSheet) {
		const WorldGrid	   sheet = smallSheet();
		const Lattice	   lattice = sheet.lattice(51.2, grove::kClosingMultiple);
		const std::int64_t width = sheet.widthNanometers();
		ASSERT_EQ(lattice.cellsAround(), 2560);
		for (int i = 0; i < 40; ++i) {
			const std::int64_t x = (13 + 37 * i) * kMeter / 4;
			const std::int64_t y = (-200 + 29 * i) * kMeter / 4;
			EXPECT_EQ(grove::warpedNoise(lattice, x, y, kSeed), grove::warpedNoise(lattice, x + width, y, kSeed));
			const float east = grove::warpedNoise(lattice, kMeter / 1000, y, kSeed);
			const float west = grove::warpedNoise(lattice, width - kMeter / 1000, y, kSeed);
			EXPECT_NEAR(east, west, 1e-3F) << i;
		}
	}

} // namespace world
