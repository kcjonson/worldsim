#include "PlacementExecutor.h"

#include "PlacedGround.test.h"
#include "globe/PlantTestWorld.h"
#include "globe/PlantTraits.h"

#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/placement/BakedEntityMesh.h"
#include "assets/placement/CanopyCover.h"

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/generation/GroveShape.h>
#include <world/globe/MadeUpGround.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace assets;

namespace {
	// A point the given metres from the landing.
	world::WorldPoint at(float x, float y) {
		return world::test::origin() + glm::vec2{x, y};
	}

	// An entity of `defName` standing at `point`, as the index of the point's chunk holds it.
	PlacedEntity placedAt(const std::string& defName, world::WorldPoint point) {
		return {.defName = defName, .offset = ChunkOffset::of(point)};
	}

	// What places a chunk of open grassland.
	ChunkPlacementContext contextAt(const PlacementExecutor& executor, world::ChunkCoordinate chunk, uint64_t seed) {
		static const std::shared_ptr<const world::PlanetGround> grassland = assets::testing::dryPlanet(worldgen::Biome::TemperateGrassland);
		return assets::testing::contextOn(grassland, executor, chunk, seed);
	}

	// Places a chunk and stores it, and gives what stands in it.
	std::vector<PlacedEntity> placeChunk(PlacementExecutor& executor, const ChunkPlacementContext& context) {
		AsyncChunkPlacementResult result = executor.computeChunkEntities(context);
		std::vector<PlacedEntity> entities = result.entities;
		executor.storeChunkResult(std::move(result));
		return entities;
	}
} // namespace

// ============================================================================
// Basic Initialization Tests
// ============================================================================

TEST(PlacementExecutorTests, ConstructorDoesNotInitialize) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	EXPECT_FALSE(executor.isInitialized());
}

TEST(PlacementExecutorTests, InitializeWithEmptyRegistry) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	EXPECT_TRUE(executor.isInitialized());
	EXPECT_TRUE(executor.getSpawnOrder().empty());
}

TEST(PlacementExecutorTests, ClearResetsState) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	executor.clear();

	EXPECT_FALSE(executor.isInitialized());
	EXPECT_TRUE(executor.getSpawnOrder().empty());
}

// ============================================================================
// Chunk Processing Tests
// ============================================================================

TEST(PlacementExecutorTests, NothingIsPlacedBeforeInitialize) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	const PlacementExecutor executor(registry);
	const auto				result = executor.computeChunkEntities({.coord = world::test::chunkAt(0, 0)});
	EXPECT_TRUE(result.entities.empty());
}

TEST(PlacementExecutorTests, NothingIsPlacedWithNoDefinitions) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();
	const auto result = executor.computeChunkEntities(contextAt(executor, world::test::chunkAt(0, 0), 12345));
	EXPECT_TRUE(result.entities.empty());
	EXPECT_EQ(result.coord, world::test::chunkAt(0, 0));
}

// ============================================================================
// Chunk Index Management Tests
// ============================================================================

TEST(PlacementExecutorTests, AChunkHasAnIndexFromItsStoringToItsUnloading) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();
	const std::vector<world::ChunkCoordinate> chunks = world::test::chunksAround(world::test::chunkAt(-5, 5), 1);
	ASSERT_GT(chunks.size(), 4U);
	for (const world::ChunkCoordinate chunk : chunks) {
		EXPECT_EQ(executor.getChunkIndex(chunk), nullptr);
		AsyncChunkPlacementResult result = executor.computeChunkEntities(contextAt(executor, chunk, 12345));
		EXPECT_EQ(result.coord, chunk);
		executor.storeChunkResult(std::move(result));
	}
	for (const world::ChunkCoordinate chunk : chunks) {
		EXPECT_NE(executor.getChunkIndex(chunk), nullptr);
	}
	executor.unloadChunk(chunks.front());
	EXPECT_EQ(executor.getChunkIndex(chunks.front()), nullptr);
	EXPECT_NE(executor.getChunkIndex(chunks.back()), nullptr);
}

// ============================================================================
// Regrowth Tests
// ============================================================================

namespace {
	/// The interned id of `name`, registering a bare definition for it first if needed: regrowth is
	/// keyed by def id, and these tests run against a cleared registry.
	uint32_t defId(AssetRegistry& registry, const std::string& name) {
		if (const uint32_t id = registry.getDefNameId(name); id != 0) {
			return id;
		}
		AssetDefinition def;
		def.defName = name;
		def.label = name;
		registry.registerTestDefinition(std::move(def));
		return registry.getDefNameId(name);
	}
} // namespace

TEST(PlacementExecutorTests, EntityIsReadyUntilItStartsRegrowing) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	EXPECT_FALSE(executor.regrowthReadyAt(at(10.0F, 20.0F), defId(registry, "BerryBush"), 0.0).has_value());
	executor.startRegrowth(at(10.0F, 20.0F), defId(registry, "BerryBush"), 100.0, 60.0);
	EXPECT_EQ(executor.regrowthReadyAt(at(10.0F, 20.0F), defId(registry, "BerryBush"), 100.0), 160.0);
	EXPECT_FALSE(executor.regrowthReadyAt(at(15.0F, 25.0F), defId(registry, "BerryBush"), 100.0).has_value()) << "another position";
	EXPECT_FALSE(executor.regrowthReadyAt(at(10.0F, 20.0F), defId(registry, "WoodyBush"), 100.0).has_value()) << "another def";
}

// Ready again exactly at its stamped time, read against whatever clock the caller passes: nothing
// ticks in between.
TEST(PlacementExecutorTests, RegrowthLapsesAtItsTime) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	executor.startRegrowth(at(10.0F, 20.0F), defId(registry, "BerryBush"), 0.0, 5.0);
	executor.startRegrowth(at(30.0F, 40.0F), defId(registry, "BerryBush"), 0.0, 10.0);
	EXPECT_TRUE(executor.regrowthReadyAt(at(10.0F, 20.0F), defId(registry, "BerryBush"), 4.9).has_value());
	EXPECT_FALSE(executor.regrowthReadyAt(at(10.0F, 20.0F), defId(registry, "BerryBush"), 5.0).has_value());
	EXPECT_TRUE(executor.regrowthReadyAt(at(30.0F, 40.0F), defId(registry, "BerryBush"), 5.0).has_value());
	EXPECT_FALSE(executor.regrowthReadyAt(at(10.0F, 20.0F), defId(registry, "BerryBush"), 0.0).has_value()) << "a lapsed entry is gone";
}

// Unloading a chunk leaves its entities' regrowth alone: a regrowing bush is still regrowing when the
// chunk comes back, and ready once its time has passed.
TEST(PlacementExecutorTests, RegrowthOutlivesAChunkUnload) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	const world::WorldPoint bush = at(10.0F, 20.0F);
	AsyncChunkPlacementResult chunk{};
	chunk.coord = bush.chunk();
	chunk.spatialIndex.insert(placedAt("BerryBush", bush));
	executor.storeChunkResult(std::move(chunk));
	executor.startRegrowth(bush, defId(registry, "BerryBush"), 0.0, 60.0);

	executor.unloadChunk(bush.chunk());
	AsyncChunkPlacementResult reloaded{};
	reloaded.coord = bush.chunk();
	reloaded.spatialIndex.insert(placedAt("BerryBush", bush));
	executor.storeChunkResult(std::move(reloaded));

	EXPECT_EQ(executor.regrowthReadyAt(bush, defId(registry, "BerryBush"), 30.0), 60.0);
	EXPECT_FALSE(executor.regrowthReadyAt(bush, defId(registry, "BerryBush"), 60.0).has_value());
}

