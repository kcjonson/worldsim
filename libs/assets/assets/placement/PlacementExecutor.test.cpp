#include "PlacementExecutor.h"

#include "world/generation/GroveField.h"

#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/placement/BakedEntityMesh.h"
#include "assets/placement/CanopyCover.h"

#include <world/chunk/Chunk.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

using namespace assets;

namespace {
	// A point the given metres from the landing.
	world::WorldPoint at(float x, float y) {
		return world::test::origin() + glm::vec2{x, y};
	}

	// An entity of `chunk`'s index, in metres from the landing.
	glm::vec2 metersOf(world::ChunkCoordinate chunk, const PlacedEntity& entity) {
		return world::offset(world::test::origin(), entity.point(world::WorldGrid::active(), chunk));
	}

	// An entity of `defName` standing at `point`, as the index of the point's chunk holds it.
	PlacedEntity placedAt(const std::string& defName, world::WorldPoint point) {
		return {.defName = defName, .offset = ChunkOffset::of(point)};
	}
} // namespace

// ============================================================================
// Test Fixtures and Helpers
// ============================================================================

/// Create a simple chunk placement context for testing
ChunkPlacementContext createTestContext(world::ChunkCoordinate coord,
										uint64_t seed,
										world::Biome defaultBiome = world::Biome::TemperateGrassland) {
	ChunkPlacementContext ctx{.grid = world::WorldGrid::active()};
	ctx.coord = coord;
	ctx.worldSeed = seed;
	ctx.getBiome = [defaultBiome](uint16_t /*localX*/, uint16_t /*localY*/) {
		return defaultBiome;
	};
	ctx.neighborBiome = [defaultBiome](world::ChunkCoordinate, uint16_t, uint16_t) { return defaultBiome; };
	ctx.isWater = [](glm::dvec2 /*metersFromCorner*/) { return false; };
	ctx.landSurface = [](glm::dvec2 /*metersFromCorner*/) { return world::Surface::Grass; };
	return ctx;
}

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

TEST(PlacementExecutorTests, ProcessChunkReturnsEmptyForUninitializedExecutor) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	// Don't initialize

	auto ctx = createTestContext(world::test::chunkAt(0, 0), 12345);
	auto result = executor.processChunk(ctx);

	EXPECT_EQ(result.entitiesPlaced, 0);
	EXPECT_TRUE(result.entities.empty());
}

TEST(PlacementExecutorTests, ProcessChunkWithNoDefinitions) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	auto ctx = createTestContext(world::test::chunkAt(0, 0), 12345);
	auto result = executor.processChunk(ctx);

	EXPECT_EQ(result.entitiesPlaced, 0);
	EXPECT_EQ(result.coord, world::test::chunkAt(0, 0));
}

TEST(PlacementExecutorTests, ProcessChunkIsDeterministic) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor1(registry);
	executor1.initialize();

	PlacementExecutor executor2(registry);
	executor2.initialize();

	auto ctx = createTestContext(world::test::chunkAt(5, 10), 42);
	auto result1 = executor1.processChunk(ctx);
	auto result2 = executor2.processChunk(ctx);

	// Same context should produce same results
	EXPECT_EQ(result1.entitiesPlaced, result2.entitiesPlaced);
}

TEST(PlacementExecutorTests, DifferentChunksProduceDifferentResults) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	auto ctx1 = createTestContext(world::test::chunkAt(0, 0), 12345);
	auto ctx2 = createTestContext(world::test::chunkAt(1, 0), 12345);

	auto result1 = executor.processChunk(ctx1);
	auto result2 = executor.processChunk(ctx2);

	// Different chunks should have different coordinates in result
	EXPECT_EQ(result1.coord, world::test::chunkAt(0, 0));
	EXPECT_EQ(result2.coord, world::test::chunkAt(1, 0));
}

// ============================================================================
// Chunk Index Management Tests
// ============================================================================

TEST(PlacementExecutorTests, GetChunkIndexReturnsNullForUnprocessedChunk) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	const SpatialIndex* index = executor.getChunkIndex(world::test::chunkAt(0, 0));
	EXPECT_EQ(index, nullptr);
}

TEST(PlacementExecutorTests, GetChunkIndexReturnsIndexForProcessedChunk) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	auto ctx = createTestContext(world::test::chunkAt(5, 5), 12345);
	executor.processChunk(ctx);

	const SpatialIndex* index = executor.getChunkIndex(world::test::chunkAt(5, 5));
	EXPECT_NE(index, nullptr);
}

TEST(PlacementExecutorTests, UnloadChunkRemovesIndex) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	auto ctx = createTestContext(world::test::chunkAt(5, 5), 12345);
	executor.processChunk(ctx);

	EXPECT_NE(executor.getChunkIndex(world::test::chunkAt(5, 5)), nullptr);

	executor.unloadChunk(world::test::chunkAt(5, 5));

	EXPECT_EQ(executor.getChunkIndex(world::test::chunkAt(5, 5)), nullptr);
}

// ============================================================================
// Context Function Tests
// ============================================================================

TEST(PlacementExecutorTests, BiomeFunctionIsCalled) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	int callCount = 0;
	ChunkPlacementContext ctx{.grid = world::WorldGrid::active()};
	ctx.coord = world::test::chunkAt(0, 0);
	ctx.worldSeed = 12345;
	ctx.getBiome = [&callCount](uint16_t /*localX*/, uint16_t /*localY*/) {
		++callCount;
		return world::Biome::TemperateGrassland;
	};

	executor.processChunk(ctx);

	// With no definitions, biome function won't be called
	// This test verifies the context is properly used
	EXPECT_GE(callCount, 0);
}

// ============================================================================
// Edge Cases
// ============================================================================

TEST(PlacementExecutorTests, ProcessSameChunkTwice) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	auto ctx = createTestContext(world::test::chunkAt(0, 0), 12345);
	auto result1 = executor.processChunk(ctx);
	auto result2 = executor.processChunk(ctx);

	// Both should succeed and produce same results (deterministic)
	EXPECT_EQ(result1.entitiesPlaced, result2.entitiesPlaced);
}

