// The round planet's ground against today's, for the same planet. Their noises differ, so an edge is somewhere else, but on both
// maps a spot well inside a biome or the sea is in it, and a biome has as much of each ground.

#include "GroundAnswers.h"
#include "GroundTestWorld.h"

#include "world/chunk/Chunk.h"
#include "world/chunk/GeneratedWorldSampler.h"
#include "world/chunk/TerrainSpeeds.h"
#include "world/coordinates/WorldGrid.h"
#include "world/planet/PlanetLocator.h"

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <numbers>
#include <unordered_map>

using geometry::globe::Place;
using geometry::globe::Planet;
using namespace world::globe;

namespace {

	const Planet kPlanet = Planet::ofRadiusMeters(test_support::kEarthRadiusMeters);

	// The same planet's ground on both maps, a chunk made when it is first asked for.
	class BothMaps {
	  public:
		explicit BothMaps(std::shared_ptr<worldgen::GeneratedWorld> made)
			: planet(std::move(made)),
			  sheet(world::WorldGrid::planet(planet->derived.planetRadiusMeters).value()),
			  scope(sheet),
			  sampler(planet, sheet),
			  biomes(planet),
			  chunks(kPlanet) {}

		struct Today {
			const world::Chunk& chunk;
			world::WorldPoint	point;
		};
		Today today(const glm::dvec3& direction) {
			constexpr double		kDegrees = 180.0 / std::numbers::pi;
			const worldgen::LatLon	at{std::asin(direction.z) * kDegrees, std::atan2(direction.y, direction.x) * kDegrees};
			const world::WorldPoint point = world::pointAt(sheet, planet->derived.planetRadiusMeters, at);
			auto&					chunk = todays[point.chunk()];
			if (!chunk) {
				chunk = std::make_unique<world::Chunk>(
					point.chunk(), sampler.sampleChunk(point.chunk()), sampler.getWorldSeed(), sheet, world::grove::CanopyCover{}
				);
				chunk->generate();
			}
			return {.chunk = *chunk, .point = point};
		}

		const GroundAnswers& round(const Place& place) {
			const ChunkName name = chunks.chunkAt(place);
			Made&			made = rounds[name];
			if (!made.answers) {
				made.ground =
					std::make_unique<ChunkGround>(makeChunkGround({.chunks = chunks, .planet = biomes, .water = {}, .name = name}));
				made.answers =
					std::make_unique<GroundAnswers>(chunks, *made.ground, world::SurfaceFieldTunables::get().params(planet->params.seed));
			}
			return *made.answers;
		}

		std::shared_ptr<worldgen::GeneratedWorld> planet;
		world::WorldGrid						  sheet;
		world::WorldGrid::Scope					  scope;
		world::GeneratedWorldSampler			  sampler;
		worldgen::globe::PlanetBiomes			  biomes;
		GroundChunks							  chunks;

	  private:
		struct Made {
			std::unique_ptr<ChunkGround>   ground;
			std::unique_ptr<GroundAnswers> answers;
		};
		std::unordered_map<world::ChunkCoordinate, std::unique_ptr<world::Chunk>> todays;
		std::map<ChunkName, Made>												  rounds;
	};

} // namespace

TEST(TodaysGround, HasTheSameBiomesAndSea) {
	BothMaps maps(test_support::makePatchwork(kPlanet));
	int		 wet = 0;
	int		 dry = 0;
	for (int step = 0; step < 40; ++step) {
		// Along a circle that goes over many tiles, a few hundred metres looked at round each spot.
		const double	 turn = 0.35 * step;
		const glm::dvec3 middle = glm::normalize(glm::dvec3(std::cos(turn), std::sin(turn), 0.3 + 0.01 * step));
		for (int i = 0; i < 12; ++i) {
			const glm::dvec3 spot = glm::normalize(middle + glm::dvec3(0.0, 0.0, i * 9.0 / test_support::kEarthRadiusMeters));
			const auto		 shares = maps.biomes.at(spot);
			float			 sea = 0.0F;
			float			 most = 0.0F;
			world::Biome	 biome = world::Biome::Ocean;
			for (const worldgen::globe::BiomeShare& entry : shares.all()) {
				sea += world::isBiomeWater(entry.biome) ? entry.share : 0.0F;
				biome = entry.share > most ? entry.biome : biome;
				most = std::max(most, entry.share);
			}
			if (most < 0.7F) {
				continue;
			}
			const Place			 place = placeToward(kPlanet, spot);
			const GroundAnswers& answers = maps.round(place);
			const auto			 today = maps.today(spot);
			ASSERT_EQ(answers.biomeAt(place), biome);
			ASSERT_EQ(today.chunk.biomeAt(today.point), biome);
			ASSERT_EQ(answers.isInsideWater(place), sea > 0.5F);
			ASSERT_EQ(today.chunk.isInsideWater(today.point), sea > 0.5F);
			++(sea > 0.5F ? wet : dry);
		}
	}
	EXPECT_GT(wet, 50);
	EXPECT_GT(dry, 50);
}

TEST(TodaysGround, HasAsMuchOfEachGroundInABiome) {
	for (const worldgen::Biome biome : {worldgen::Biome::TemperateGrassland, worldgen::Biome::HotDesert, worldgen::Biome::AlpineTundra}) {
		SCOPED_TRACE(worldgen::biomeToString(biome));
		BothMaps												maps(test_support::makeUniform(kPlanet, biome));
		std::array<std::array<double, world::kSurfaceCount>, 2> shares{};
		constexpr int											kChunks = 4;
		constexpr int											kSide = 60;
		constexpr double										kStep = 8.0;
		for (int chunk = 0; chunk < kChunks; ++chunk) {
			const geometry::globe::Frame frame(
				kPlanet, geometry::globe::placeAtLatitudeLongitude(kPlanet, 10.0 + 12.0 * chunk, 50.0 * chunk)
			);
			for (int i = 0; i < kSide * kSide; ++i) {
				const Place		 place = frame.toPlace(glm::dvec2(i % kSide - kSide / 2, i / kSide - kSide / 2) * kStep);
				const auto		 today = maps.today(glm::normalize(glm::dvec3(directionOf(place))));
				constexpr double kShare = 1.0 / (kChunks * kSide * kSide);
				shares[0][static_cast<std::size_t>(maps.round(place).surfaceAt(place).value())] += kShare;
				shares[1][static_cast<std::size_t>(world::drawnSurfaceAt(today.chunk, today.point))] += kShare;
			}
		}
		for (std::size_t surface = 0; surface < world::kSurfaceCount; ++surface) {
			EXPECT_NEAR(shares[0][surface], shares[1][surface], 0.02) << "surface " << surface;
		}
	}
}