// Two readers follow the removals, each by its own cursor: a fast reader's reads never cost the slow one an entry, a
// cursor let go holds nothing back, and one that starts following part-way through reads only what comes after.
TEST(PlacementExecutorTests, EachRemovalReaderReadsEveryRemovalOnce) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	PlacementExecutor executor(registry);
	executor.initialize();

	std::vector<world::WorldPoint> bushes;
	for (int index = 0; index < 6; ++index) {
		bushes.push_back(at(10.0F + static_cast<float>(index) * 5.0F, 20.0F));
	}
	const world::ChunkCoordinate chunk = bushes.front().chunk();
	AsyncChunkPlacementResult	 result{};
	result.coord = chunk;
	for (const world::WorldPoint point : bushes) {
		result.spatialIndex.insert(placedAt("BerryBush", point));
	}
	executor.storeChunkResult(std::move(result));
	const auto readAll = [&](const RemovalCursor& cursor) {
		std::vector<world::WorldPoint> points;
		executor.readRemovals(cursor, [&](const PlacementExecutor::RemovedEntity& removed) { points.push_back(removed.point); });
		return points;
	};

	RemovalCursor		slow = executor.followRemovals();
	const RemovalCursor fast = executor.followRemovals();
	ASSERT_TRUE(executor.removeEntity(chunk, bushes[0], "BerryBush"));
	ASSERT_TRUE(executor.removeEntity(chunk, bushes[1], "BerryBush"));
	EXPECT_EQ(readAll(fast), (std::vector{bushes[0], bushes[1]}));
	ASSERT_TRUE(executor.removeEntity(chunk, bushes[2], "BerryBush"));
	EXPECT_EQ(readAll(fast), std::vector{bushes[2]});
	EXPECT_EQ(executor.removalsHeld(), 3U) << "the slow reader has read none";

	const RemovalCursor late = executor.followRemovals();
	ASSERT_TRUE(executor.removeEntity(chunk, bushes[3], "BerryBush"));
	EXPECT_EQ(readAll(late), std::vector{bushes[3]}) << "followed part-way through: nothing older";
	EXPECT_EQ(readAll(slow), (std::vector{bushes[0], bushes[1], bushes[2], bushes[3]}));
	EXPECT_EQ(readAll(fast), std::vector{bushes[3]});
	EXPECT_EQ(executor.removalsHeld(), 0U) << "every reader has read them all";

	ASSERT_TRUE(executor.removeEntity(chunk, bushes[4], "BerryBush"));
	ASSERT_TRUE(executor.removeEntity(chunk, bushes[5], "BerryBush"));
	EXPECT_EQ(readAll(fast), (std::vector{bushes[4], bushes[5]}));
	EXPECT_EQ(readAll(late), (std::vector{bushes[4], bushes[5]}));
	EXPECT_EQ(executor.removalsHeld(), 2U) << "held for the slow reader";
	slow = RemovalCursor{};
	EXPECT_EQ(readAll(fast), std::vector<world::WorldPoint>{});
	EXPECT_EQ(executor.removalsHeld(), 0U) << "a cursor let go releases what it had yet to read";
}

// A removal says exactly where the index held the entity, though it is asked for by a point, which is a whole step of the
// planet's lattice and so a fraction of a millimetre off.
TEST(PlacementExecutorTests, ARemovalNamesTheOffsetTheIndexHeld) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	for (const world::test::TestPlace& place : world::test::kTestPlaces) {
		SCOPED_TRACE(place.name);
		PlacementExecutor			 executor(registry);
		const RemovalCursor			 cursor = executor.followRemovals();
		const world::ChunkCoordinate chunk = world::test::pointAt(place).chunk();
		PlacedEntity				 tuft;
		tuft.defName = "Tuft";
		tuft.offset = *ChunkOffset::fromMeters({123.456789, -87.654321});
		AsyncChunkPlacementResult result{};
		result.coord = chunk;
		result.add(tuft);
		executor.storeChunkResult(std::move(result));

		const world::WorldPoint asked = tuft.point(chunk);
		ASSERT_NE(ChunkOffset::fromMeters(world::WorldGrid::active().metersFromMiddle(chunk, asked)), tuft.offset)
			<< "the point asked for gives the offset back, so this shows nothing";
		ASSERT_TRUE(executor.removeEntity(chunk, asked, "Tuft"));
		std::vector<ChunkOffset> removed;
		executor.readRemovals(cursor, [&](const PlacementExecutor::RemovedEntity& entry) { removed.push_back(entry.storedOffset); });
		EXPECT_EQ(removed, std::vector{tuft.offset});
	}
}

// Of two tufts less than a millimetre apart, the one the log names is the one that leaves the index.
TEST(PlacementExecutorTests, ARemovalTakesTheTuftItNamesFromBesideAnother) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	PlacementExecutor			 executor(registry);
	const RemovalCursor			 cursor = executor.followRemovals();
	const world::ChunkCoordinate chunk = world::test::origin().chunk();
	PlacedEntity				 first;
	first.defName = "Tuft";
	first.offset = *ChunkOffset::fromMeters({12.0, -8.0});
	PlacedEntity second = first;
	second.offset = *ChunkOffset::fromMeters({12.0009, -8.0});
	AsyncChunkPlacementResult result{};
	result.coord = chunk;
	result.add(first);
	result.add(second);
	executor.storeChunkResult(std::move(result));

	// A point is rounded, so look for one that is within reach of the second alone.
	const SpatialIndex&				 index = *executor.getChunkIndex(chunk);
	std::optional<world::WorldPoint> asked;
	for (double east = 12.0009; east < 12.003 && !asked; east += 0.0001) {
		const world::WorldPoint	  point = world::WorldPoint::fromMiddle(chunk, {east, -8.0});
		const PlacedEntity* const found = index.find(world::WorldGrid::active().metersFromMiddle(chunk, point), "Tuft");
		if (found != nullptr && found->offset == second.offset) {
			asked = point;
		}
	}
	ASSERT_TRUE(asked) << "no point reaches the second alone, so this shows nothing";

	ASSERT_TRUE(executor.removeEntity(chunk, *asked, "Tuft"));
	std::vector<ChunkOffset> removed;
	executor.readRemovals(cursor, [&](const PlacementExecutor::RemovedEntity& entry) { removed.push_back(entry.storedOffset); });
	EXPECT_EQ(removed, std::vector{second.offset});
	EXPECT_NE(index.at(first.offset, "Tuft"), nullptr);
	EXPECT_EQ(index.at(second.offset, "Tuft"), nullptr);
}