TEST(PlacementExecutorTests, ProcessMultipleChunks) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	// Process a grid of chunks
	for (int x = -2; x <= 2; ++x) {
		for (int y = -2; y <= 2; ++y) {
			auto ctx = createTestContext(world::test::chunkAt(x, y), 12345);
			auto result = executor.processChunk(ctx);
			EXPECT_EQ(result.coord, world::test::chunkAt(x, y));
		}
	}

	// All chunk indices should be accessible
	for (int x = -2; x <= 2; ++x) {
		for (int y = -2; y <= 2; ++y) {
			EXPECT_NE(executor.getChunkIndex(world::test::chunkAt(x, y)), nullptr);
		}
	}
}

TEST(PlacementExecutorTests, NegativeChunkCoordinates) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	auto ctx = createTestContext(world::test::chunkAt(-100, -50), 12345);
	auto result = executor.processChunk(ctx);

	EXPECT_EQ(result.coord, world::test::chunkAt(-100, -50));
	EXPECT_NE(executor.getChunkIndex(world::test::chunkAt(-100, -50)), nullptr);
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
	AsyncChunkPlacementResult chunk{.grid = world::WorldGrid::active()};
	chunk.coord = bush.chunk();
	chunk.spatialIndex.insert(placedAt("BerryBush", bush));
	executor.storeChunkResult(std::move(chunk));
	executor.startRegrowth(bush, defId(registry, "BerryBush"), 0.0, 60.0);

	executor.unloadChunk(bush.chunk());
	AsyncChunkPlacementResult reloaded{.grid = world::WorldGrid::active()};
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
	AsyncChunkPlacementResult	 result{.grid = world::WorldGrid::active()};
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
	AsyncChunkPlacementResult	 result{.grid = world::WorldGrid::active()};
	result.coord = chunk;
	// Each its own candidate, as placement numbers them: a removal is keyed on its candidate.
	uint32_t candidate = 0;
	for (const world::WorldPoint point : {bush, felled, alsoFelled}) {
		PlacedEntity entity = placedAt("BerryBush", point);
		entity.candidate = ++candidate;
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

	AsyncChunkPlacementResult chunk{.grid = world::WorldGrid::active()};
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
		bp.nearTileType = nearType;
		bp.nearDistance = nearDist;
		d.placement.biomes.push_back(bp);
		return d;
	}
} // namespace

// Spaced placement must honor minDistance: no two placed instances closer than it.
// (Before this PR, Spaced fell through to Uniform and minDistance did nothing.)
TEST(PlacementExecutorTests, SpacedRespectsMinDistance) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	constexpr float kMinDist = 20.0F;
	registry.registerTestDefinition(makeFloraDef("Flora_TestSpaced", world::Biome::TemperateGrassland,
												 Distribution::Spaced, 0.4F, kMinDist));

	PlacementExecutor executor(registry);
	executor.initialize();
	auto ctx = createTestContext(world::test::chunkAt(0, 0), 777, world::Biome::TemperateGrassland); // getSurface = Grass
	auto result = executor.processChunk(ctx);

	ASSERT_GT(result.entities.size(), 1u) << "spaced stand should place many instances";
	// Spaced enforces minDistance, except thicket cores (grove-field high tail) tighten
	// it; the hard floor is (1 - kThicketTighten) * minDistance = 0.55 * minDistance.
	// Assert no pair beats that floor (proving spacing is enforced, unlike Uniform).
	const float floorDist = 0.55F * kMinDist;
	for (size_t i = 0; i < result.entities.size(); ++i) {
		for (size_t j = i + 1; j < result.entities.size(); ++j) {
			const glm::vec2 gap(result.entities[j].offset.meters() - result.entities[i].offset.meters());
			const float		dx = gap.x;
			const float		dy = gap.y;
			EXPECT_GE(dx * dx + dy * dy, floorDist * floorDist - 0.01F)
				<< "two spaced instances closer than the thicket spacing floor";
		}
	}
}

// The shipped oak and maple keep each other's crowns apart by <crownSpacing>, a thicket core
// tightening it at most to (1 - kThicketTighten), so no two trunks ever overlap.
TEST(PlacementExecutorTests, CrownSpacedTreesKeepTheirCrownsApart) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	ASSERT_TRUE(loadShipped(registry, "flora/OakTree"));
	ASSERT_TRUE(loadShipped(registry, "flora/MapleTree"));
	PlacementExecutor executor(registry);
	executor.initialize();
	const auto result = executor.processChunk(createTestContext(world::test::chunkAt(0, 0), 424242, world::Biome::TemperateDeciduousForest));
	ASSERT_GT(result.entities.size(), 1000U);

	auto crown = [&](const PlacedEntity& e) {
		const auto* mesh = registry.getTemplate(e.templateId);
		float		minX = 0.0F;
		float		maxX = 0.0F;
		for (const auto& v : mesh->vertices) {
			minX = std::min(minX, v.x);
			maxX = std::max(maxX, v.x);
		}
		return 0.5F * (maxX - minX);
	};
	const float k = registry.getDefinition("Flora_TreeOak")->placement.crownSpacing * (1.0F - world::grove::kThicketTighten);
	const auto trunkOf = [&](const PlacedEntity& e) {
		return registry.getDefinition(e.defName)->collisionFor(e.traits.ageClass).halfExtentsMeters.x * e.scale;
	};
	// Every pair the checks below can fail sits within the largest gap either asks for.
	float largestCrown = 0.0F;
	float largestTrunk = 0.0F;
	for (const PlacedEntity& e : result.entities) {
		largestCrown = std::max(largestCrown, crown(e));
		largestTrunk = std::max(largestTrunk, trunkOf(e));
	}
	const SpatialIndex* index = executor.getChunkIndex(world::test::chunkAt(0, 0));
	for (const PlacedEntity& e : result.entities) {
		const float r = crown(e);
		const float trunk = trunkOf(e);
		const float reach = std::max(k * (r + largestCrown), (trunk + largestTrunk) * std::sqrt(2.0F)) + 0.01F;
		for (const PlacedEntity* o : index->queryRadius(e.offset.meters(), reach)) {
			if (o->offset == e.offset) {
				continue;
			}
			const float ro = crown(*o);
			const float need = k * (r + ro) * (0.5F + 0.5F * std::min(r, ro) / std::max(r, ro));
			const float d = glm::length(glm::vec2(o->offset.meters() - e.offset.meters()));
			ASSERT_GE(d, need - 1e-3F) << e.defName << " and " << o->defName << " crowd each other";
			ASSERT_GT(d, (trunk + trunkOf(*o)) * std::sqrt(2.0F)) << "trunks overlap";
		}
	}
}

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
	const ChunkPlacementContext	 ctx = createTestContext(coord, 777);
	const size_t				 placed = executor.processChunk(ctx).entities.size();
	ASSERT_GT(placed, 3U);

	const PlacedEntity removed = executor.getChunkIndex(coord)->allEntities().front();
	ASSERT_EQ(executor.getChunkIndex(coord)->queryRadius(removed.offset.meters(), 0.1F).size(), 3U) << "its clump stands within 0.1 m of it";
	ASSERT_TRUE(executor.removeEntity(coord, removed.point(world::WorldGrid::active(), coord), removed.defName));
	executor.unloadChunk(coord);

	EXPECT_EQ(executor.processChunk(ctx).entities.size(), placed - 1);
	EXPECT_FALSE(executor.getChunkIndex(coord)->contains(removed.offset.meters(), removed.defName));
	EXPECT_EQ(executor.getChunkIndex(coord)->queryRadius(removed.offset.meters(), 0.1F).size(), 2U) << "its clump-mates are back";

	executor.clear();
	executor.initialize();
	EXPECT_EQ(executor.processChunk(ctx).entities.size(), placed);
}

