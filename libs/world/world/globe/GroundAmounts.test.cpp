#include "GroundAmounts.h"

#include "BiomeContest.h"
#include "GroundSamples.test.h"
#include "GroundTestWorld.h"
#include "WaterDepth.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>

using geometry::globe::Planet;
using namespace world::globe;

// A wave read between points further apart loses its peaks, and the rarest patches with them. That showed as patches on every
// other row.
TEST(GroundAmountsTests, RarePatchesDontFollowTheMesh) {
	const Planet	   planet(geometry::globe::testing::kEarthRadiusMillimeters);
	const GroundChunks chunks(planet);
	const auto		   check = [&](worldgen::Biome biome, world::Surface rare) {
		const worldgen::globe::PlanetBiomes uniform(test_support::makeUniform(planet, biome));
		const auto		   ground = static_cast<std::size_t>(std::ranges::find(kGroundSurfaces, rare) - kGroundSurfaces.begin());
		std::array<int, 2> byRow{};
		std::array<int, 2> byIndex{};
		for (std::int32_t number = 0; number < 12; ++number) {
			const MeshWindow   window = chunks.window({.band = 3 * number, .number = 1000 * number});
			const BiomeRegions regions = biomeRegions({.mesh = chunks.mesh(), .window = window, .planet = uniform});
			const GroundCover  cover = groundCover(
				 {.mesh = chunks.mesh(), .window = window, .biomes = regions, .depth = {}, .worldSeed = static_cast<std::uint64_t>(number)}
			 );
			for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
				window.eachIn(row, [&](std::int64_t index, double, std::size_t point) {
					if (cover.here[point] == ground) {
						++byRow[static_cast<std::size_t>(row % 2)];
						++byIndex[static_cast<std::size_t>(index % 2)];
					}
				});
			}
		}
		EXPECT_GT(byRow[0], 1500);
		EXPECT_NEAR(static_cast<double>(byRow[0]) / byRow[1], 1.0, 0.08);
		EXPECT_NEAR(static_cast<double>(byIndex[0]) / byIndex[1], 1.0, 0.08);
	};
	check(worldgen::Biome::ArcticTundra, world::Surface::Rock);
	check(worldgen::Biome::TemperateGrassland, world::Surface::Dirt);
}

// Water with no shore near a window is either round all of it or nowhere in it.
TEST(GroundAmountsTests, FarShoresGiveOneDepth) {
	const Planet	   planet(geometry::globe::testing::kEarthRadiusMillimeters);
	const GroundChunks chunks(planet);
	const ChunkName	   name{.band = chunks.lastBand() / 2, .number = 5};
	const MeshWindow   window = chunks.window(name);
	const auto		   pond = [&](const glm::dvec2& middle, double radius) {
		const geometry::globe::Frame frame = chunks.frame(name);
		geometry::globe::GroundPatch out{.loops = {{}}};
		for (const glm::dvec2& corner : {glm::dvec2(1.0, 0.0), glm::dvec2(0.0, -1.0), glm::dvec2(-1.0, 0.0), glm::dvec2(0.0, 1.0)}) {
			out.loops.front().push_back(frame.toPlace(middle + corner * radius));
		}
		return out;
	};
	const auto far = pond({5000.0, 0.0}, 20.0);
	EXPECT_EQ(waterDepth(chunks.mesh(), window, std::vector{far}), std::vector<float>(window.size(), -kWaterDepthReach));
	EXPECT_EQ(
		waterDepth(chunks.mesh(), window, std::vector{far, pond({0.0, 0.0}, 2000.0)}), std::vector<float>(window.size(), kWaterDepthReach)
	);
}
