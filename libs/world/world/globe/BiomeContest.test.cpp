#include "BiomeContest.h"
#include "ChunkGround.h"
#include "GroundSamples.test.h"
#include "GroundTestWorld.h"
#include "MeshSlope.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

using geometry::globe::GroundPatch;
using geometry::globe::Planet;
using namespace world::globe;

namespace {

	// A chunk's own window with an arm out of the middle of each side, so that it sees what is as far as a much wider one does
	// without all the points between.
	MeshWindow withArms(const GroundChunks& chunks, ChunkName name, std::int64_t length) {
		constexpr std::int64_t		 kHalfWidth = 10;
		const MeshWindow			 own = chunks.window(name, kBiomesBeyondMeters);
		const std::int64_t			 middle = (own.firstRow() + own.lastRow()) / 2;
		const MeshWindow::Run&		 across = own.run(middle);
		const double				 turn = static_cast<double>(across.first + across.count / 2) / static_cast<double>(across.points);
		std::vector<MeshWindow::Run> runs;
		for (std::int64_t row = own.firstRow() - length; row <= own.lastRow() + length; ++row) {
			if (row < own.firstRow() || row > own.lastRow()) {
				const std::int64_t points = chunks.mesh().rows().pointsIn(row);
				runs.push_back(
					{.first = std::llround(turn * static_cast<double>(points)) - kHalfWidth, .count = 2 * kHalfWidth, .points = points}
				);
				continue;
			}
			MeshWindow::Run run = own.run(row);
			if (std::abs(row - middle) < kHalfWidth) {
				run.first -= length;
				run.count += 2 * length;
			}
			runs.push_back(run);
		}
		return {own.firstRow() - length, std::move(runs)};
	}

	// A window that has nothing of a ground is all outside it.
	float metersInto(const std::vector<BiomeRegions::Region>& regions, const GroundRules* rules, std::size_t number) {
		for (const BiomeRegions::Region& region : regions) {
			if (region.rules == rules) {
				return region.meters.empty() ? kFarthestFromEdge : region.meters[number];
			}
		}
		return -kFarthestFromEdge;
	}

	// The bed is open water's where a window has no other.
	float metersIntoBed(const BiomeRegions& regions, const GroundRules* rules, std::size_t number) {
		const bool isOpen = regions.water.empty() && rules == &groundRulesOf(world::Biome::Ocean);
		return isOpen ? kFarthestFromEdge : metersInto(regions.water, rules, number);
	}

	float metersIntoSea(const BiomeRegions& regions, std::size_t number) {
		return regions.sea.empty() ? (regions.allWater ? kFarthestFromEdge : -kFarthestFromEdge) : regions.sea[number];
	}

	struct Case {
		ChunkName				 name;
		std::int64_t			 reach = 400; // how far off there is a biome that the chunk's own window hasn't
		std::vector<GroundPatch> water;		  // the whole ground is only made with some, as that takes longest
	};

	std::vector<GroundPatch> deepWater(const GroundChunks& chunks, ChunkName name) {
		const geometry::globe::Frame frame = chunks.frame(name);
		constexpr int				 kCorners = 200;
		GroundPatch					 out{.loops = {{}}};
		for (int i = 0; i < kCorners; ++i) {
			const double angle = -2.0 * std::numbers::pi * i / kCorners;
			out.loops.front().push_back(frame.toPlace(glm::dvec2(std::cos(angle), std::sin(angle)) * 2500.0));
		}
		return {out};
	}