// A chunk's records are what play changed in it: each removal adds its key to the chunk's table of removed entities, a
// regrowth its entry. They outlive the unloading, and the chunk stays among the recorded ones.
TEST(PlacementExecutorTests, ChunkRecordsGrowWithRemovalsAndRegrowth) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	PlacementExecutor executor(registry);
	executor.initialize();

	const world::WorldPoint		 bush = at(10.0F, 20.0F);
	const world::WorldPoint		 felled = at(30.0F, 40.0F);
	const world::WorldPoint		 alsoFelled = at(50.0F, 60.0F);
	const world::ChunkCoordinate chunk = bush.chunk();
	AsyncChunkPlacementResult	 result{};
	result.coord = chunk;
	// Each with a key of its own, which its removal is kept by
	uint64_t key = 0;
	for (const world::WorldPoint point : {bush, felled, alsoFelled}) {
		PlacedEntity entity = placedAt("BerryBush", point);
		entity.key = ++key;
		result.spatialIndex.insert(entity);
	}
	executor.storeChunkResult(std::move(result));

	const PlacementExecutor::PlacedChunkMemory stored = executor.placedChunkMemory(chunk);
	EXPECT_EQ(stored.records, 0U);
	EXPECT_GE(stored.index.entities, 3 * sizeof(PlacedEntity));

	ASSERT_TRUE(executor.removeEntity(chunk, felled, "BerryBush"));
	const size_t firstRemoved = executor.placedChunkMemory(chunk).records;
	EXPECT_GT(firstRemoved, 0U);
	// The second removal adds only its key's node to the chunk's table: the value and two links.
	ASSERT_TRUE(executor.removeEntity(chunk, alsoFelled, "BerryBush"));
	const size_t removed = executor.placedChunkMemory(chunk).records;
	EXPECT_GE(removed, firstRemoved + 2 * sizeof(void*) + sizeof(uint64_t));

	executor.startRegrowth(bush, defId(registry, "BerryBush"), 0.0, 60.0);
	const size_t regrowing = executor.placedChunkMemory(chunk).records;
	EXPECT_GT(regrowing, removed);

	executor.unloadChunk(chunk);
	const PlacementExecutor::PlacedChunkMemory unloaded = executor.placedChunkMemory(chunk);
	EXPECT_EQ(unloaded.index.total(), 0U);
	EXPECT_GT(unloaded.records, 0U);
	const std::vector<world::ChunkCoordinate> recorded = executor.recordedChunks();
	EXPECT_NE(std::find(recorded.begin(), recorded.end(), chunk), recorded.end());
}

// What is kept against the placed entities (a mark badge's top) looks again whenever an index changes: a chunk
// stored, an entity taken out, a chunk unloaded, everything cleared.
TEST(PlacementExecutorTests, TheIndexRevisionMovesWithEveryIndexChange) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	PlacementExecutor executor(registry);

	const world::WorldPoint bush = at(10.0F, 20.0F);
	uint64_t				revision = executor.indexRevision();
	const auto				moved = [&]() {
		 const bool changed = executor.indexRevision() != revision;
		 revision = executor.indexRevision();
		 return changed;
	};

	AsyncChunkPlacementResult chunk{};
	chunk.coord = bush.chunk();
	chunk.spatialIndex.insert(placedAt("BerryBush", bush));
	executor.storeChunkResult(std::move(chunk));
	EXPECT_TRUE(moved()) << "a chunk stored";

	EXPECT_TRUE(executor.removeEntity(bush.chunk(), bush, "BerryBush"));
	EXPECT_TRUE(moved()) << "an entity removed";
	EXPECT_FALSE(executor.removeEntity(bush.chunk(), bush, "BerryBush"));
	EXPECT_FALSE(moved()) << "a remove that found nothing";

	executor.unloadChunk(bush.chunk());
	EXPECT_TRUE(moved()) << "a chunk unloaded";

	executor.clear();
	EXPECT_TRUE(moved()) << "everything cleared";
	EXPECT_EQ(executor.getChunkIndex(bush.chunk()), nullptr);
}

// Lapsed entries nobody looks up again are swept as the map grows, so it can't grow without bound.
TEST(PlacementExecutorTests, LapsedRegrowthIsSweptAsTheMapGrows) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	for (int i = 0; i < 5000; ++i) {
		executor.startRegrowth(at(static_cast<float>(i), 0.0F), defId(registry, "BerryBush"), static_cast<double>(i), 1.0);
	}
	const world::WorldPoint last = at(4999.0F, 0.0F);
	EXPECT_TRUE(executor.regrowthReadyAt(last, defId(registry, "BerryBush"), 4999.5).has_value()) << "the live entry survives sweeps";
	EXPECT_FALSE(executor.regrowthReadyAt(at(0.0F, 0.0F), defId(registry, "BerryBush"), 4999.5).has_value());
	EXPECT_LE(executor.regrowthEntryCount(), 2048U) << "lapsed entries were swept, not kept for the session";
}

// ============================================================================
// Distribution::Spaced + riparian placement (forests-and-ponds PR)
// ============================================================================

namespace {
	AssetDefinition makeFloraDef(const std::string& name, world::Biome biome,
								 Distribution dist, float spawnChance, float minDist,
								 const std::string& nearType = "", float nearDist = 0.0F) {
		AssetDefinition d;
		d.defName = name;
		d.assetType = AssetType::Procedural;
		BiomePlacement bp;
		bp.biomeName = world::biomeToString(biome);
		bp.spawnChance = spawnChance;
		bp.distribution = dist;
		bp.spacing.minDistance = minDist;
		bp.nearSurface = nearType;
		bp.nearDistance = nearDist;
		d.placement.biomes.push_back(bp);
		return d;
	}
} // namespace

// A removal is of one entity and lasts the session. Tight clumps put three of one def within a few
// centimetres of each other: removing one and placing the chunk again brings back every other,
// its clump-mates included, and clear() forgets the removal.
TEST(PlacementExecutorTests, RemovalTakesOneEntityUntilClear) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	AssetDefinition clump = makeFloraDef("Flora_TestClump", world::Biome::TemperateGrassland, Distribution::Clumped, 0.05F, 0.0F);
	clump.placement.biomes.front().clumping = {.clumpSizeMin = 3, .clumpSizeMax = 3, .clumpRadiusMin = 0.02F, .clumpRadiusMax = 0.02F};
	registry.registerTestDefinition(std::move(clump));

	PlacementExecutor executor(registry);
	executor.initialize();
	const world::ChunkCoordinate coord = world::test::chunkAt(0, 0);
	const ChunkPlacementContext	 ctx = contextAt(executor, coord, 777);
	const size_t				 placed = placeChunk(executor, ctx).size();
	ASSERT_GT(placed, 3U);

	const PlacedEntity removed = executor.getChunkIndex(coord)->allEntities().front();
	ASSERT_EQ(executor.getChunkIndex(coord)->queryRadius(removed.offset.meters(), 0.1F).size(), 3U) << "its clump stands within 0.1 m of it";
	ASSERT_TRUE(executor.removeEntity(coord, removed.point(coord), removed.defName));
	executor.unloadChunk(coord);

	EXPECT_EQ(placeChunk(executor, ctx).size(), placed - 1);
	EXPECT_FALSE(executor.getChunkIndex(coord)->contains(removed.offset.meters(), removed.defName));
	EXPECT_EQ(executor.getChunkIndex(coord)->queryRadius(removed.offset.meters(), 0.1F).size(), 2U) << "its clump-mates are back";

	executor.clear();
	executor.initialize();
	EXPECT_EQ(placeChunk(executor, ctx).size(), placed);
}

TEST(PlacementExecutorTests, ClearRemovesRegrowth) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	executor.startRegrowth(at(10.0F, 20.0F), defId(registry, "BerryBush"), 0.0, 60.0);
	executor.clear();
	EXPECT_FALSE(executor.regrowthReadyAt(at(10.0F, 20.0F), defId(registry, "BerryBush"), 0.0).has_value());
}

