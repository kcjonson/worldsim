#include "PlantPlacement.h"

#include "PlantTestWorld.h"

#include "assets/AssetRegistry.h"

#include <globe/Frame.h>
#include <world/Biome.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace assets::globe {

	using geometry::globe::groundDistanceMeters;
	using geometry::globe::Place;
	using geometry::globe::Planet;
	using test_support::PlantWorld;
	using world::globe::ChunkName;

	namespace {

		constexpr double kRockMeters = 0.95; // half as wide as it is solid

		// Each pole of the smallest planet and of Earth.
		class PolePlacementTests : public ::testing::TestWithParam<std::tuple<double, bool>> {
		  protected:
			void SetUp() override {
				AssetRegistry::Get().clear();
				ASSERT_GT(AssetRegistry::Get().loadDefinitionsFromFolder(
							  (::test_support::repoRoot() / "assets" / "world" / "misc" / "PolarRock").string(), AssetChecks::Game
						  ), 0U);
			}
			void TearDown() override { AssetRegistry::Get().clear(); }

			static bool isNorth() { return std::get<1>(GetParam()); }
			static std::string defName() { return isNorth() ? "NorthPole" : "SouthPole"; }

			world::WorldGrid		grid = world::WorldGrid::planet(std::get<0>(GetParam()) * worldgen::kEarthRadiusMeters).value();
			world::WorldGrid::Scope scope{grid};
			Planet					planet = grid.planet();
			Place					pole = geometry::globe::placeToward(planet, glm::i64vec3{0, 0, isNorth() ? 1 : -1});
		};
		INSTANTIATE_TEST_SUITE_P(Poles, PolePlacementTests, ::testing::Combine(::testing::Values(0.1, 1.0), ::testing::Bool()));

		std::vector<ChunkName> chunksRound(const PlantWorld& on, const Place& pole) {
			const geometry::globe::Frame frame(on.round, pole);
			std::vector<ChunkName>		 chunks{on.allChunks.chunkAt(pole)};
			for (const glm::dvec2 to : {glm::dvec2(60.0, 0.0), glm::dvec2(-60.0, 0.0), glm::dvec2(0.0, 60.0), glm::dvec2(0.0, -60.0),
										glm::dvec2(40.0, 40.0), glm::dvec2(-40.0, 40.0), glm::dvec2(40.0, -40.0), glm::dvec2(-40.0, -40.0)}) {
				if (const ChunkName name = on.allChunks.chunkAt(frame.toPlace(to)); std::ranges::find(chunks, name) == chunks.end()) {
					chunks.push_back(name);
				}
			}
			return chunks;
		}

	} // namespace

	// On land and in the sea, once, at the very pole, upright and as large as it is drawn.
	TEST_P(PolePlacementTests, OneStandsAtTheExactPole) {
		for (const worldgen::Biome biome : {worldgen::Biome::TemperateGrassland, worldgen::Biome::Ocean, worldgen::Biome::Lake}) {
			const PlantWorld on(planet, biome);
			EXPECT_EQ(on.groundOf(on.allChunks.chunkAt(pole)).answers.isInsideWater(pole), world::isBiomeWater(biome));
			std::size_t count = 0;
			for (const ChunkName chunk : chunksRound(on, pole)) {
				for (const PlacedPlant& plant : on.place(chunk)) {
					ASSERT_EQ(on.placement->kinds()[plant.kind], defName());
					EXPECT_EQ(plant.place, pole);
					EXPECT_EQ(chunk, on.allChunks.chunkAt(pole));
					EXPECT_EQ(plant.scale, 1.0F);
					EXPECT_EQ(plant.rotation, 0.0F);
					EXPECT_TRUE(plant.isTallOccluder);
					++count;
				}
			}
			EXPECT_EQ(count, 1U);
		}
	}

	TEST_P(PolePlacementTests, NothingElseStandsOnIt) {
		AssetRegistry::Get().registerTestDefinition(test_support::plantDef(
			{.name = "Crowd",
			 .distribution = Distribution::Clumped,
			 .clumping = {.clumpSizeMin = 30, .clumpSizeMax = 30, .clumpRadiusMin = 3.0F, .clumpRadiusMax = 3.0F}}
		));
		const PlantWorld on(planet, worldgen::Biome::TemperateGrassland);
		std::size_t		 beside = 0;
		for (const ChunkName chunk : chunksRound(on, pole)) {
			for (const PlacedPlant& plant : on.place(chunk)) {
				if (plant.place != pole) {
					const double meters = groundDistanceMeters(planet, plant.place, pole);
					EXPECT_GE(meters, kRockMeters);
					beside += meters < 3.0 ? 1 : 0;
				}
			}
		}
		EXPECT_GT(beside, 5U);
	}

	TEST_P(PolePlacementTests, ItIsSolidAndNothingCanBeDoneWithIt) {
		const AssetDefinition& def = *AssetRegistry::Get().getDefinition(defName());
		EXPECT_TRUE(def.collisionFor(0).blocks());
		EXPECT_FALSE(def.capabilities.hasAny());
		EXPECT_EQ(AssetRegistry::Get().labelOf(defName()), isNorth() ? "North Pole" : "South Pole");
		EXPECT_EQ(def.note, "Thank you, traveler! But Santa is in another castle.");
	}

	TEST_P(PolePlacementTests, ItCannotBeRemoved) {
		PlacementExecutor		 executor(AssetRegistry::Get());
		const world::WorldPoint	 point(pole);
		PlacedEntity			 entity;
		entity.defName = defName();
		entity.offset = ChunkOffset::of(point);
		AsyncChunkPlacementResult result{.coord = point.chunk()};
		result.spatialIndex.insert(entity);
		executor.storeChunkResult(std::move(result));
		EXPECT_FALSE(executor.removeEntity(point.chunk(), point, defName()));
		EXPECT_EQ(executor.getChunkIndex(point.chunk())->size(), 1U);
	}

} // namespace assets::globe
