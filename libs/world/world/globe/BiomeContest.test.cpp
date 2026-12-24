#include "BiomeContest.h"
#include "GroundAmounts.h"
#include "GroundSamples.test.h"
#include "GroundTestWorld.h"
#include "MeshSlope.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

using geometry::globe::Planet;
using namespace world::globe;

namespace {

	// `side` points of `side` rows, from a point of a larger window up and east.
	MeshWindow squareFrom(const GroundMesh& mesh, const MeshPoint& corner, std::int64_t side) {
		const double				 turn = static_cast<double>(corner.index) / static_cast<double>(mesh.rows().pointsIn(corner.row));
		std::vector<MeshWindow::Run> runs;
		for (std::int64_t row = corner.row; row < corner.row + side; ++row) {
			const std::int64_t points = mesh.rows().pointsIn(row);
			runs.push_back({.first = std::llround(turn * static_cast<double>(points)), .count = side, .points = points});
		}
		return {corner.row, std::move(runs)};
	}

	// How far into the ground of a biome a point is, as far as amounts tell. The window may have none of it, or nothing else.
	float metersInto(const std::vector<BiomeRegions::Region>& regions, world::Biome biome, std::size_t number) {
		const auto found = std::ranges::find(regions, &groundRulesOf(biome), &BiomeRegions::Region::rules);
		if (found == regions.end()) {
			return -kAmountMeters;
		}
		return found->meters.empty() ? kAmountMeters : std::clamp(found->meters[number], -kAmountMeters, kAmountMeters);
	}

	float metersIntoSea(const BiomeRegions& regions, std::size_t number) {
		return regions.sea.empty() ? (regions.allWater ? kFarthestFromEdge : -kFarthestFromEdge) : regions.sea[number];
	}

} // namespace

// A chunk sees biomes its neighbour doesn't, a few hundred metres from the points they share. So a small window has to tell the
// same of its points as a large one round it. Most often it didn't on a river's bed, under the edge between two lands.
TEST(BiomeContestTests, EdgesDependOnThePlaceAlone) {
	const Planet	   planet(geometry::globe::testing::kEarthRadiusMillimeters / 10);
	const GroundChunks chunks(planet);
	const GroundMesh&  mesh = chunks.mesh();
	using enum worldgen::Biome;
	constexpr std::array				kBiomes = {TemperateWetland, Ocean, TemperateDeciduousForest, TemperateGrassland, HotDesert};
	const worldgen::globe::PlanetBiomes planetBiomes(test_support::makeWorld(planet, 256, [&](worldgen::TileId tile) {
		return kBiomes[(tile * 2'654'435'761U >> 8U) % kBiomes.size()];
	}));

	std::mt19937_64 random(1655);
	int				windows = 0;
	while (windows < 100) {
		const auto		band = static_cast<std::int32_t>(random() % static_cast<std::uint64_t>(chunks.lastBand() / 2));
		const ChunkName name{
			.band = band, .number = static_cast<std::int32_t>(random() % static_cast<std::uint64_t>(chunks.chunksIn(band)))
		};
		// Two lands meet in its middle, and there is a wetland in a corner.
		const worldgen::globe::BiomeShares middle = planetBiomes.at(test_support::directionOfMiddle(chunks, name));
		const auto						   corner = planetBiomes.at(directionOf(mesh.place(chunks.border(name).front())));
		if (middle.all().size() != 2 ||
			std::ranges::any_of(middle.all(), [](const auto& entry) { return world::isBiomeWater(entry.biome); }) ||
			corner.of(TemperateWetland) == 0.0F) {
			continue;
		}
		const MeshWindow	   large = chunks.window(name, 6);
		const BiomeRegions	   all = biomeRegions({.mesh = mesh, .window = large, .planet = planetBiomes});
		constexpr std::int64_t kSide = 32;
		for (int i = 0; i < 20; ++i) {
			const std::int64_t	   row = large.firstRow() + static_cast<std::int64_t>(random() % (kBandRows - kSide));
			const MeshWindow::Run& run = large.run(row);
			const std::int64_t	   east = kSide + static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(run.count - 3 * kSide));
			const MeshWindow	   small = squareFrom(mesh, {.row = row, .index = (run.first + east) % run.points}, kSide);
			const BiomeRegions	   some = biomeRegions({.mesh = mesh, .window = small, .planet = planetBiomes});
			if (some.land.size() < 2 || !some.water.empty()) {
				continue;
			}
			++windows;
			for (std::int64_t inner = row + 1; inner < row + kSide - 1; ++inner) {
				for (std::int64_t step = 1; step < kSide - 1; ++step) {
					const std::int64_t index = (small.run(inner).first + step) % small.run(inner).points;
					const std::size_t  here = small.number({.row = inner, .index = index});
					const std::size_t  there = large.number({.row = inner, .index = index});
					SCOPED_TRACE(::testing::Message() << "row " << inner << " index " << index);
					const float sea = metersIntoSea(all, there);
					ASSERT_EQ(metersIntoSea(some, here), sea);
					ASSERT_EQ(
						metersInto(some.water, world::Biome::TemperateWetland, here),
						metersInto(all.water, world::Biome::TemperateWetland, there)
					);
					// Out at sea there is no land to tell apart.
					for (const world::Biome land :
						 {world::Biome::TemperateDeciduousForest, world::Biome::TemperateGrassland, world::Biome::HotDesert}) {
						ASSERT_TRUE(sea == kFarthestFromEdge || metersInto(some.land, land, here) == metersInto(all.land, land, there));
					}
				}
			}
		}
	}
}
