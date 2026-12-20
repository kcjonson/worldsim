// Herd placement: the same seed and chunk give the same animals, a herd keeps to its biome, and an animal never stands
// where the ground says it cannot. Loading and spawning: every creature but the human is wild, with its own walk and sight.

#include "WildAnimals.h"

#include "ColonyMembership.h"
#include "World.h"
#include "components/Memory.h"
#include "components/Mood.h"
#include "components/Movement.h"
#include "components/WildAnimal.h"

#include <gtest/gtest.h>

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

	// A placed chunk puts its herds down once a session, though it unloads and is placed again, and the chunks placed
	// together go down in chunk order; a chunk only ground ready, or unloaded, puts down none, and one the scene could
	// not put down (not recorded) comes up again.
	TEST(WildAnimalsTest, HerdsGoDownOncePerPlacedChunkInChunkOrder) {
		using world::ChunkChange;
		using world::ChunkChangeKind;
		const world::ChunkCoordinate west(world::Sheet::Main, -1, 0);
		const world::ChunkCoordinate north(world::Sheet::Main, 0, 3);
		const world::ChunkCoordinate east(world::Sheet::Main, 2, 0);
		const world::ChunkCoordinate south(world::Sheet::Main, 0, -3);
		HerdChunks					 herds;

		const std::vector<ChunkChange> landing{
			{east, ChunkChangeKind::GroundReady},
			{south, ChunkChangeKind::GroundReady},
			{east, ChunkChangeKind::Placed},
			{north, ChunkChangeKind::Placed},
			{west, ChunkChangeKind::Placed},
		};
		EXPECT_EQ(herds.fresh(landing), (std::vector<world::ChunkCoordinate>{west, north, east}));
		herds.record(west);
		herds.record(east);

		const std::vector<ChunkChange> later{
			{east, ChunkChangeKind::Unloaded},
			{east, ChunkChangeKind::GroundReady},
			{east, ChunkChangeKind::Placed},
			{south, ChunkChangeKind::Placed},
			{west, ChunkChangeKind::Placed},
		};
		EXPECT_EQ(herds.fresh(later), (std::vector<world::ChunkCoordinate>{south}));
		EXPECT_EQ(herds.fresh(landing), (std::vector<world::ChunkCoordinate>{north}));
	}

	TEST(WildAnimalsTest, NoHerdOutsideItsBiomeOrWhereItCannotStand) {
		const assets::EntryLibrary library = deerLibrary();
		EXPECT_TRUE(herdsInChunk(library, kChunk, 424242, everywhere(world::Biome::HotDesert)).empty());
		HerdGround wet = everywhere(world::Biome::TemperateGrassland);
		wet.standable = [](world::WorldPoint) { return false; };
		EXPECT_TRUE(herdsInChunk(library, kChunk, 424242, wet).empty());
	}

	TEST(WildAnimalsTest, LoadsEveryCreatureButTheHumanAndSpawnsOnlyThose) {
		assets::EntryLibrary library = deerLibrary();
		library.creatures.front().walkSpeed = 1.4F;
		library.creatures.front().sightRadius = 12.0F;
		library.creatures.push_back(assets::CreatureEntry{.name = std::string(kHumanDefinition), .mood = true});
		WildAnimals animals;
		ASSERT_TRUE(animals.load(library).empty());
		EXPECT_TRUE(animals.isWild("RedDeer"));
		EXPECT_FALSE(animals.isWild(kHumanDefinition));
		EXPECT_FALSE(animals.isWild("Wolf"));

		World					world;
		const world::WorldPoint at(kChunk, glm::dvec2(100.0, 100.0));
		EXPECT_EQ(animals.spawn(world, "Wolf", at), kInvalidEntity);
		EXPECT_EQ(animals.spawn(world, kHumanDefinition, at), kInvalidEntity);
		const EntityID deer = animals.spawn(world, "RedDeer", at);
		ASSERT_NE(deer, kInvalidEntity);
		EXPECT_TRUE(world.hasComponent<WildAnimal>(deer));
		EXPECT_FALSE(world.hasComponent<Mood>(deer));
		EXPECT_FLOAT_EQ(world.getComponent<MovementTarget>(deer)->speed, 1.4F) << "the creature's walkSpeed";
		EXPECT_FLOAT_EQ(world.getComponent<Memory>(deer)->sightRadius, 12.0F) << "the creature's sightRadius";
	}

} // namespace ecs::test
