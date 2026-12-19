// Herd placement: the same seed and chunk give the same animals, a herd keeps to its biome, and an animal never stands
// where the ground says it cannot.

#include "WildAnimals.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

namespace ecs::test {

	namespace {

		assets::EntryLibrary deerLibrary() {
			assets::EntryLibrary library;
			library.creatures.push_back(assets::CreatureEntry{
				.name = "RedDeer",
				.herds = {assets::HerdRow{.biome = world::Biome::TemperateGrassland, .chance = 1.0F, .fewest = 2, .most = 4}},
			});
			return library;
		}

		HerdGround everywhere(world::Biome biome) {
			return HerdGround{
				.biomeAt = [biome](world::WorldPoint) { return biome; },
				.standable = [](world::WorldPoint) { return true; },
			};
		}

		const world::ChunkCoordinate kChunk(world::Sheet::Main, 12, -7);

	} // namespace

	TEST(WildAnimalsTest, TheSameSeedAndChunkGiveTheSameAnimalsAndAnotherDoesNot) {
		const assets::EntryLibrary	  library = deerLibrary();
		const HerdGround			  ground = everywhere(world::Biome::TemperateGrassland);
		const std::vector<HerdAnimal> first = herdsInChunk(library, kChunk, 424242, ground);
		const std::vector<HerdAnimal> again = herdsInChunk(library, kChunk, 424242, ground);
		ASSERT_FALSE(first.empty());
		ASSERT_EQ(first.size(), again.size());
		for (size_t i = 0; i < first.size(); ++i) {
			EXPECT_EQ(first[i].creature, "RedDeer");
			EXPECT_EQ(first[i].point, again[i].point);
			EXPECT_EQ(first[i].point.chunk(), kChunk) << "an animal stands in the chunk that placed it";
		}
		// Sixteen squares at chance 1, two to four a herd.
		EXPECT_GE(first.size(), 32U);
		EXPECT_LE(first.size(), 64U);
		const std::vector<HerdAnimal> otherSeed = herdsInChunk(library, kChunk, 424243, ground);
		const std::vector<HerdAnimal> otherChunk = herdsInChunk(library, world::ChunkCoordinate(world::Sheet::Main, 13, -7), 424242, ground);
		EXPECT_NE(first.front().point, otherSeed.front().point);
		EXPECT_NE(first.front().point.metersInChunk(), otherChunk.front().point.metersInChunk());
	}

	TEST(WildAnimalsTest, NoHerdOutsideItsBiomeOrWhereItCannotStand) {
		const assets::EntryLibrary library = deerLibrary();
		EXPECT_TRUE(herdsInChunk(library, kChunk, 424242, everywhere(world::Biome::HotDesert)).empty());
		HerdGround wet = everywhere(world::Biome::TemperateGrassland);
		wet.standable = [](world::WorldPoint) { return false; };
		EXPECT_TRUE(herdsInChunk(library, kChunk, 424242, wet).empty());
	}

	TEST(WildAnimalsTest, ALandingHerdStandsInSightOfTheLandingInItsBiome) {
		const assets::EntryLibrary	  library = deerLibrary();
		const world::WorldPoint		  origin(kChunk, glm::dvec2(256.0, 256.0));
		const std::vector<HerdAnimal> herd = landingHerd(library, origin, 424242, everywhere(world::Biome::TemperateGrassland));
		ASSERT_EQ(herd.size(), 4U) << "the row's most";
		for (const HerdAnimal& animal : herd) {
			const glm::dvec2 offset = animal.point.metersInChunk() - origin.metersInChunk();
			EXPECT_LE(std::hypot(offset.x, offset.y), kLandingHerdMeters + kHerdSpreadMeters);
		}
		EXPECT_EQ(herd.front().point, landingHerd(library, origin, 424242, everywhere(world::Biome::TemperateGrassland)).front().point);
		EXPECT_TRUE(landingHerd(library, origin, 424242, everywhere(world::Biome::HotDesert)).empty());
	}

} // namespace ecs::test