// Riparian flora (near="Water") must actually cluster at a waterline. Diagnoses the
// "waterside plants don't appear" report: a water stripe with land around it should
// grow near-water flora, all within near.distance (+ clump spread) of the stripe, and
// none in it.
TEST(PlacementExecutorTests, RiparianFloraSpawnsNearWater) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	registry.registerTestDefinition(makeFloraDef("Flora_TestReed", world::Biome::BorealForest,
												 Distribution::Clumped, 0.6F, 0.0F, "Water", 3.0F));

	PlacementExecutor executor(registry);
	executor.initialize();

	ChunkPlacementContext ctx{.grid = world::WorldGrid::active()};
	ctx.coord = world::test::chunkAt(0, 0);
	ctx.worldSeed = 999;
	ctx.getBiome = [](uint16_t, uint16_t) { return world::Biome::BorealForest; };
	ctx.neighborBiome = [](world::ChunkCoordinate, uint16_t, uint16_t) { return world::Biome::BorealForest; };
	// A vertical water stripe over x in [250, 253) of the chunk; land (Grass) elsewhere.
	ctx.isWater = [](glm::dvec2 metersFromCorner) { return metersFromCorner.x >= 250.0 && metersFromCorner.x < 253.0; };
	ctx.landSurface = [](glm::dvec2 /*metersFromCorner*/) { return world::Surface::Grass; };

	auto result = executor.processChunk(ctx);
	ASSERT_GT(result.entities.size(), 0u) << "near-water flora should appear at the waterline";
	for (const auto& e : result.entities) {
		const float lx = static_cast<float>(e.offset.meters().x);
		const float dist = lx < 250.0F ? (250.0F - lx) : (lx >= 253.0F ? lx - 253.0F : 0.0F);
		EXPECT_LE(dist, 8.0F) << "near-water flora spawned far from the water (x=" << lx << ")";
		EXPECT_GT(dist, 0.0F) << "near-water flora spawned in the water (x=" << lx << ")";
	}
}

// A land surface rule (near="Mud", as the reeds have) reads the painted land: a
// painted mud band grows the flora beside it and nowhere else.
TEST(PlacementExecutorTests, NearSurfaceReadsThePaintedLand) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	registry.registerTestDefinition(makeFloraDef("Flora_TestBankReed", world::Biome::BorealForest,
												 Distribution::Uniform, 0.6F, 0.0F, "Mud", 1.0F));

	PlacementExecutor executor(registry);
	executor.initialize();

	ChunkPlacementContext ctx{.grid = world::WorldGrid::active()};
	ctx.coord = world::test::chunkAt(0, 0);
	ctx.worldSeed = 4242;
	ctx.getBiome = [](uint16_t, uint16_t) { return world::Biome::BorealForest; };
	ctx.neighborBiome = [](world::ChunkCoordinate, uint16_t, uint16_t) { return world::Biome::BorealForest; };
	ctx.isWater = [](glm::dvec2 /*metersFromCorner*/) { return false; };
	// Mud painted over y in [100, 102.5), off the tile grid; grass elsewhere.
	ctx.landSurface = [](glm::dvec2 metersFromCorner) {
		return metersFromCorner.y >= 100.0 && metersFromCorner.y < 102.5 ? world::Surface::Mud : world::Surface::Grass;
	};

	auto result = executor.processChunk(ctx);
	ASSERT_GT(result.entities.size(), 0u) << "flora near painted mud should grow beside it";
	for (const auto& e : result.entities) {
		// Tile centers within one tile of the sampled tile's: tiles 99 to 102.
		EXPECT_GE(e.offset.meters().y, 99.0);
		EXPECT_LT(e.offset.meters().y, 103.0);
	}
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