// Ground that was only looked at leaves nothing behind, however much of it a view passes over, and what somebody harvested
// from keeps what was left in it.
TEST(PlacementExecutorTests, OnlyHarvestedPoolsOutliveTheirChunk) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	AssetDefinition bush;
	bush.defName = "Groundcover_Bush"; // groundcover needs no template
	bush.role = AssetRole::Groundcover;
	bush.capabilities.harvestable = HarvestableCapability{.totalResourceMin = 3, .totalResourceMax = 9};
	BiomePlacement placement;
	placement.biomeName = world::biomeToString(world::Biome::TemperateGrassland);
	placement.spawnChance = 0.05F;
	placement.distribution = Distribution::Spaced;
	placement.spacing.minDistance = 8.0F;
	bush.placement.biomes.push_back(placement);
	registry.registerTestDefinition(bush);
	PlacementExecutor executor(registry);
	executor.initialize();

	const std::vector<world::ChunkCoordinate> chunks = world::test::chunksAround(world::test::chunkAt(0, 0), 1);
	std::vector<std::pair<world::WorldPoint, uint32_t>> pools; // of the first chunk
	for (const world::ChunkCoordinate chunk : chunks) {
		for (const PlacedEntity& entity : placeChunk(executor, contextAt(executor, chunk, 12345))) {
			const std::optional<uint32_t> units = executor.getResourceCount(entity.point(chunk), bush.defName);
			ASSERT_TRUE(units.has_value());
			if (chunk == chunks.front()) {
				pools.emplace_back(entity.point(chunk), *units);
			}
		}
		executor.unloadChunk(chunk);
	}
	ASSERT_GT(pools.size(), 2U) << "test setup: the ground grows something";
	EXPECT_TRUE(executor.recordedChunks().empty());

	placeChunk(executor, contextAt(executor, chunks.front(), 12345));
	ASSERT_EQ(executor.decrementResourceCount(pools[0].first, bush.defName, 1), 1U);
	ASSERT_EQ(executor.decrementResourceCount(pools[1].first, bush.defName, pools[1].second), pools[1].second);
	pools[0].second -= 1;
	pools[1].second = 0;
	executor.unloadChunk(chunks.front());
	EXPECT_EQ(executor.recordedChunks(), std::vector{chunks.front()});

	placeChunk(executor, contextAt(executor, chunks.front(), 12345));
	for (const auto& [point, units] : pools) {
		EXPECT_EQ(executor.getResourceCount(point, bush.defName).value_or(0), units);
	}
	registry.clear();
}

// Regrowth and a resource pool belong to one entity, named by its position on Memory's 0.1 m grid:
// two bushes of one def within a metre never share them, and a position that drifted within
// the entity's own cell still names it.
TEST(PlacementExecutorTests, EntityStateIsPerEntity) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	const world::WorldPoint cut = at(10.3F, 20.7F);
	const world::WorldPoint neighbour = at(10.8F, 20.2F);
	const auto cellOf = [](world::WorldPoint point) { return world::WorldGrid::active().cellInChunk(point, *world::CellSize::fromMillimeters(100)); };
	std::optional<world::WorldPoint> drifted;
	for (const glm::vec2 by : {glm::vec2{0.01F, 0.01F}, {-0.01F, 0.01F}, {0.01F, -0.01F}, {-0.01F, -0.01F}}) {
		if (cellOf(cut + by) == cellOf(cut)) {
			drifted = cut + by;
		}
	}
	ASSERT_TRUE(drifted) << "test setup: some way to drift within its cell";
	executor.startRegrowth(cut, defId(registry, "BerryBush"), 0.0, 60.0);
	EXPECT_TRUE(executor.regrowthReadyAt(*drifted, defId(registry, "BerryBush"), 0.0).has_value());
	EXPECT_FALSE(executor.regrowthReadyAt(neighbour, defId(registry, "BerryBush"), 0.0).has_value()) << "the bush beside it is not regrowing";
	EXPECT_FALSE(executor.regrowthReadyAt(at(-10.3F, -20.7F), defId(registry, "BerryBush"), 0.0).has_value());

	executor.initResourceCount(cut, "BerryBush", 5);
	executor.initResourceCount(neighbour, "BerryBush", 5);
	EXPECT_EQ(executor.decrementResourceCount(cut, "BerryBush", 5), 5U);
	EXPECT_FALSE(executor.getResourceCount(cut, "BerryBush").has_value());
	EXPECT_EQ(executor.getResourceCount(neighbour, "BerryBush"), 5U) << "the other bush keeps its own pool";

	// Removing an entity takes its regrowth and pool with it, so neither outlives the plant.
	AsyncChunkPlacementResult chunk{};
	chunk.coord = neighbour.chunk();
	chunk.spatialIndex.insert(placedAt("BerryBush", neighbour));
	executor.storeChunkResult(std::move(chunk));
	executor.startRegrowth(neighbour, defId(registry, "BerryBush"), 0.0, 60.0);
	ASSERT_TRUE(executor.removeEntity(neighbour.chunk(), neighbour, "BerryBush"));
	EXPECT_FALSE(executor.regrowthReadyAt(neighbour, defId(registry, "BerryBush"), 0.0).has_value());
	EXPECT_FALSE(executor.getResourceCount(neighbour, "BerryBush").has_value());
}

// A short static is drawn from its chunk's baked mesh, so the renderer has to hear of its removal:
// the edit count of its sub-region moves, and that sub-region baked again no longer holds it. A tall
// occluder is drawn live, and the groundcover pass follows the removals themselves, so felling the one
// or taking out a grass tuft moves nothing.
TEST(PlacementExecutorTests, RemovingABakedStaticCallsForItsSubRegionToBeBakedAgain) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	// Away from the landing's chunk, so the removal's query and the bake are both measured in the chunk's frame.
	const world::ChunkCoordinate coord = world::test::chunkAt(3, -2);
	const world::WorldPoint		 middle = world::WorldPoint::fromMiddle(coord);
	const world::WorldPoint		 bush = middle + glm::vec2{70.0F, 10.0F};
	const world::WorldPoint		 neighbour = middle + glm::vec2{100.0F, 20.0F};
	const world::WorldPoint		 tree = middle + glm::vec2{10.0F, 10.0F};
	const world::WorldPoint		 tuft = middle + glm::vec2{80.0F, 30.0F};
	AssetDefinition				 grass;
	grass.defName = "TestGrass";
	grass.role = AssetRole::Groundcover;
	registry.registerTestDefinition(std::move(grass));
	PlacedEntity oak = placedAt("Oak", tree);
	oak.isTallOccluder = true;
	AsyncChunkPlacementResult chunk{};
	chunk.coord = coord;
	chunk.spatialIndex.insert(placedAt("BerryBush", bush));
	chunk.spatialIndex.insert(placedAt("BerryBush", neighbour));
	chunk.spatialIndex.insert(placedAt("TestGrass", tuft));
	chunk.spatialIndex.insert(oak);
	executor.storeChunkResult(std::move(chunk));
	EXPECT_EQ(executor.staticEdits(coord), nullptr) << "a chunk as stored is level with its bake";

	cedar::TessellatedMesh triangle;
	triangle.vertices = {{0.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}};
	triangle.indices = {0, 1, 2};
	const TemplateLookup lookup = [&](const PlacedEntity&) { return &triangle; };
	const int			 bushRegion = subChunkIndexOf(world::WorldGrid::active().metersFromMiddle(coord, bush));
	ASSERT_EQ(subChunkIndexOf(world::WorldGrid::active().metersFromMiddle(coord, neighbour)), bushRegion);
	ASSERT_NE(subChunkIndexOf(world::WorldGrid::active().metersFromMiddle(coord, tree)), bushRegion);
	EXPECT_EQ(bakeSubChunkEntities(*executor.getChunkIndex(coord), bushRegion, lookup).floraMesh.entityCount, 3U);

	ASSERT_TRUE(executor.removeEntity(coord, tree, "Oak"));
	EXPECT_EQ(executor.staticEdits(coord), nullptr) << "a felled tree was never in the bake";
	ASSERT_TRUE(executor.removeEntity(coord, tuft, "TestGrass"));
	EXPECT_EQ(executor.staticEdits(coord), nullptr) << "nor was a tuft";

	ASSERT_TRUE(executor.removeEntity(coord, bush, "BerryBush"));
	const PlacementExecutor::StaticEdits* edits = executor.staticEdits(coord);
	ASSERT_NE(edits, nullptr);
	for (int region = 0; region < kSubChunkCount; ++region) {
		EXPECT_EQ(edits->baked[static_cast<size_t>(region)], region == bushRegion ? 1U : 0U) << "sub-region " << region;
	}

	const BakedSubChunkCPUData rebaked = bakeSubChunkEntities(*executor.getChunkIndex(coord), bushRegion, lookup);
	EXPECT_EQ(rebaked.floraMesh.entityCount, 1U) << "only the neighbour is left to draw";
	ASSERT_EQ(rebaked.floraMesh.vertices.size(), 3U);
	EXPECT_NEAR(rebaked.floraMesh.vertices[0].position.x, 100.0F, 0.001F) << "measured from the chunk's middle";
	EXPECT_NEAR(rebaked.floraMesh.vertices[0].position.y, 20.0F, 0.001F);

	executor.unloadChunk(coord);
	EXPECT_EQ(executor.staticEdits(coord), nullptr) << "a reloaded chunk starts level with its new bake";
}

