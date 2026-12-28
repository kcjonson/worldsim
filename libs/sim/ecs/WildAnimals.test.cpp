// Herd placement: the same seed and chunk give the same animals, a herd keeps to its biome, and an animal never stands
// where the ground says it cannot. Loading and spawning: every creature but the human is wild, with its own walk and sight.

#include "WildAnimals.h"

#include "AnimalKeys.test.h"
#include "ColonyMembership.h"
#include "MoverNames.h"
#include "World.h"
#include "components/Memory.h"
#include "components/Mood.h"
#include "components/Movement.h"
#include "components/WildAnimal.h"

#include <ecs/LandingPoints.test.h>
#include <ecs/PlaceRounding.test.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <set>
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

		// As many herds of chance 1 as a chunk would have if every piece were a square of kHerdPieceMeters.
		double squaresIn(world::ChunkCoordinate chunk) {
			double squareMeters = 0.0;
			for (const world::ChunkPiece& piece : world::WorldGrid::active().pieces(chunk, kHerdPieceMeters)) {
				squareMeters += piece.squareMeters();
			}
			return squareMeters / (kHerdPieceMeters * kHerdPieceMeters);
		}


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
		// A herd to a square at chance 1, three animals each, give or take.
		EXPECT_GE(static_cast<double>(first.size()), 2.0 * squaresIn(kChunk));
		EXPECT_LE(static_cast<double>(first.size()), 4.0 * squaresIn(kChunk));
		const std::vector<HerdAnimal> otherSeed = herdsInChunk(library, kChunk, 424243, ground);
		const std::vector<HerdAnimal> otherChunk = herdsInChunk(library, world::test::chunkFrom(kChunk, 1, 0), 424242, ground);
		EXPECT_NE(first.front().point, otherSeed.front().point);
		EXPECT_NE(first.front().point.metersFromMiddle(), otherChunk.front().point.metersFromMiddle());
	}

	// A seed's herds are these to the millimetre with every compiler and standard library: the whole chunk's count, its
	// first herd, and its last, which stands where it does only when every piece before it drew what it should.
	TEST(WildAnimalsTest, ASeedsHerdsAreTheseEverywhere) {
		const world::ChunkCoordinate  chunk = world::test::pointAt(world::test::kLandingPlace).chunk();
		const std::vector<HerdAnimal> animals = herdsInChunk(deerLibrary(), chunk, 424242, everywhere(world::Biome::TemperateGrassland));
		ASSERT_EQ(animals.size(), 46U);
		const std::vector<std::pair<std::size_t, geometry::globe::Place>> pinned{
			{0, {6371000000, 2717221020, 1765584381}},
			{1, {6371000000, 2717217955, 1765587828}},
			{2, {6371000000, 2717223606, 1765582033}},
			{23, {6371000000, 2717830053, 1765600093}},
			{45, {6371000000, 2717817985, 1765174081}},
		};
		for (const auto& [index, place] : pinned) {
			EXPECT_EQ(animals[index].point.place(), place) << index;
		}
	}

	// The herds over many chunks are the row's chance to a square of 128 m.
	TEST(WildAnimalsTest, HerdsToTheAreaAreTheRowsChance) {
		assets::EntryLibrary library = deerLibrary();
		assets::HerdRow&	 row = library.creatures.front().herds.front();
		row.chance = 0.25F;
		row.fewest = 1;
		row.most = 1;
		size_t herds = 0;
		double expected = 0.0;
		for (const world::ChunkCoordinate& chunk : world::test::chunksAround(kChunk, 9)) {
			herds += herdsInChunk(library, chunk, 424242, everywhere(world::Biome::TemperateGrassland)).size();
			expected += 0.25 * squaresIn(chunk);
		}
		EXPECT_NEAR(static_cast<double>(herds), expected, expected * 0.05);
	}

	// A herd is as large as its row says and stands within its spread of one point, so no two of it are farther apart
	// than the spread twice.
	TEST(WildAnimalsTest, AHerdStandsTogether) {
		assets::EntryLibrary library = deerLibrary();
		library.creatures.front().herds.front().fewest = assets::kMostInHerd;
		library.creatures.front().herds.front().most = assets::kMostInHerd;
		const std::vector<HerdAnimal> animals = herdsInChunk(library, kChunk, 424242, everywhere(world::Biome::TemperateGrassland));
		ASSERT_FALSE(animals.empty());
		ASSERT_EQ(animals.size() % assets::kMostInHerd, 0U);
		double farthest = 0.0;
		for (size_t first = 0; first < animals.size(); ++first) {
			for (size_t second = first + 1; second < (first / assets::kMostInHerd + 1) * assets::kMostInHerd; ++second) {
				farthest = std::max(farthest, world::distanceMeters(animals[first].point, animals[second].point));
			}
		}
		EXPECT_LE(farthest, 2.0 * kHerdSpreadMeters + kPlaceRoundingMeters);
		EXPECT_GT(farthest, kHerdSpreadMeters) << "spread out, not in a heap";
	}

	// A placed chunk puts its herds down once a session, though it is dropped or made again and placed anew, and the chunks placed
	// together go down in chunk order; a chunk only ready, or dropped, puts down none, and one the scene could
	// not put down (not recorded) comes up again.
	TEST(WildAnimalsTest, HerdsGoDownOncePerPlacedChunkInChunkOrder) {
		using world::globe::GroundChange;
		using enum world::globe::GroundChangeKind;
		// In the order of their keys, whichever way each lies.
		std::vector<world::ChunkCoordinate> chunks = world::test::chunksAround(world::test::chunkAt(0, 0), 1);
		std::ranges::sort(chunks, {}, &world::ChunkCoordinate::key);
		ASSERT_GE(chunks.size(), 4U);
		const world::ChunkCoordinate first = chunks[0];
		const world::ChunkCoordinate second = chunks[1];
		const world::ChunkCoordinate third = chunks[2];
		const world::ChunkCoordinate late = chunks[3];
		HerdChunks					 herds;

		const std::vector<GroundChange> landing{{third, Ready}, {late, Ready}, {third, Placed}, {first, Placed}, {second, Placed}};
		EXPECT_EQ(herds.fresh(landing), (std::vector<world::ChunkCoordinate>{first, second, third}));
		herds.record(second);
		herds.record(third);

		const std::vector<GroundChange> later{{third, Dropped}, {third, Ready}, {third, Placed}, {late, Placed}, {second, Remade}, {second, Placed}};
		EXPECT_EQ(herds.fresh(later), (std::vector<world::ChunkCoordinate>{late}));
		EXPECT_EQ(herds.fresh(landing), (std::vector<world::ChunkCoordinate>{first}));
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
		const world::WorldPoint at = world::test::origin(kChunk);
		EXPECT_EQ(animals.spawn(world, testAnimalKey(), "Wolf", at), kInvalidEntity);
		EXPECT_EQ(animals.spawn(world, testAnimalKey(), kHumanDefinition, at), kInvalidEntity);
		const EntityID deer = animals.spawn(world, testAnimalKey(), "RedDeer", at);
		ASSERT_NE(deer, kInvalidEntity);
		EXPECT_TRUE(world.hasComponent<WildAnimal>(deer));
		EXPECT_FALSE(world.hasComponent<Mood>(deer));
		EXPECT_FLOAT_EQ(world.getComponent<MovementTarget>(deer)->speed, 1.4F) << "the creature's walkSpeed";
		EXPECT_FLOAT_EQ(world.getComponent<Memory>(deer)->sightRadius, 12.0F) << "the creature's sightRadius";
	}

	// Two creatures' herds share a chunk's numbers, and one of a herd that has nowhere to stand leaves the rest their keys.
	TEST(WildAnimalsTest, EveryAnimalOfAChunkHasAKeyOfItsOwnWhateverItsHerdsGround) {
		assets::EntryLibrary library = deerLibrary();
		library.creatures.push_back(library.creatures.front());
		library.creatures.back().name = "OtherDeer";
		const HerdGround					   ground = everywhere(world::Biome::TemperateGrassland);
		std::map<AnimalKey, world::WorldPoint> standing;
		std::set<std::uint32_t>					   numbers;
		for (const HerdAnimal& animal : herdsInChunk(library, kChunk, 424242, ground)) {
			EXPECT_EQ(animal.key.chunk, kChunk);
			EXPECT_NE(animal.key.group, kLooseAnimals);
			EXPECT_TRUE(standing.emplace(animal.key, animal.point).second) << "two animals of one key";
			numbers.insert(animal.key.number);
		}
		ASSERT_GE(numbers.size(), 2U) << "precondition: herds of more than one";

		HerdGround partlyWet = ground;
		int		   asked = 0;
		partlyWet.standable = [&asked](world::WorldPoint) { return ++asked % 3 != 0; };
		const std::vector<HerdAnimal> fewer = herdsInChunk(library, kChunk, 424242, partlyWet);
		ASSERT_LT(fewer.size(), standing.size());
		for (const HerdAnimal& animal : fewer) {
			ASSERT_TRUE(standing.contains(animal.key));
			EXPECT_EQ(animal.point, standing.at(animal.key)) << "the ground moved a key to another animal";
		}
	}

	TEST(WildAnimalsTest, AnAnimalIsFoundByItsKeyWhileItIsSimulatedAndNeverTwice) {
		WildAnimals animals;
		ASSERT_TRUE(animals.load(deerLibrary()).empty());
		World					world;
		const world::WorldPoint at = world::test::origin(kChunk);
		const AnimalKey			key = testAnimalKey(3);
		EXPECT_EQ(world.liveAnimals().find(key), kInvalidEntity);
		const EntityID first = animals.spawn(world, key, "RedDeer", at);
		EXPECT_EQ(world.liveAnimals().find(key), first);
		EXPECT_EQ(moverNameOf(world, first), MoverName(key));
		EXPECT_EQ(moverNamed(world, key), first);
		EXPECT_EQ(animals.spawn(world, key, "RedDeer", at), kInvalidEntity) << "the same animal twice";

		uint64_t version = world.liveAnimals().version();
		world.destroyEntity(first);
		EXPECT_EQ(world.liveAnimals().find(key), kInvalidEntity);
		EXPECT_NE(world.liveAnimals().version(), version);

		// Another in the entity's old index, then the same animal again.
		const EntityID other = animals.spawn(world, testAnimalKey(4), "RedDeer", at);
		EXPECT_EQ(getIndex(other), getIndex(first)) << "precondition: the index is used again";
		EXPECT_EQ(world.liveAnimals().find(key), kInvalidEntity);
		version = world.liveAnimals().version();
		const EntityID again = animals.spawn(world, key, "RedDeer", at);
		EXPECT_EQ(world.liveAnimals().find(key), again);
		EXPECT_NE(world.liveAnimals().version(), version);
		world.removeComponent<WildAnimal>(again);
		EXPECT_EQ(world.liveAnimals().find(key), kInvalidEntity);
		EXPECT_EQ(moverNameOf(world, again), MoverName(again));
	}

	// An animal put down by hand never takes a dead one's key.
	TEST(WildAnimalsTest, ALooseKeyIsNeverGivenAgain) {
		World			world;
		const AnimalKey first = world.liveAnimals().nextLooseKey(kChunk);
		EXPECT_EQ(first.group, kLooseAnimals);
		const EntityID animal = world.createEntity();
		world.addComponent<WildAnimal>(animal, WildAnimal{first});
		const AnimalKey second = world.liveAnimals().nextLooseKey(kChunk);
		EXPECT_NE(second, first);
		world.destroyEntity(animal);
		EXPECT_EQ(world.liveAnimals().nextLooseKey(kChunk), second);
	}

} // namespace ecs::test