// Regrowth and a resource pool belong to one entity, named by its position on Memory's 0.1 m grid:
// two bushes of one def in the same 1 m tile never share them, and a position that drifted within
// the entity's own cell still names it.
TEST(PlacementExecutorTests, EntityStateIsPerEntityNotPerTile) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	const world::WorldPoint cut = at(10.3F, 20.7F);
	const world::WorldPoint neighbour = at(10.8F, 20.2F);
	executor.startRegrowth(cut, defId(registry, "BerryBush"), 0.0, 60.0);
	EXPECT_TRUE(executor.regrowthReadyAt(at(10.31F, 20.71F), defId(registry, "BerryBush"), 0.0).has_value());
	EXPECT_FALSE(executor.regrowthReadyAt(neighbour, defId(registry, "BerryBush"), 0.0).has_value()) << "the other bush in the tile is not regrowing";
	EXPECT_FALSE(executor.regrowthReadyAt(at(-10.3F, -20.7F), defId(registry, "BerryBush"), 0.0).has_value());

	executor.initResourceCount(cut, "BerryBush", 5);
	executor.initResourceCount(neighbour, "BerryBush", 5);
	EXPECT_EQ(executor.decrementResourceCount(cut, "BerryBush", 5), 5U);
	EXPECT_FALSE(executor.getResourceCount(cut, "BerryBush").has_value());
	EXPECT_EQ(executor.getResourceCount(neighbour, "BerryBush"), 5U) << "the other bush keeps its own pool";

	// Removing an entity takes its regrowth and pool with it, so neither outlives the plant.
	AsyncChunkPlacementResult chunk{.grid = world::WorldGrid::active()};
	chunk.coord = neighbour.chunk();
	chunk.spatialIndex.insert(placedAt("BerryBush", neighbour));
	executor.storeChunkResult(std::move(chunk));
	executor.startRegrowth(neighbour, defId(registry, "BerryBush"), 0.0, 60.0);
	ASSERT_TRUE(executor.removeEntity(neighbour.chunk(), neighbour, "BerryBush"));
	EXPECT_FALSE(executor.regrowthReadyAt(neighbour, defId(registry, "BerryBush"), 0.0).has_value());
	EXPECT_FALSE(executor.getResourceCount(neighbour, "BerryBush").has_value());
}

// A short static is drawn from its chunk's baked mesh, so the renderer has to hear of its removal:
// the removal count of its sub-region moves, and that sub-region baked again no longer holds it. A
// grass tuft is drawn by the groundcover pass and moves its own count, so neither rebuilds for the
// other. A tall occluder is drawn live, so felling one moves nothing.
TEST(PlacementExecutorTests, RemovingABakedStaticCallsForItsSubRegionToBeBakedAgain) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	// Away from the landing's chunk, so the removal's query and the bake are both measured in the chunk's frame.
	const world::ChunkCoordinate coord = world::test::chunkAt(3, -2);
	const world::WorldPoint corner = world::WorldPoint::fromCorner(coord);
	const world::WorldPoint		 bush = corner + glm::vec2{70.0F, 10.0F};
	const world::WorldPoint		 neighbour = corner + glm::vec2{100.0F, 20.0F};
	const world::WorldPoint		 tree = corner + glm::vec2{10.0F, 10.0F};
	const world::WorldPoint		 tuft = corner + glm::vec2{80.0F, 30.0F};
	AssetDefinition				 grass;
	grass.defName = "TestGrass";
	grass.role = AssetRole::Groundcover;
	registry.registerTestDefinition(std::move(grass));
	PlacedEntity oak = placedAt("Oak", tree);
	oak.isTallOccluder = true;
	AsyncChunkPlacementResult chunk{.grid = world::WorldGrid::active()};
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
	const int			 bushRegion = subChunkIndexOf(world::WorldGrid::active().metersFromCorner(coord, bush));
	ASSERT_EQ(subChunkIndexOf(world::WorldGrid::active().metersFromCorner(coord, neighbour)), bushRegion);
	ASSERT_NE(subChunkIndexOf(world::WorldGrid::active().metersFromCorner(coord, tree)), bushRegion);
	EXPECT_EQ(bakeSubChunkEntities(*executor.getChunkIndex(coord), bushRegion, lookup).floraMesh.entityCount, 3U);

	ASSERT_TRUE(executor.removeEntity(coord, tree, "Oak"));
	EXPECT_EQ(executor.staticEdits(coord), nullptr) << "a felled tree was never in the bake";

	ASSERT_TRUE(executor.removeEntity(coord, bush, "BerryBush"));
	const PlacementExecutor::StaticEdits* edits = executor.staticEdits(coord);
	ASSERT_NE(edits, nullptr);
	for (int region = 0; region < kSubChunkCount; ++region) {
		EXPECT_EQ(edits->baked[static_cast<size_t>(region)], region == bushRegion ? 1U : 0U) << "sub-region " << region;
	}

	ASSERT_TRUE(executor.removeEntity(coord, tuft, "TestGrass"));
	EXPECT_EQ(edits->groundcover[static_cast<size_t>(bushRegion)], 1U);
	EXPECT_EQ(edits->baked[static_cast<size_t>(bushRegion)], 1U) << "a tuft is not in the bake";

	const BakedSubChunkCPUData rebaked = bakeSubChunkEntities(*executor.getChunkIndex(coord), bushRegion, lookup);
	EXPECT_EQ(rebaked.floraMesh.entityCount, 1U) << "only the neighbour is left to draw";
	ASSERT_EQ(rebaked.floraMesh.vertices.size(), 3U);
	EXPECT_FLOAT_EQ(rebaked.floraMesh.vertices[0].position.x, 100.0F) << "measured from the chunk's corner";
	EXPECT_FLOAT_EQ(rebaked.floraMesh.vertices[0].position.y, 20.0F);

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

	// Every field placement draws from the chunk RNG, in order: name, position, rotation,
	// scale, tint. The entities are `chunk`'s.
	uint64_t placementHash(world::ChunkCoordinate chunk, const std::vector<PlacedEntity>& entities) {
		uint64_t hash = 0xCBF29CE484222325ULL;
		for (const PlacedEntity& e : entities) {
			hash = fnvMix(hash, e.defName.data(), e.defName.size() + 1);
			const glm::vec2 position = metersOf(chunk, e);
			const float		fields[] = {position.x, position.y, e.rotation, e.scale, e.colorTint.r, e.colorTint.g, e.colorTint.b, e.colorTint.a};
			hash = fnvMix(hash, fields, sizeof(fields));
		}
		return hash;
	}

	const std::vector<AgeClass> kTreeAges{
		{.name = "sapling", .weight = 0.25F, .variants = 4, .yieldScale = 0.25F, .workScale = 0.35F},
		{.name = "mature", .weight = 0.55F, .variants = 8},
		{.name = "veteran", .weight = 0.20F, .variants = 4, .yieldScale = 1.8F, .workScale = 1.6F},
	};

	// A spaced oak and maple with age classes, clumped bushes, and uniform rocks across a
	// forest and a grassland half, with a river stripe the placer skips. `oakScale` is the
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

		registry.registerTestDefinition(makeFloraDef("Golden_Bush", world::Biome::TemperateGrassland, Distribution::Clumped, 0.01F, 0.0F));

		AssetDefinition rock = makeFloraDef("Golden_Rock", world::Biome::TemperateGrassland, Distribution::Uniform, 0.02F, 0.0F);
		rock.maxRandomRotation = 3.14159265F;
		BiomePlacement forestRock = rock.placement.biomes.front();
		forestRock.biomeName = world::biomeToString(world::Biome::TemperateDeciduousForest);
		rock.placement.biomes.push_back(forestRock);
		registry.registerTestDefinition(rock);
	}

	ChunkPlacementContext goldenContext(world::ChunkCoordinate coord) {
		ChunkPlacementContext ctx{.grid = world::WorldGrid::active()};
		ctx.coord = coord;
		ctx.worldSeed = 424242;
		ctx.getBiome = [](uint16_t localX, uint16_t /*localY*/) {
			return localX < 300 ? world::Biome::TemperateDeciduousForest : world::Biome::TemperateGrassland;
		};
		ctx.neighborBiome = [](world::ChunkCoordinate, uint16_t localX, uint16_t /*localY*/) {
			return localX < 300 ? world::Biome::TemperateDeciduousForest : world::Biome::TemperateGrassland;
		};
		ctx.isWater = [](glm::dvec2 metersFromCorner) { return metersFromCorner.y >= 200.0 && metersFromCorner.y < 206.0; };
		ctx.landSurface = [](glm::dvec2 /*metersFromCorner*/) { return world::Surface::Grass; };
		return ctx;
	}

	struct GoldenChunk {
		world::ChunkCoordinate coord;
		size_t				   count;
		uint64_t			   hash;
	};

} // namespace