// ============================================================================
// Placement golden
// ============================================================================

namespace {

	uint64_t fnvMix(uint64_t hash, const void* data, size_t size) {
		const auto* bytes = static_cast<const unsigned char*>(data);
		for (size_t i = 0; i < size; ++i) {
			hash ^= bytes[i];
			hash *= 0x100000001B3ULL;
		}
		return hash;
	}

	// All that placement draws of each: name, place, rotation, scale, tint, age class, and variant.
	uint64_t placementHash(const std::vector<PlacedEntity>& entities) {
		uint64_t hash = 0xCBF29CE484222325ULL;
		for (const PlacedEntity& e : entities) {
			hash = fnvMix(hash, e.defName.data(), e.defName.size() + 1);
			const float	   fields[] = {e.rotation, e.scale, e.colorTint.r, e.colorTint.g, e.colorTint.b, e.colorTint.a};
			const int32_t  place[] = {e.offset.xMicrometers(), e.offset.yMicrometers()};
			const uint16_t traits[] = {e.traits.ageClass, e.traits.variant};
			hash = fnvMix(hash, place, sizeof(place));
			hash = fnvMix(hash, fields, sizeof(fields));
			hash = fnvMix(hash, traits, sizeof(traits));
		}
		return hash;
	}

	const std::vector<AgeClass> kTreeAges{
		{.name = "sapling", .weight = 0.25F, .variants = 4, .yieldScale = 0.25F, .workScale = 0.35F},
		{.name = "mature", .weight = 0.55F, .variants = 8},
		{.name = "veteran", .weight = 0.20F, .variants = 4, .yieldScale = 1.8F, .workScale = 1.6F},
	};

	// A spaced oak and maple with age classes, clumped bushes, and uniform rocks in a forest. `oakScale` is the
	// oak's own placement scale range.
	void registerGoldenDefs(AssetRegistry& registry, PlacementScale oakScale = {}) {
		registry.clear();
		AssetDefinition oak = makeFloraDef("Golden_Oak", world::Biome::TemperateDeciduousForest, Distribution::Spaced, 0.45F, 3.0F);
		oak.ageClasses = kTreeAges;
		oak.placement.scale = oakScale;
		registry.registerTestDefinition(oak);

		AssetDefinition maple = makeFloraDef("Golden_Maple", world::Biome::TemperateDeciduousForest, Distribution::Spaced, 0.40F, 2.8F);
		BiomePlacement lone;
		lone.biomeName = world::biomeToString(world::Biome::TemperateGrassland);
		lone.spawnChance = 0.01F;
		lone.distribution = Distribution::Spaced;
		lone.spacing.minDistance = 12.0F;
		maple.placement.biomes.push_back(lone);
		maple.ageClasses = kTreeAges;
		registry.registerTestDefinition(maple);

		registry.registerTestDefinition(makeFloraDef("Golden_Bush", world::Biome::TemperateDeciduousForest, Distribution::Clumped, 0.01F, 0.0F));

		AssetDefinition rock = makeFloraDef("Golden_Rock", world::Biome::TemperateGrassland, Distribution::Uniform, 0.02F, 0.0F);
		rock.maxRandomRotation = 3.14159265F;
		BiomePlacement forestRock = rock.placement.biomes.front();
		forestRock.biomeName = world::biomeToString(world::Biome::TemperateDeciduousForest);
		rock.placement.biomes.push_back(forestRock);
		registry.registerTestDefinition(rock);
	}

	ChunkPlacementContext goldenContext(const PlacementExecutor& executor, world::ChunkCoordinate coord) {
		static const std::shared_ptr<const world::PlanetGround> forest = assets::testing::dryPlanet(worldgen::Biome::TemperateDeciduousForest);
		return assets::testing::contextOn(forest, executor, coord, 424242);
	}

	struct GoldenChunk {
		world::test::TestPlace place;
		size_t				   count;
		uint64_t			   hash;
	};

} // namespace

// Placement of every entity, for a fixed seed, matches the golden. The draws are
// explicit hashes and maps, so the golden holds with every compiler and standard library. A change to the draws, to the
// order of the spots, or to how many trees the grove field lets through changes it.
TEST(PlacementExecutorTests, PlacementMatchesGolden) {
	auto& registry = AssetRegistry::Get();
	registerGoldenDefs(registry);
	PlacementExecutor executor(registry);
	executor.initialize();

	const GoldenChunk golden[] = {
		{world::test::kTestPlaces[0], 8529, 0xbf871c58044ebf71ULL},
		{world::test::kTestPlaces[4], 8696, 0x8a033af1ac2122bdULL},
		{world::test::kTestPlaces[5], 8787, 0xe31c36fb442cbad1ULL},
	};
	for (const GoldenChunk& expected : golden) {
		SCOPED_TRACE(expected.place);
		const world::ChunkCoordinate	chunk = world::test::pointAt(expected.place).chunk();
		const std::vector<PlacedEntity> entities = executor.computeChunkEntities(goldenContext(executor, chunk)).entities;
		EXPECT_EQ(entities.size(), expected.count);
		EXPECT_EQ(placementHash(entities), expected.hash);
	}
}

namespace {

	bool sameEntity(const PlacedEntity& a, const PlacedEntity& b) {
		return a.defName == b.defName && a.offset == b.offset && a.key == b.key && a.rotation == b.rotation &&
			   a.scale == b.scale && a.colorTint == b.colorTint && a.traits == b.traits;
	}

	bool sameEntities(const std::vector<PlacedEntity>& a, const std::vector<PlacedEntity>& b) {
		return std::equal(a.begin(), a.end(), b.begin(), b.end(), sameEntity);
	}

	PlacementRelationship relationship(RelationshipKind kind, EntityRef::Type type, const std::string& target, float distance, float factor) {
		PlacementRelationship made;
		made.kind = kind;
		made.target = {.type = type, .value = target};
		made.distance = distance;
		made.strength = factor;
		made.penalty = factor;
		return made;
	}

} // namespace

