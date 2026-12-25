#include "GroundAmounts.h"

#include "BiomeContest.h"
#include "GroundEdges.h"
#include "GroundSamples.test.h"
#include "GroundSpecks.h"
#include "GroundTestWorld.h"
#include "MeshSlope.h"
#include "WaterDepth.h"

#include <glm/geometric.hpp>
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

// A line of one ground a point wide in another ends in a single point at both ends. Those go, and the rest stays.
TEST(GroundAmountsTests, AThornLosesItsPoint) {
	const Planet	   planet(geometry::globe::testing::kEarthRadiusMillimeters);
	const GroundChunks chunks(planet);
	const MeshWindow   window = chunks.window({.band = 5, .number = 5});
	constexpr std::size_t kLength = 10;
	GroundCover			  cover{
				  .amounts = std::vector<std::uint8_t>(window.size() * kGroundSurfaces.size(), 0),
				  .here = std::vector<std::uint8_t>(window.size(), 0),
				  .toEdge = std::vector<float>(window.size(), kAmountMeters),
	  };
	for (std::size_t point = 0; point < window.size(); ++point) {
		cover.amounts[point * kGroundSurfaces.size()] = 255;
	}
	const MeshWindow::Run& row = window.run((window.firstRow() + window.lastRow()) / 2);
	const std::size_t	   first = row.offset + static_cast<std::size_t>(row.count / 2);
	for (std::size_t point = first; point < first + kLength; ++point) {
		cover.here[point] = 1;
		cover.toEdge[point] = 0.5F;
		cover.amounts[point * kGroundSurfaces.size()] = amountOf(0.5F, false);
		cover.amounts[point * kGroundSurfaces.size() + 1] = amountOf(0.5F, true);
	}
	std::vector<std::uint8_t> expected = cover.here;
	expected[first] = 0;
	expected[first + kLength - 1] = 0;
	dropSpecks(cover, chunks.mesh(), window);
	EXPECT_EQ(cover.here, expected);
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

// Each water is told on its own: one well inside another changes nothing.
TEST(GroundAmountsTests, OneWaterDoesntHideAnother) {
	const Planet	   planet(geometry::globe::testing::kEarthRadiusMillimeters);
	const GroundChunks chunks(planet);
	const ChunkName	   name{.band = 5, .number = 5};
	const MeshWindow   window = chunks.window(name);
	const auto		   inner = test_support::makeRiver({.planet = planet, .middle = chunks.frame(name).origin(), .lengthMeters = 30.0});
	const auto		   outer = test_support::makeRiver({.planet = planet, .middle = chunks.frame(name).origin(), .widthMeters = 34.0});
	auto			   both = inner;
	both.insert(both.end(), outer.begin(), outer.end());
	EXPECT_EQ(waterDepth(chunks.mesh(), window, both), waterDepth(chunks.mesh(), window, outer));
}

// Wide in one place, narrow in another, and none in a third, where the ground beyond comes down to the water.
TEST(GroundAmountsTests, MudIsNoEvenRibbon) {
	const Planet						planet(geometry::globe::testing::kEarthRadiusMillimeters);
	const GroundChunks					chunks(planet);
	const worldgen::globe::PlanetBiomes uniform(test_support::makeUniform(planet, worldgen::Biome::HotDesert));
	const MeshWindow					window = chunks.window({.band = 5, .number = 5});
	const BiomeRegions					regions = biomeRegions({.mesh = chunks.mesh(), .window = window, .planet = uniform});
	const auto							shareOfMud = [&](float metersFromWater) {
		 const std::vector<float> depth(window.size(), -metersFromWater);
		 const GroundCover cover = groundCover({.mesh = chunks.mesh(), .window = window, .biomes = regions, .depth = depth, .worldSeed = 1});
		 return static_cast<double>(std::ranges::count(cover.here, std::uint8_t{0})) / static_cast<double>(window.size());
	};
	EXPECT_GT(shareOfMud(0.0F), 0.6);
	EXPECT_LT(shareOfMud(0.0F), 0.9);
	EXPECT_NEAR(shareOfMud(2.0F), 0.5, 0.15);
	EXPECT_GT(shareOfMud(3.0F), 0.15);
	EXPECT_EQ(shareOfMud(4.0F), 0.0);

	// Under 1.5 m of water the mud ends 1.5 m further out, or sooner towards the bank where it is narrow.
	const std::vector<float> depth(window.size(), 1.5F);
	const GroundCover cover = groundCover({.mesh = chunks.mesh(), .window = window, .biomes = regions, .depth = depth, .worldSeed = 1});
	std::size_t		  thinner = 0;
	for (std::size_t point = 0; point < window.size(); ++point) {
		const float meters = metersOf(cover.amounts[point * kGroundSurfaces.size()]);
		thinner += meters > 0.0F && meters < 1.3F ? 1 : 0;
	}
	EXPECT_GT(static_cast<double>(thinner) / static_cast<double>(window.size()), 0.06);
}

// Land that the sea only nearly covers is no shore.
TEST(GroundAmountsTests, MudHasWaterNearIt) {
	const Planet						planet(geometry::globe::testing::kEarthRadiusMillimeters);
	const GroundChunks					chunks(planet);
	const GroundMesh&					mesh = chunks.mesh();
	const worldgen::globe::PlanetBiomes shores(test_support::makeWorld(planet, 64, [](worldgen::TileId tile) {
		return tile % 2 == 0 ? worldgen::Biome::Ocean : worldgen::Biome::TemperateGrassland;
	}));
	std::int64_t						muddy = 0;
	std::int64_t						dry = 0;
	for (std::int32_t band = 5; band < 9; ++band) {
		const ChunkName	   name = test_support::nextShoreChunk(chunks, shores, {.band = band * 1000, .number = 5});
		const MeshWindow   window = chunks.window(name, kGroundEdgeMeters);
		const BiomeRegions regions = biomeRegions({.mesh = mesh, .window = window, .planet = shores});
		ASSERT_FALSE(regions.sea.empty());
		const GroundCover cover = groundCover({.mesh = mesh, .window = window, .biomes = regions, .depth = regions.sea, .worldSeed = 1});
		const MeshWindow  own = chunks.window(name);
		for (std::int64_t row = own.firstRow(); row <= own.lastRow(); ++row) {
			own.eachIn(row, [&](std::int64_t index, double turn, std::size_t) {
				if (cover.here[window.number({.row = row, .index = index})] != 0) {
					return;
				}
				++muddy;
				const glm::dvec3 spot = mesh.row(row).spot(index);
				bool			 hasWater = false;
				for (std::int64_t beside = row - 5; beside <= row + 5 && !hasWater; ++beside) {
					const GroundMesh::Row there = mesh.row(beside);
					const auto			  middle = std::llround(turn * static_cast<double>(there.points()));
					for (std::int64_t near = middle - 5; near <= middle + 5 && !hasWater; ++near) {
						const MeshPoint point{.row = beside, .index = there.wrapped(near)};
						hasWater = regions.sea[window.number(point)] >= 0.0F && glm::length(there.spot(point.index) - spot) <= 4.5;
					}
				}
				dry += hasWater ? 0 : 1;
			});
		}
	}
	EXPECT_GT(muddy, 2000);
	EXPECT_EQ(dry, 0);
}

// Where a biome ends, its patches don't.
TEST(GroundAmountsTests, PatchesAreTheSameUpToABiomesEnd) {
	const Planet						planet(geometry::globe::testing::kEarthRadiusMillimeters);
	const GroundChunks					chunks(planet);
	const worldgen::globe::PlanetBiomes uniform(test_support::makeUniform(planet, worldgen::Biome::TemperateGrassland));
	const MeshWindow					window = chunks.window({.band = 5, .number = 5});
	BiomeRegions						regions = biomeRegions({.mesh = chunks.mesh(), .window = window, .planet = uniform});
	const auto							read = [&] {
		 return groundCover({.mesh = chunks.mesh(), .window = window, .biomes = regions, .depth = {}, .worldSeed = 1}).amounts;
	};
	const std::vector<std::uint8_t> whole = read();
	std::vector<float>&				meters = regions.land.front().meters;
	meters.assign(window.size(), kFarthestFromEdge);
	for (std::size_t number = 0; number < meters.size(); ++number) {
		meters[number] = number % 97 < 40 ? -kFarthestFromEdge : kFarthestFromEdge;
	}
	const std::vector<std::uint8_t> cut = read();
	std::int64_t					differing = 0;
	for (std::size_t i = 0; i < whole.size(); ++i) {
		differing += meters[i / kGroundSurfaces.size()] > 0.0F && whole[i] != cut[i] ? 1 : 0;
	}
	EXPECT_EQ(differing, 0);
}