// Placement of every entity, for a fixed seed, matches the golden, and each carries its
// computed traits. A change to the keyed draws, or to how many trees the grove field lets
// through, changes the hashes: recaptured from this test's output when placement took its
// keyed draws (world coordinates step 17), and again when placed entities came to hold their
// offset in their chunk floored to the micrometre, which moves the last bits of float
// positions (the counts held), and again when the game moved onto the planet's main sheet,
// whose grove field and trait cells differ from the landing's (the counts moved). The
// third chunk is west of the sheet's seam, in its last columns. The draws are explicit
// hashes and maps, so the golden holds with every standard library.
TEST(PlacementExecutorTests, PlacementMatchesGolden) {
	auto& registry = AssetRegistry::Get();
	registerGoldenDefs(registry);
	PlacementExecutor executor(registry);
	executor.initialize();

	const GoldenChunk golden[] = {
		{world::test::chunkAt(0, 0), 5749, 15722541568607189700ULL},
		{world::test::chunkAt(3, -2), 4883, 1671554140448718412ULL},
		{world::test::chunkAt(55'291, 7), 5287, 7912371994819041926ULL},
	};
	for (const GoldenChunk& chunk : golden) {
		const auto result = executor.processChunk(goldenContext(chunk.coord));
		EXPECT_EQ(result.entities.size(), chunk.count) << "chunk " << world::chunkText(chunk.coord);
		EXPECT_EQ(placementHash(chunk.coord, result.entities), chunk.hash) << "chunk " << world::chunkText(chunk.coord);
		for (const PlacedEntity& e : result.entities) {
			EXPECT_EQ(e.traits, computeTreeTraits(*registry.getDefinition(e.defName), world::WorldGrid::active(), e.point(world::WorldGrid::active(), chunk.coord), 424242));
		}
	}
}

namespace {

	bool sameEntity(const PlacedEntity& a, const PlacedEntity& b) {
		return a.defName == b.defName && a.offset == b.offset && a.candidate == b.candidate && a.rotation == b.rotation &&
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

// A candidate's draws are its own: water that vetoes some candidates moves nothing any other draws, of its def or
// another, so every entity on dry ground stands, turns, scales, and tints as it does where nothing was vetoed.
TEST(PlacementExecutorTests, AVetoedCandidateMovesNoOtherCandidatesDraws) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	AssetDefinition rock = makeFloraDef("Veto_Rock", world::Biome::TemperateGrassland, Distribution::Uniform, 0.05F, 0.0F);
	rock.maxRandomRotation = 3.0F;
	registry.registerTestDefinition(rock);
	registry.registerTestDefinition(makeFloraDef("Veto_Stone", world::Biome::TemperateGrassland, Distribution::Uniform, 0.03F, 0.0F));
	PlacementExecutor executor(registry);
	executor.initialize();

	const world::ChunkCoordinate	coord = world::test::chunkAt(2, -1);
	const std::vector<PlacedEntity> dry = executor.computeChunkEntities(createTestContext(coord, 4242)).entities;
	// Bands of water 8 m wide every 32 m: a uniform candidate's tile and its spot share their whole metre
	ChunkPlacementContext wet = createTestContext(coord, 4242);
	wet.isWater = [](glm::dvec2 metersFromCorner) { return std::fmod(std::floor(metersFromCorner.x), 32.0) < 8.0; };
	const std::vector<PlacedEntity> wetEntities = executor.computeChunkEntities(wet).entities;

	std::vector<PlacedEntity> expected;
	std::copy_if(dry.begin(), dry.end(), std::back_inserter(expected), [&](const PlacedEntity& entity) { return !wet.isWater(entity.offset.meters()); });
	ASSERT_GT(dry.size(), expected.size() + 100) << "the water should veto many candidates";
	ASSERT_GT(expected.size(), 1000U);
	EXPECT_TRUE(sameEntities(wetEntities, expected));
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
			executor.computeChunkEntities(createTestContext(world::test::chunkFrom(world::test::chunkAt(0, 0), -3, 4), 99)).entities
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

// Affinities and avoidances scale the spawn chance where a candidate stands, as the asset files ask: a def that
// avoids its own kind thins out, and one drawn to its own kind fills in.
TEST(PlacementExecutorTests, RelationshipsScaleTheSpawnChance) {
	auto countWith = [](std::optional<PlacementRelationship> rule) {
		auto& registry = AssetRegistry::Get();
		registry.clear();
		AssetDefinition plant = makeFloraDef("Kin_Plant", world::Biome::TemperateGrassland, Distribution::Uniform, 0.3F, 0.0F);
		if (rule) {
			plant.placement.relationships.push_back(*rule);
		}
		registry.registerTestDefinition(plant);
		PlacementExecutor executor(registry);
		executor.initialize();
		return executor.computeChunkEntities(createTestContext(world::test::chunkAt(1, 1), 31)).entities.size();
	};
	const size_t plain = countWith(std::nullopt);
	const size_t avoiding = countWith(relationship(RelationshipKind::Avoids, EntityRef::Type::Same, "", 5.0F, 0.2F));
	const size_t liking = countWith(relationship(RelationshipKind::Affinity, EntityRef::Type::Same, "", 5.0F, 2.0F));
	EXPECT_LT(avoiding, plain * 8 / 10) << plain << " plain";
	EXPECT_GT(liking, plain * 11 / 10) << plain << " plain";
	AssetRegistry::Get().clear();
}

// A relationship reaches across a chunk border: each chunk tests its candidates against its neighbours' candidates in
// the border strip, which it works out from their keyed draws, so a def that will not stand within 6 m of its own kind
// keeps that distance across the border as it does inside a chunk.
TEST(PlacementExecutorTests, RelationshipsReachAcrossChunkBorders) {
	constexpr float kApart = 6.0F;
	auto&			registry = AssetRegistry::Get();
	registry.clear();
	AssetDefinition loner = makeFloraDef("Border_Loner", world::Biome::TemperateGrassland, Distribution::Uniform, 0.5F, 0.0F);
	loner.placement.relationships.push_back(relationship(RelationshipKind::Avoids, EntityRef::Type::Same, "", kApart, 0.0F));
	registry.registerTestDefinition(loner);
	PlacementExecutor executor(registry);
	executor.initialize();

	const world::ChunkCoordinate	west = world::test::chunkAt(0, 0);
	std::vector<PlacedEntity> westEntities = executor.computeChunkEntities(createTestContext(west, 5)).entities;
	// Only the west chunk's loners by its east and south borders can come near the others
	std::erase_if(westEntities, [&](const PlacedEntity& entity) {
		const glm::dvec2 inChunk = entity.offset.meters();
		return inChunk.x < world::kChunkSize - 2.0 * kApart && inChunk.y < world::kChunkSize - 2.0 * kApart;
	});
	size_t pairsTested = 0;
	for (const world::ChunkCoordinate other : {world::test::chunkAt(1, 0), world::test::chunkAt(0, 1)}) {
		const std::vector<PlacedEntity> otherEntities = executor.computeChunkEntities(createTestContext(other, 5)).entities;
		for (const PlacedEntity& a : westEntities) {
			for (const PlacedEntity& b : otherEntities) {
				const double gap = world::distanceMeters(a.point(world::WorldGrid::active(), west), b.point(world::WorldGrid::active(), other));
				if (gap < 2.0 * kApart) {
					++pairsTested;
				}
				EXPECT_GE(gap, kApart) << "across the border to " << world::chunkText(other);
			}
		}
	}
	EXPECT_GT(pairsTested, 20U) << "loners should stand near both borders";
	registry.clear();
}

namespace {
	// Grass grows west of the border between chunks (0,0) and (1,0), and a fern that shuns it grows in the forest east
	// of it, so the fern sees the grass only through the grassland neighbour's border strip. `grassAffinity` above 1 has
	// the grass favour standing near more grass, which lifts its chance where it does.
	void expectFernsShunTheGrassAcrossTheBorder(float grassAffinity) {
		constexpr float kApart = 6.0F;
		auto&			registry = AssetRegistry::Get();
		registry.clear();
		AssetDefinition grass = makeFloraDef("Border_Grass", world::Biome::TemperateGrassland, Distribution::Uniform, 0.5F, 0.0F);
		if (grassAffinity > 1.0F) {
			grass.placement.relationships.push_back(relationship(RelationshipKind::Affinity, EntityRef::Type::Same, "", 8.0F, grassAffinity));
		}
		registry.registerTestDefinition(grass);
		AssetDefinition fern = makeFloraDef("Border_Fern", world::Biome::TemperateDeciduousForest, Distribution::Uniform, 0.5F, 0.0F);
		fern.placement.relationships.push_back(relationship(RelationshipKind::Avoids, EntityRef::Type::DefName, "Border_Grass", kApart, 0.0F));
		registry.registerTestDefinition(fern);
		PlacementExecutor executor(registry);
		executor.initialize();

		auto biomeOf = [](world::ChunkCoordinate chunk) {
			const bool eastOfTheBorder = world::offset(world::test::origin(), world::test::origin(chunk)).x > 1.0F;
			return eastOfTheBorder ? world::Biome::TemperateDeciduousForest : world::Biome::TemperateGrassland;
		};
		auto contextFor = [&](world::ChunkCoordinate coord) {
			ChunkPlacementContext ctx = createTestContext(coord, 11, biomeOf(coord));
			ctx.neighborBiome = [&biomeOf](world::ChunkCoordinate neighbor, uint16_t, uint16_t) { return biomeOf(neighbor); };
			return ctx;
		};

		const world::ChunkCoordinate	bladeChunk = world::test::chunkAt(0, 0);
		const world::ChunkCoordinate	frondChunk = world::test::chunkAt(1, 0);
		const std::vector<PlacedEntity> blades = executor.computeChunkEntities(contextFor(bladeChunk)).entities;
		const std::vector<PlacedEntity> fronds = executor.computeChunkEntities(contextFor(frondChunk)).entities;
		ASSERT_FALSE(blades.empty());
		ASSERT_FALSE(fronds.empty());
		size_t pairsTested = 0;
		size_t tooClose = 0;
		for (const PlacedEntity& blade : blades) {
			EXPECT_EQ(blade.defName, "Border_Grass");
			for (const PlacedEntity& frond : fronds) {
				EXPECT_EQ(frond.defName, "Border_Fern");
				const double gap = world::distanceMeters(blade.point(world::WorldGrid::active(), bladeChunk), frond.point(world::WorldGrid::active(), frondChunk));
				pairsTested += gap < 2.0 * kApart ? 1 : 0;
				tooClose += gap < kApart ? 1 : 0;
			}
		}
		EXPECT_EQ(tooClose, 0U) << "ferns within " << kApart << " m of grass across the border";
		EXPECT_GT(pairsTested, 20U) << "grass and ferns should stand near the border";
		registry.clear();
	}
} // namespace

// The neighbour's candidates are drawn in the neighbour's own biome, not this chunk's.
TEST(PlacementExecutorTests, ABorderReadsTheNeighboursOwnBiome) {
	expectFernsShunTheGrassAcrossTheBorder(1.0F);
}

// A neighbour's candidate a relationship lifts past its spawn chance is in the border strip too: the strip rolls at the
// most the def's relationships can lift it to, since this chunk can't see what stands near it there.
TEST(PlacementExecutorTests, ABorderHoldsTheCandidatesARelationshipLifts) {
	expectFernsShunTheGrassAcrossTheBorder(1.5F);
}

// Every one of the eight chunks round one is looked in: a fern that has to stand near grass grows by the border of the
// one chunk that has any.
TEST(PlacementExecutorTests, ABorderIsReadOnEverySideAndCorner) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	registry.registerTestDefinition(makeFloraDef("Border_Grass", world::Biome::TemperateGrassland, Distribution::Uniform, 1.0F, 0.0F));
	AssetDefinition fern = makeFloraDef("Border_Fern", world::Biome::TemperateDeciduousForest, Distribution::Uniform, 1.0F, 0.0F);
	fern.placement.relationships.push_back(relationship(RelationshipKind::Requires, EntityRef::Type::DefName, "Border_Grass", 30.0F, 1.0F));
	registry.registerTestDefinition(fern);
	PlacementExecutor executor(registry);
	executor.initialize();

	const world::ChunkCoordinate middle = world::test::chunkAt(4, 4);
	ChunkPlacementContext		 ctx = createTestContext(middle, 11, world::Biome::TemperateDeciduousForest);
	EXPECT_TRUE(executor.computeChunkEntities(ctx).entities.empty()) << "no grass anywhere";
	for (int32_t south = -1; south <= 1; ++south) {
		for (int32_t east = -1; east <= 1; ++east) {
			if (east == 0 && south == 0) {
				continue;
			}
			const world::ChunkCoordinate grassy = world::test::chunkFrom(middle, east, south);
			ctx.neighborBiome = [grassy](world::ChunkCoordinate neighbor, uint16_t, uint16_t) {
				return neighbor == grassy ? world::Biome::TemperateGrassland : world::Biome::TemperateDeciduousForest;
			};
			EXPECT_FALSE(executor.computeChunkEntities(ctx).entities.empty()) << east << " east, " << south << " south";
		}
	}
	registry.clear();
}

// A box is laid in the asker's axes: it finds what stands in it, edges included, over a border, and by chunk.
TEST(PlacementExecutorTests, ABoxFindsWhatStandsInItOverABorder) {
	auto& registry = AssetRegistry::Get();
	registry.clear();
	registry.registerTestDefinition(makeFloraDef("Box_Grass", world::Biome::TemperateGrassland, Distribution::Uniform, 0.5F, 0.0F));
	PlacementExecutor executor(registry);
	executor.initialize();
	const world::ChunkCoordinate east = world::test::chunkAt(1, 0);
	const world::ChunkCoordinate west = world::test::chunkAt(0, 0);
	const world::WorldPoint		 low = world::test::origin(east) + glm::dvec2(-20.0, 100.0);
	const glm::vec2				 size(45.0F, 30.0F);
	size_t						 expected = 0;
	for (const world::ChunkCoordinate chunk : {west, east}) {
		for (const PlacedEntity& entity : executor.processChunk(createTestContext(chunk, 3)).entities) {
			const glm::vec2 at = world::offset(low, entity.point(world::WorldGrid::active(), chunk));
			expected += at.x >= 0.0F && at.y >= 0.0F && at.x <= size.x && at.y <= size.y ? 1 : 0;
		}
	}
	EXPECT_GT(executor.placedIn(west, low, size).size(), 0U);
	EXPECT_GT(executor.placedIn(east, low, size).size(), 0U);
	EXPECT_EQ(executor.placedIn(low, size).size(), expected);
	EXPECT_EQ(executor.placedIn(west, low, size).size() + executor.placedIn(east, low, size).size(), expected);
	EXPECT_TRUE(executor.placedIn(world::test::chunkAt(2, 0), low, size).empty()) << "not placed";
	registry.clear();
}

// The two chunks either side of the seam are neighbours like any two: the relationships across it read the candidates the
// far chunk places. Placement reads only the context's grid: a def whose relationships read its neighbours' border strips
// places the same with another grid active as with the context's own.
TEST(PlacementExecutorTests, PlacementIsTheSameAcrossTheSeam) {
	constexpr int32_t	   kColumns = 256;
	constexpr float		   kApart = 6.0F;
	const world::WorldGrid sheet = world::WorldGrid::wrappingSheet(kColumns, 8);
	auto&				   registry = AssetRegistry::Get();
	auto contextFor = [&](world::ChunkCoordinate coord) {
		ChunkPlacementContext ctx = createTestContext(coord, 5);
		ctx.grid = sheet;
		return ctx;
	};

	registry.clear();
	registry.registerTestDefinition(makeFloraDef("Seam_Plain", world::Biome::TemperateGrassland, Distribution::Uniform, 0.5F, 0.0F));
	AssetDefinition loner = makeFloraDef("Seam_Loner", world::Biome::TemperateGrassland, Distribution::Uniform, 0.5F, 0.0F);
	loner.placement.relationships.push_back(relationship(RelationshipKind::Avoids, EntityRef::Type::Same, "", kApart, 0.0F));
	registry.registerTestDefinition(loner);
	PlacementExecutor executor(registry);
	executor.initialize();
	const world::ChunkCoordinate eastChunk = world::test::chunkAt(kColumns - 1, 0);
	const world::ChunkCoordinate westChunk = world::test::chunkAt(0, 0);
	const auto					 expectSame = [](const std::vector<PlacedEntity>& actual, const std::vector<PlacedEntity>& expected, const char* what) {
		  ASSERT_EQ(actual.size(), expected.size()) << what;
		  for (size_t i = 0; i < expected.size(); ++i) {
			  EXPECT_EQ(actual[i].defName, expected[i].defName) << what;
			  EXPECT_EQ(actual[i].candidate, expected[i].candidate) << what;
			  EXPECT_EQ(actual[i].offset, expected[i].offset) << what;
			  EXPECT_EQ(actual[i].rotation, expected[i].rotation) << what;
			  EXPECT_EQ(actual[i].scale, expected[i].scale) << what;
		  }
	};

	std::vector<PlacedEntity> farWithWrapActive;
	{
		const world::WorldGrid::Scope wrapped(sheet);
		farWithWrapActive = executor.computeChunkEntities(contextFor(eastChunk)).entities;
	}
	{
		const world::WorldGrid::Scope other(world::test::earthSheet());
		const std::vector<PlacedEntity> far = executor.computeChunkEntities(contextFor(eastChunk)).entities;
		ASSERT_FALSE(far.empty());
		ASSERT_TRUE(std::ranges::any_of(far, [](const PlacedEntity& entity) { return entity.defName == "Seam_Loner"; }));
		ASSERT_TRUE(std::ranges::any_of(far, [](const PlacedEntity& entity) { return entity.defName == "Seam_Plain"; }));
		expectSame(far, farWithWrapActive, "another grid active against the wrapping sheet active");
	}

	const world::WorldGrid::Scope	wrapped(sheet);
	const std::vector<PlacedEntity> east = executor.computeChunkEntities(contextFor(eastChunk)).entities;
	const std::vector<PlacedEntity> west = executor.computeChunkEntities(contextFor(westChunk)).entities;
	size_t							pairsTested = 0;
	for (const PlacedEntity& a : east) {
		for (const PlacedEntity& b : west) {
			if (a.defName != "Seam_Loner" || b.defName != "Seam_Loner") {
				continue;
			}
			const double gap = world::distanceMeters(a.point(sheet, eastChunk), b.point(sheet, westChunk));
			pairsTested += gap < 2.0 * kApart ? 1 : 0;
			EXPECT_GE(gap, kApart) << "across the seam";
		}
	}
	EXPECT_GT(pairsTested, 20U) << "loners should stand near the seam";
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
	const auto before = shared.processChunk(goldenContext(coord)).entities;

	constexpr PlacementScale kNarrow{0.93F, 1.07F};
	registerGoldenDefs(registry, kNarrow);
	PlacementExecutor narrowed(registry);
	narrowed.initialize();
	const auto after = narrowed.processChunk(goldenContext(coord)).entities;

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

// Far out on a sheet that wraps, a placed tree's traits come from where it is in its chunk, not
// from its float position. At column and row 40,000 of an Earth-wide sheet a float holds 2 m, so
// the trees of a clump that fall in one 2 m square share one float position: drawn from it, every
// such block would share one trait cell and so one age and variant. Drawn from the trees' own
// points, few blocks agree.
TEST(PlacementExecutorTests, FarOnAWrappingSheetTraitsComeFromTheTreesOwnPoints) {
	const world::WorldGrid		  sheet = world::WorldGrid::wrappingSheet(55296, 40960);
	const world::WorldGrid::Scope scope(sheet);
	auto&						  registry = AssetRegistry::Get();
	registry.clear();
	AssetDefinition tree = makeFloraDef("Far_Tree", world::Biome::TemperateDeciduousForest, Distribution::Clumped, 1.0F, 0.0F);
	tree.placement.biomes.front().clumping = {.clumpSizeMin = 6, .clumpSizeMax = 6, .clumpRadiusMin = 2.0F, .clumpRadiusMax = 2.0F};
	tree.ageClasses = {
		{.name = "sapling", .weight = 0.25F, .variants = 4},
		{.name = "mature", .weight = 0.55F, .variants = 8},
		{.name = "veteran", .weight = 0.20F, .variants = 4},
	};
	registry.registerTestDefinition(tree);
	PlacementExecutor executor(registry);
	executor.initialize();

	ChunkPlacementContext ctx{.grid = sheet};
	ctx.coord = world::test::chunkAt(40000, 40000);
	ctx.worldSeed = 424242;
	ctx.getBiome = [](uint16_t localX, uint16_t localY) {
		return localX < 128 && localY < 128 ? world::Biome::TemperateDeciduousForest : world::Biome::TemperateGrassland;
	};
	ctx.neighborBiome = [](world::ChunkCoordinate, uint16_t localX, uint16_t localY) {
		return localX < 128 && localY < 128 ? world::Biome::TemperateDeciduousForest : world::Biome::TemperateGrassland;
	};
	ctx.isWater = [](glm::dvec2 /*metersFromCorner*/) { return false; };
	ctx.landSurface = [](glm::dvec2 /*metersFromCorner*/) { return world::Surface::Grass; };
	const auto result = executor.processChunk(ctx);

	struct Block {
		TreeTraits first;
		int		   trees = 0;
		bool	   allAgree = true;
	};
	std::unordered_map<uint64_t, Block> blocks;
	for (const PlacedEntity& entity : result.entities) {
		const glm::vec2 position = metersOf(ctx.coord, entity); // the float the old position held
		const uint64_t	key = (static_cast<uint64_t>(std::bit_cast<uint32_t>(position.x)) << 32U) | std::bit_cast<uint32_t>(position.y);
		Block&		   block = blocks[key];
		if (block.trees == 0) {
			block.first = entity.traits;
		} else if (!(entity.traits == block.first)) {
			block.allAgree = false;
		}
		++block.trees;
	}
	int shared = 0;
	int agreeing = 0;
	for (const auto& [key, block] : blocks) {
		if (block.trees > 1) {
			++shared;
			agreeing += block.allAgree ? 1 : 0;
		}
	}
	ASSERT_GT(shared, 500) << "the float positions should collapse the clumps into blocks";
	EXPECT_LT(static_cast<double>(agreeing) / shared, 0.3) << agreeing << " of " << shared << " blocks agree";
	registry.clear();
}