// A spot's draws are its own: a lake that takes some moves nothing any other draws, of its def or another, so every
// thing on dry ground stands, turns, scales, and tints as it does with no lake there.
TEST(PlacementExecutorTests, ALakeMovesNothingThatStandsOnDryGround) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	AssetDefinition rock = makeFloraDef("Veto_Rock", world::Biome::TemperateGrassland, Distribution::Uniform, 0.05F, 0.0F);
	rock.maxRandomRotation = 3.0F;
	registry.registerTestDefinition(rock);
	registry.registerTestDefinition(makeFloraDef("Veto_Stone", world::Biome::TemperateGrassland, Distribution::Uniform, 0.03F, 0.0F));
	const geometry::globe::Planet&		 planet = world::WorldGrid::active().planet();
	assets::globe::test_support::PlantWorld land(planet, worldgen::Biome::TemperateGrassland);

	const world::ChunkCoordinate				  coord = world::test::chunkAt(2, -1);
	const std::vector<assets::globe::PlacedPlant> dry = land.place(coord);
	land.water.push_back(world::globe::test_support::makeLake(
		planet, {.shore = (world::test::origin(coord) + glm::dvec2(0.0, 60.0)).place(), .shoreMeters = 220.0, .acrossMeters = 130.0}
	));
	const assets::globe::test_support::PlantWorld::Ground ground(land, coord);
	const std::vector<assets::globe::PlacedPlant>		  wet = land.place(coord);

	std::vector<assets::globe::PlacedPlant> expected;
	std::ranges::copy_if(dry, std::back_inserter(expected), [&](const assets::globe::PlacedPlant& plant) { return !ground.answers.isInsideWater(plant.place); });
	ASSERT_GT(dry.size(), expected.size() + 100) << "the lake should take many";
	ASSERT_GT(expected.size(), 1000U);
	EXPECT_EQ(wet.size(), expected.size());
	EXPECT_TRUE(wet == expected);
	registry.clear();
}

// Affinities and avoidances of a def's own kind scale the spawn chance where a plant would stand, as the asset files ask:
// one that avoids its own kind thins out, and one drawn to its own kind fills in.
TEST(PlacementExecutorTests, ItsOwnKindScalesTheSpawnChance) {
	const auto countWith = [](std::optional<PlacementRelationship> rule) {
		auto& registry = AssetRegistry::Get();
		registry.clear();
		AssetDefinition plant = makeFloraDef("Kin_Plant", world::Biome::TemperateGrassland, Distribution::Uniform, 0.3F, 0.0F);
		if (rule) {
			plant.placement.relationships.push_back(*rule);
		}
		registry.registerTestDefinition(plant);
		PlacementExecutor executor(registry);
		executor.initialize();
		return executor.computeChunkEntities(contextAt(executor, world::test::chunkAt(1, 1), 31)).entities.size();
	};
	const size_t plain = countWith(std::nullopt);
	const size_t avoiding = countWith(relationship(RelationshipKind::Avoids, EntityRef::Type::Same, "", 5.0F, 0.2F));
	const size_t liking = countWith(relationship(RelationshipKind::Affinity, EntityRef::Type::Same, "", 5.0F, 2.0F));
	EXPECT_LT(avoiding, plain * 8 / 10) << plain << " plain";
	EXPECT_GT(liking, plain * 11 / 10) << plain << " plain";
	AssetRegistry::Get().clear();
}

TEST(PlacementExecutorTests, APlantGrowsInItsOwnBiomesAlone) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	registry.registerTestDefinition(makeFloraDef("Biome_Grass", world::Biome::TemperateGrassland, Distribution::Uniform, 0.3F, 0.0F));
	registry.registerTestDefinition(makeFloraDef("Biome_Fern", world::Biome::TemperateDeciduousForest, Distribution::Uniform, 0.3F, 0.0F));
	const world::ChunkCoordinate chunk = world::test::chunkAt(0, 0);
	for (const auto& [biome, name] : {std::pair(worldgen::Biome::TemperateGrassland, "Biome_Grass"), std::pair(worldgen::Biome::TemperateDeciduousForest, "Biome_Fern")}) {
		const assets::globe::test_support::PlantWorld land(world::WorldGrid::active().planet(), biome);
		const std::vector<assets::globe::PlacedPlant> plants = land.place(chunk);
		ASSERT_GT(plants.size(), 100U) << name;
		EXPECT_TRUE(std::ranges::all_of(plants, [&](const assets::globe::PlacedPlant& plant) { return plant.kind == land.kindOf(name); })) << name;
	}
	registry.clear();
}

// Clumps that need water near stand along a river, near.distance and their own spread from it at most, and never in it.
TEST(PlacementExecutorTests, RiparianFloraSpawnsNearWater) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	registry.registerTestDefinition(makeFloraDef("Flora_TestReed", world::Biome::BorealForest, Distribution::Clumped, 0.6F, 0.0F, "Water", 3.0F));
	const geometry::globe::Planet&				 planet = world::WorldGrid::active().planet();
	const world::ChunkCoordinate				 chunk = world::test::chunkAt(0, 0);
	assets::globe::test_support::PlantWorld land(planet, worldgen::Biome::BorealForest);
	EXPECT_TRUE(land.place(chunk).empty()) << "no water anywhere";

	land.water = world::globe::test_support::makeRiver({.planet = planet, .middle = world::test::origin(chunk).place()});
	const assets::globe::test_support::PlantWorld::Ground ground(land, chunk);
	const std::vector<assets::globe::PlacedPlant>		  reeds = land.place(chunk);
	ASSERT_GT(reeds.size(), 200U) << "near-water flora should appear along the river";
	for (const assets::globe::PlacedPlant& reed : reeds) {
		EXPECT_FALSE(ground.answers.isInsideWater(reed.place));
		EXPECT_LE(ground.answers.metersToWater(reed.place, 20.0), 6.0);
	}
	registry.clear();
}

// A land surface rule (near="Mud", as the reeds have) reads the painted land: it grows by the mud, and nowhere else.
TEST(PlacementExecutorTests, NearSurfaceReadsThePaintedLand) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	registry.registerTestDefinition(makeFloraDef("Flora_TestBankReed", world::Biome::BorealForest, Distribution::Uniform, 0.6F, 0.0F, "Mud", 1.0F));
	const geometry::globe::Planet&				 planet = world::WorldGrid::active().planet();
	const world::ChunkCoordinate				 chunk = world::test::chunkAt(0, 0);
	assets::globe::test_support::PlantWorld land(planet, worldgen::Biome::BorealForest);
	EXPECT_TRUE(land.place(chunk).empty()) << "no mud anywhere";

	land.water = world::globe::test_support::makeRiver({.planet = planet, .middle = world::test::origin(chunk).place()});
	const assets::globe::test_support::PlantWorld::Ground ground(land, chunk);
	const std::vector<assets::globe::PlacedPlant>		  reeds = land.place(chunk);
	ASSERT_GT(reeds.size(), 50U) << "flora should grow by the mud";
	for (const assets::globe::PlacedPlant& reed : reeds) {
		const geometry::globe::Frame round(planet, reed.place);
		bool						 isByMud = false;
		for (double reach = 0.0; reach <= 1.25 && !isByMud; reach += 0.125) {
			for (int way = 0; way < 16 && !isByMud; ++way) {
				const double angle = way * std::numbers::pi / 8.0;
				isByMud = ground.answers.surfaceAt(round.toPlace(reach * glm::dvec2(std::cos(angle), std::sin(angle)))) == world::Surface::Mud;
			}
		}
		// By the border the mud can be the next chunk's, which this one's answers don't have.
		const bool isByBorder = std::ranges::any_of(land.allChunks.border(chunk), [&](const world::globe::MeshPoint& point) {
			return geometry::globe::groundDistanceMeters(planet, land.allChunks.mesh().place(point), reed.place) < 3.0;
		});
		EXPECT_TRUE(isByMud || isByBorder);
	}
	registry.clear();
}

