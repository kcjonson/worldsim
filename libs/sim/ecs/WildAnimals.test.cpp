// Herd placement: the same seed and chunk give the same animals, a herd keeps to its biome, and an animal never stands
// where the ground says it cannot. Loading and spawning: every creature but the human is wild, with its own walk and sight.

#include "WildAnimals.h"

#include "ColonyMembership.h"
#include "World.h"
#include "components/Memory.h"
#include "components/Mood.h"
#include "components/Movement.h"
#include "components/WildAnimal.h"

#include <glm/geometric.hpp>
#include <world/coordinates/WorldPointTestSupport.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <utility>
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

		const world::ChunkCoordinate kChunk = world::test::chunkAt(12, -7);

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
		// Sixteen pieces at chance 1, two to four a herd.
		EXPECT_GE(first.size(), 32U);
		EXPECT_LE(first.size(), 64U);
		const std::vector<HerdAnimal> otherSeed = herdsInChunk(library, kChunk, 424243, ground);
		const std::vector<HerdAnimal> otherChunk = herdsInChunk(library, world::test::chunkAt(13, -7), 424242, ground);
		EXPECT_NE(first.front().point, otherSeed.front().point);
		EXPECT_NE(first.front().point.metersFromCorner(), otherChunk.front().point.metersFromCorner());
	}

	// A seed's herds are these to the nanometre with every compiler and standard library: the whole chunk's count, its
	// first herd, and its last, which stands where it does only when every piece before it drew what it should.
	TEST(WildAnimalsTest, ASeedsHerdsAreTheseEverywhere) {
		const std::vector<HerdAnimal> animals = herdsInChunk(deerLibrary(), kChunk, 424242, everywhere(world::Biome::TemperateGrassland));
		ASSERT_EQ(animals.size(), 41U);
		const std::vector<std::pair<size_t, glm::dvec2>> pinned{
			{0, {9.384111902, 108.571897301}},
			{1, {7.243424955, 102.234546364}},
			{2, {4.357645630, 103.703673192}},
			{3, {2.624960451, 103.477923845}},
			// The one the standard library's trigonometry moves.
			{24, {211.635765813, 283.306943874}},
			{39, {444.726242529, 461.223747397}},
			{40, {444.398191396, 458.548870755}},
		};
		for (const auto& [index, inChunk] : pinned) {
			const glm::dvec2 stands = animals[index].point.metersFromCorner();
			EXPECT_EQ(animals[index].point, world::WorldPoint::fromCorner(kChunk, inChunk)) << index << " stands at " << stands.x << ", " << stands.y;
		}
	}

	// The herds to the square kilometre over many chunks are the row's chance to a square of 128 m.
	TEST(WildAnimalsTest, HerdsToTheAreaAreTheRowsChance) {
		assets::EntryLibrary library = deerLibrary();
		assets::HerdRow&	 row = library.creatures.front().herds.front();
		row.chance = 0.25F;
		row.fewest = 1;
		row.most = 1;
		constexpr int kChunksEachWay = 20;
		size_t		  herds = 0;
		for (int east = 0; east < kChunksEachWay; ++east) {
			for (int south = 0; south < kChunksEachWay; ++south) {
				herds += herdsInChunk(library, world::test::chunkFrom(kChunk, east, south), 424242, everywhere(world::Biome::TemperateGrassland)).size();
			}
		}
		const double squareKilometers = kChunksEachWay * kChunksEachWay * 0.512 * 0.512;
		const double expected = 0.25 / (0.128 * 0.128);
		EXPECT_NEAR(static_cast<double>(herds) / squareKilometers, expected, expected * 0.05);
	}

	// A herd is as large as its row says and stands within its spread of one point, so no two of it are farther apart
	// than the spread twice.
	TEST(WildAnimalsTest, AHerdStandsTogether) {
		assets::EntryLibrary library = deerLibrary();
		library.creatures.front().herds.front().fewest = assets::kMostInHerd;
		library.creatures.front().herds.front().most = assets::kMostInHerd;
		const std::vector<HerdAnimal> animals = herdsInChunk(library, kChunk, 424242, everywhere(world::Biome::TemperateGrassland));
		ASSERT_EQ(animals.size(), 16U * assets::kMostInHerd);
		double farthest = 0.0;
		for (size_t first = 0; first < animals.size(); ++first) {
			for (size_t second = first + 1; second < (first / assets::kMostInHerd + 1) * assets::kMostInHerd; ++second) {
				farthest = std::max(farthest, glm::distance(animals[first].point.metersFromCorner(), animals[second].point.metersFromCorner()));
			}
		}
		EXPECT_LE(farthest, 2.0 * kHerdSpreadMeters + 1e-6);
		EXPECT_GT(farthest, kHerdSpreadMeters) << "spread out, not in a heap";
	}

	// A placed chunk puts its herds down once a session, though it unloads and is placed again, and the chunks placed
	// together go down in chunk order; a chunk only ground ready, or unloaded, puts down none, and one the scene could
	// not put down (not recorded) comes up again.
	TEST(WildAnimalsTest, HerdsGoDownOncePerPlacedChunkInChunkOrder) {
		using world::ChunkChange;
		using world::ChunkChangeKind;
		const world::ChunkCoordinate west = world::test::chunkFrom(world::test::chunkAt(0, 0), -1, 0);
		const world::ChunkCoordinate south = world::test::chunkAt(0, 3);
		const world::ChunkCoordinate east = world::test::chunkAt(2, 0);
		const world::ChunkCoordinate north = world::test::chunkAt(0, -3);
		HerdChunks					 herds;

		const std::vector<ChunkChange> landing{
			{east, ChunkChangeKind::GroundReady},
			{north, ChunkChangeKind::GroundReady},
			{east, ChunkChangeKind::Placed},
			{south, ChunkChangeKind::Placed},
			{west, ChunkChangeKind::Placed},
		};
		EXPECT_EQ(herds.fresh(landing), (std::vector<world::ChunkCoordinate>{south, east, west}));
		herds.record(west);
		herds.record(east);

		const std::vector<ChunkChange> later{
			{east, ChunkChangeKind::Unloaded},
			{east, ChunkChangeKind::GroundReady},
			{east, ChunkChangeKind::Placed},
			{north, ChunkChangeKind::Placed},
			{west, ChunkChangeKind::Placed},
		};
		EXPECT_EQ(herds.fresh(later), (std::vector<world::ChunkCoordinate>{north}));
		EXPECT_EQ(herds.fresh(landing), (std::vector<world::ChunkCoordinate>{south}));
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
		const world::WorldPoint at = world::WorldPoint::fromCorner(kChunk, glm::dvec2(100.0, 100.0));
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