	void expectNoWindow(
		const GroundChunks&				 chunks,
		std::uint32_t					 subdivision,
		std::span<const worldgen::Biome> mix,
		std::span<const Case>			 cases
	) {
		const auto world = test_support::makeWorld(chunks.mesh().planet(), subdivision, [&](worldgen::TileId tile) {
			return mix[(tile * 2'654'435'761U >> 8U) % mix.size()];
		});
		world->params.seed += 2;
		const worldgen::globe::PlanetBiomes biomes(world);
		for (const Case& each : cases) {
			SCOPED_TRACE(::testing::Message() << "band " << each.name.band << " number " << each.name.number);
			const MeshWindow   own = chunks.window(each.name, kBiomesBeyondMeters);
			const MeshWindow   wide = withArms(chunks, each.name, each.reach);
			const BiomeRegions some = biomeRegions({.mesh = chunks.mesh(), .window = own, .planet = biomes});
			const BiomeRegions all = biomeRegions({.mesh = chunks.mesh(), .window = wide, .planet = biomes});
			ASSERT_LT(some.land.size() + some.water.size(), all.land.size() + all.water.size());

			if (!each.water.empty()) {
				const ChunkGroundArgs args{.chunks = chunks, .planet = biomes, .water = each.water, .name = each.name};
				const ChunkGround	  mine = makeChunkGround(args);
				const ChunkGround	  same = makeChunkGround(args, wide);
				EXPECT_TRUE(mine.amounts == same.amounts);
				EXPECT_TRUE(mine.edges == same.edges);
				EXPECT_TRUE(mine.water.shores == same.water.shores);
				EXPECT_TRUE(mine.biomes == same.biomes);
			}

			// Amounts are rounded, and hide what lies under other ground.
			std::int64_t	 differing = 0;
			const MeshWindow points = chunks.window(each.name);
			for (std::int64_t row = points.firstRow(); row <= points.lastRow(); ++row) {
				points.eachIn(row, [&](std::int64_t index, double, std::size_t) {
					const std::size_t here = own.number({.row = row, .index = index});
					const std::size_t there = wide.number({.row = row, .index = index});
					bool			  isSame = metersIntoSea(some, here) == metersIntoSea(all, there) &&
								  some.biomes[some.biomes.size() == 1 ? 0 : here] == all.biomes[all.biomes.size() == 1 ? 0 : there];
					for (const BiomeRegions::Region& land : all.land) {
						isSame = isSame && metersInto(some.land, land.rules, here) == metersInto(all.land, land.rules, there);
					}
					for (const BiomeRegions::Region& bed : all.water) {
						isSame = isSame && metersIntoBed(some, bed.rules, here) == metersIntoBed(all, bed.rules, there);
					}
					differing += isSame ? 0 : 1;
				});
			}
			EXPECT_EQ(differing, 0);
		}
	}

} // namespace

// An amount or an edge comes from the place alone, never from what else the window shows, or neighbours would disagree on their
// border. Each of these chunks has a biome near it that its own window hasn't.
TEST(BiomeContestTests, NothingDependsOnTheWindow) {
	using enum worldgen::Biome;
	constexpr std::array kCoasts = {TemperateWetland, Ocean, TemperateDeciduousForest, TemperateGrassland};
	constexpr std::array kWetlands = {
		Lake, Ocean, TropicalWetland, HotDesert, TemperateWetland, BorealForest, TropicalRainforest, ArcticTundra
	};
	const GroundChunks chunks(Planet(geometry::globe::testing::kEarthRadiusMillimeters / 10));
	const ChunkName	   besideWetland{.band = 137, .number = 6747}; // it has the sea, and the wetland is past its border
	const ChunkName	   dry{.band = 1198, .number = 1935};
	const ChunkName	   besideSea{.band = 35, .number = 3063}; // it has a wetland's bed, and open water's is past its border
	expectNoWindow(
		chunks,
		1024,
		kCoasts,
		std::array{
			Case{.name = besideWetland, .water = deepWater(chunks, besideWetland)},
			Case{.name = dry, .water = test_support::makeRiver({.planet = chunks.mesh().planet(), .middle = chunks.frame(dry).origin()})},
			Case{.name = besideSea, .water = deepWater(chunks, besideSea)},
			Case{.name = {.band = 1083, .number = 3739}}, // all water
		}
	);
	// One biome alone, land and sea.
	const std::array alone = {
		Case{.name = {.band = 862, .number = 949}, .reach = 1200},
		Case{.name = {.band = 442, .number = 6340}, .reach = 1200},
	};
	expectNoWindow(chunks, 256, kCoasts, alone);
	expectNoWindow(chunks, 256, kWetlands, std::array{Case{.name = {.band = 1186, .number = 18}, .reach = 1200}});
}

// Two forests have one ground, so only the biomes tell where one ends. It winds, with islands, as any other edge does.
TEST(BiomeContestTests, BiomesOfOneGroundHaveWavesToo) {
	const Planet						planet(geometry::globe::testing::kEarthRadiusMillimeters);
	const GroundChunks					chunks(planet);
	const worldgen::globe::PlanetBiomes forests(test_support::makeWorld(planet, 64, [](worldgen::TileId tile) {
		return tile % 2 == 0 ? worldgen::Biome::BorealForest : worldgen::Biome::TemperateRainforest;
	}));
	const std::int32_t					band = chunks.lastBand() / 2;
	std::int64_t						rows = 0;
	std::int64_t						changes = 0;
	for (std::int32_t number = 0; number < chunks.chunksIn(band) && rows < 400; ++number) {
		const ChunkName					   name{.band = band, .number = number};
		const worldgen::globe::BiomeShares shares = forests.at(test_support::directionOfMiddle(chunks, name));
		if (std::abs(shares.of(worldgen::Biome::BorealForest) - 0.5F) > 0.02F) {
			continue;
		}
		const MeshWindow   window = chunks.window(name);
		const BiomeRegions regions = biomeRegions({.mesh = chunks.mesh(), .window = window, .planet = forests});
		ASSERT_EQ(regions.biomes.size(), window.size());
		for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
			const MeshWindow::Run& run = window.run(row);
			std::int64_t		   inRow = 0;
			for (std::size_t point = run.offset + 1; point < run.offset + static_cast<std::size_t>(run.count); ++point) {
				inRow += regions.biomes[point] != regions.biomes[point - 1] ? 1 : 0;
			}
			rows += inRow > 0 ? 1 : 0;
			changes += inRow;
		}
	}
	ASSERT_GE(rows, 400);
	EXPECT_GT(static_cast<double>(changes) / static_cast<double>(rows), 2.0);
}