// A neighbour's plant that a relationship lifts past its own chance counts over the border too, though this chunk has to
// work out for itself what stands near it there.
TEST(PlacementExecutorTests, ABorderCountsThePlantsThatARelationshipLifts) {
	constexpr float kLiftedChance = 0.15F;
	constexpr float kShyChance = 0.3F;
	constexpr float kReach = 5.0F;
	auto&			registry = AssetRegistry::Get();
	registry.clear();
	registry.registerTestDefinition(makeFloraDef("Lift_First", world::Biome::TemperateGrassland, Distribution::Uniform, 0.15F, 0.0F));
	AssetDefinition lifted = makeFloraDef("Lift_Lifted", world::Biome::TemperateGrassland, Distribution::Uniform, kLiftedChance, 0.0F);
	lifted.placement.relationships.push_back(relationship(RelationshipKind::Affinity, EntityRef::Type::DefName, "Lift_First", kReach, 2.0F));
	registry.registerTestDefinition(lifted);
	AssetDefinition shy = makeFloraDef("Lift_Shy", world::Biome::TemperateGrassland, Distribution::Uniform, kShyChance, 0.0F);
	shy.placement.relationships.push_back(relationship(RelationshipKind::Avoids, EntityRef::Type::DefName, "Lift_Lifted", kReach, 0.0F));
	registry.registerTestDefinition(shy);

	const geometry::globe::Planet&						planet = world::WorldGrid::active().planet();
	const assets::globe::test_support::PlantWorld land(planet, worldgen::Biome::TemperateGrassland);
	const world::ChunkCoordinate						chunk = world::test::chunkAt(0, 0);
	std::vector<world::ChunkCoordinate>					chunks = land.allChunks.neighbours(chunk);
	const std::size_t									sides = chunks.size();
	chunks.push_back(chunk);

	struct Standing {
		geometry::globe::Place place;
		bool				   isNeighbours;
		bool				   wasLifted; // stands only for what is near it
	};
	std::vector<Standing>			 standing;
	std::set<geometry::globe::Place> shyOnes;
	for (std::size_t side = 0; side < chunks.size(); ++side) {
		std::set<geometry::globe::Place> alone;
		for (const auto& spot : land.spots("Lift_Lifted", chunks[side])) {
			if (spot.chance < static_cast<double>(kLiftedChance)) {
				alone.insert(spot.place);
			}
		}
		for (const assets::globe::PlacedPlant& plant : land.place(chunks[side])) {
			if (plant.kind == land.kindOf("Lift_Lifted")) {
				standing.push_back({plant.place, side != sides, !alone.contains(plant.place)});
			} else if (plant.kind == land.kindOf("Lift_Shy") && side == sides) {
				shyOnes.insert(plant.place);
			}
		}
	}
	// In metres on flat ground, which over a few of them is a millimetre off at most and tells who is worth measuring.
	const geometry::globe::Frame frame = land.allChunks.frame(chunk);
	std::vector<glm::dvec2>		 flat;
	std::ranges::transform(standing, std::back_inserter(flat), [&](const Standing& each) { return frame.toMeters(each.place); });
	std::size_t liftedOverABorder = 0; // kept off by such plants of a neighbour alone
	for (const auto& spot : land.spots("Lift_Shy", chunk)) {
		if (spot.chance >= static_cast<double>(kShyChance)) {
			continue;
		}
		const glm::dvec2 at = frame.toMeters(spot.place);
		bool			 isKeptOff = false;
		bool			 isLiftedOverABorder = true;
		for (std::size_t i = 0; i < standing.size(); ++i) {
			const Standing& each = standing[i];
			if (glm::length(flat[i] - at) > static_cast<double>(kReach) + 1.0) {
				continue;
			}
			if (geometry::globe::groundDistanceMeters(planet, spot.place, each.place) <= static_cast<double>(kReach)) {
				isKeptOff = true;
				isLiftedOverABorder = isLiftedOverABorder && each.wasLifted && each.isNeighbours;
			}
		}
		EXPECT_EQ(shyOnes.contains(spot.place), !isKeptOff);
		liftedOverABorder += isKeptOff && isLiftedOverABorder ? 1 : 0;
	}
	EXPECT_GT(shyOnes.size(), 100U);
	EXPECT_GT(liftedOverABorder, 0U);
	registry.clear();
}

// The shipped oak and maple keep each other's crowns apart by <crownSpacing>, a thicket core tightening it at most to
// (1 - kThicketTighten), so no two trunks ever overlap.
TEST(PlacementExecutorTests, ShippedCrownsKeepApartAndNoTrunksOverlap) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	ASSERT_TRUE(loadShipped(registry, "flora/OakTree"));
	ASSERT_TRUE(loadShipped(registry, "flora/MapleTree"));
	PlacementExecutor executor(registry);
	executor.initialize();
	const world::ChunkCoordinate	chunk = world::test::chunkAt(0, 0);
	const std::vector<PlacedEntity> trees = placeChunk(executor, goldenContext(executor, chunk));
	ASSERT_GT(trees.size(), 1000U);

	const auto crownOf = [&](const PlacedEntity& tree) { return assets::globe::steppedCrown(assets::globe::crownRadius(*registry.getTemplate(tree.templateId))); };
	const auto trunkOf = [&](const PlacedEntity& tree) {
		return registry.getDefinition(tree.defName)->collisionFor(tree.traits.ageClass).halfExtentsMeters.x * tree.scale;
	};
	const float spacing = registry.getDefinition("Flora_TreeOak")->placement.crownSpacing * (1.0F - world::grove::kThicketTighten);
	// Every pair the checks below can fail stands within the largest gap either asks for.
	float largestCrown = 0.0F;
	float largestTrunk = 0.0F;
	for (const PlacedEntity& tree : trees) {
		largestCrown = std::max(largestCrown, crownOf(tree));
		largestTrunk = std::max(largestTrunk, trunkOf(tree));
	}
	const SpatialIndex* index = executor.getChunkIndex(chunk);
	for (const PlacedEntity& tree : trees) {
		const float crown = crownOf(tree);
		const float trunk = trunkOf(tree);
		const float reach = std::max(spacing * (crown + largestCrown), (trunk + largestTrunk) * std::sqrt(2.0F)) + 0.01F;
		for (const PlacedEntity* other : index->queryRadius(tree.offset.meters(), reach)) {
			if (other->offset == tree.offset) {
				continue;
			}
			const float otherCrown = crownOf(*other);
			const float need = spacing * (crown + otherCrown) * (0.5F + 0.5F * std::min(crown, otherCrown) / std::max(crown, otherCrown));
			const glm::vec2 gap = glm::abs(glm::vec2(other->offset.meters() - tree.offset.meters()));
			const float		apart = glm::length(gap);
			ASSERT_GE(apart, need - 1e-3F) << tree.defName << " and " << other->defName << " crowd each other";
			ASSERT_GT(std::max(gap.x, gap.y), trunk + trunkOf(*other)) << "trunks, which are square, overlap";
		}
	}
	registry.clear();
}

// Defs place the same whatever order the registry loaded them in: the spawn order, and with it what each def's
// relationships and spacing read, comes from their names.
TEST(PlacementExecutorTests, PlacementIsTheSameWhateverOrderDefsLoadIn) {
	std::vector<AssetDefinition> defs;
	defs.push_back(makeFloraDef("Order_Tree", world::Biome::TemperateGrassland, Distribution::Spaced, 0.2F, 6.0F));
	for (const char* name : {"Order_Rock", "Order_Stone", "Order_Pebble", "Order_Boulder"}) {
		AssetDefinition rock = makeFloraDef(name, world::Biome::TemperateGrassland, Distribution::Uniform, 0.03F, 0.0F);
		rock.placement.relationships.push_back(relationship(RelationshipKind::Avoids, EntityRef::Type::DefName, "Order_Tree", 4.0F, 0.2F));
		rock.placement.relationships.push_back(relationship(RelationshipKind::Avoids, EntityRef::Type::Same, "", 3.0F, 0.0F));
		defs.push_back(rock);
	}
	for (const char* name : {"Order_Bush", "Order_Shrub", "Order_Fern"}) {
		AssetDefinition bush = makeFloraDef(name, world::Biome::TemperateGrassland, Distribution::Clumped, 0.01F, 0.0F);
		bush.placement.relationships.push_back(relationship(RelationshipKind::Affinity, EntityRef::Type::DefName, "Order_Tree", 5.0F, 2.0F));
		bush.placement.relationships.push_back(relationship(RelationshipKind::Avoids, EntityRef::Type::DefName, "Order_Rock", 4.0F, 0.0F));
		defs.push_back(bush);
	}

	struct Placed {
		std::vector<std::string>  loaded;
		std::vector<std::string>  spawnOrder;
		std::vector<PlacedEntity> entities;
	};
	auto placeLoading = [&](bool reversed) {
		auto& registry = AssetRegistry::Get();
		registry.clear();
		for (size_t i = 0; i < defs.size(); ++i) {
			registry.registerTestDefinition(defs[reversed ? defs.size() - 1 - i : i]);
		}
		PlacementExecutor executor(registry);
		executor.initialize();
		return Placed{
			registry.getDefinitionNames(), executor.getSpawnOrder(),
			executor.computeChunkEntities(contextAt(executor, world::test::chunkAt(-3, 4), 99)).entities
		};
	};
	const Placed forward = placeLoading(false);
	const Placed backward = placeLoading(true);
	ASSERT_NE(forward.loaded, backward.loaded) << "the registry should list its defs in load order";
	EXPECT_EQ(forward.spawnOrder, backward.spawnOrder);
	ASSERT_GT(forward.entities.size(), 500U);
	EXPECT_TRUE(sameEntities(forward.entities, backward.entities));
	AssetRegistry::Get().clear();
}

// A box is laid in the asker's axes: it finds what stands in it, edges included, over a border, and by chunk.
TEST(PlacementExecutorTests, ABoxFindsWhatStandsInItOverABorder) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	registry.registerTestDefinition(makeFloraDef("Box_Grass", world::Biome::TemperateGrassland, Distribution::Uniform, 0.5F, 0.0F));
	PlacementExecutor executor(registry);
	executor.initialize();
	// East of the middle of a chunk until the next begins, and 20 m back
	const world::ChunkCoordinate west = world::test::chunkAt(0, 0);
	double						 border = 0.0;
	while (at(static_cast<float>(border), 10.0F).chunk() == west) {
		border += 1.0;
	}
	const world::ChunkCoordinate east = at(static_cast<float>(border), 10.0F).chunk();
	const world::WorldPoint		 low = world::test::origin() + glm::dvec2(border - 20.0, 0.0);
	const glm::vec2				 size(45.0F, 30.0F);
	size_t						 expected = 0;
	for (const world::ChunkCoordinate chunk : {west, east}) {
		for (const PlacedEntity& entity : placeChunk(executor, contextAt(executor, chunk, 3))) {
			const glm::vec2 inBox = world::offset(low, entity.point(chunk));
			expected += inBox.x >= 0.0F && inBox.y >= 0.0F && inBox.x <= size.x && inBox.y <= size.y ? 1 : 0;
		}
	}
	EXPECT_GT(executor.placedIn(west, low, size).size(), 0U);
	EXPECT_GT(executor.placedIn(east, low, size).size(), 0U);
	EXPECT_EQ(executor.placedIn(low, size).size(), expected);
	EXPECT_EQ(executor.placedIn(west, low, size).size() + executor.placedIn(east, low, size).size(), expected);
	EXPECT_TRUE(executor.placedIn(world::test::chunkAt(2, 0), low, size).empty()) << "not placed";
	registry.clear();
}

// A def's own scale range replaces the shared one and draws as many values, so its
// scales move into the range and nothing else in the chunk moves.
TEST(PlacementExecutorTests, DefScaleRangeMovesOnlyThatDefsScale) {
	auto& registry = AssetRegistry::Get();
	const world::ChunkCoordinate coord = world::test::chunkAt(3, -2);

	registerGoldenDefs(registry);
	PlacementExecutor shared(registry);
	shared.initialize();
	const auto before = shared.computeChunkEntities(goldenContext(shared, coord)).entities;

	constexpr PlacementScale kNarrow{0.93F, 1.07F};
	registerGoldenDefs(registry, kNarrow);
	PlacementExecutor narrowed(registry);
	narrowed.initialize();
	const auto after = narrowed.computeChunkEntities(goldenContext(narrowed, coord)).entities;

	ASSERT_EQ(after.size(), before.size());
	size_t oaks = 0;
	for (size_t i = 0; i < after.size(); ++i) {
		ASSERT_EQ(after[i].defName, before[i].defName);
		EXPECT_EQ(after[i].offset, before[i].offset);
		EXPECT_EQ(after[i].rotation, before[i].rotation);
		EXPECT_EQ(after[i].colorTint, before[i].colorTint);
		if (after[i].defName == "Golden_Oak") {
			++oaks;
			EXPECT_GE(after[i].scale, kNarrow.min);
			EXPECT_LE(after[i].scale, kNarrow.max);
		} else {
			EXPECT_EQ(after[i].scale, before[i].scale);
		}
	}
	EXPECT_GT(oaks, 100U);
}

// The forest floor's canopy cover comes from the tree defs: a biome the trees stand in densely is
// closed canopy, one with lone trees is open land, and non-trees (rocks) count for nothing.
TEST(PlacementExecutorTests, CanopyCoverComesFromTheTreeDefs) {
	auto& registry = AssetRegistry::Get();
	registerGoldenDefs(registry);
	AssetDefinition pine = makeFloraDef("Cover_Pine", world::Biome::MontaneForest, Distribution::Spaced, 0.2F, 3.0F);
	pine.placement.groups = {"trees"};
	registry.registerTestDefinition(pine);
	AssetDefinition oak = *registry.getDefinition("Golden_Oak");
	oak.placement.groups = {"trees"};
	registry.registerTestDefinition(oak);
	AssetDefinition maple = *registry.getDefinition("Golden_Maple");
	maple.placement.groups = {"trees"};
	registry.registerTestDefinition(maple);

	const world::grove::CanopyCover cover = canopyCoverFromDefinitions(registry);
	EXPECT_EQ(cover.at(world::Biome::TemperateDeciduousForest), 1.0F); // (0.45 + 0.40) / 16 a m2
	EXPECT_EQ(cover.at(world::Biome::TemperateGrassland), 0.0F);		  // a lone maple, 0.01 / 16
	EXPECT_NEAR(cover.at(world::Biome::MontaneForest), (0.2F / 16.0F - kCanopyOpenDensity) / (kCanopyClosedDensity - kCanopyOpenDensity), 1e-6F);
	EXPECT_EQ(cover.at(world::Biome::HotDesert), 0.0F);
	registry.clear();
}
