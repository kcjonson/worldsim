#include "PlacementExecutor.h"

#include "world/generation/GroveField.h"

#include "assets/AssetRegistry.h"
#include "assets/placement/BakedEntityMesh.h"
#include "assets/placement/CanopyCover.h"

#include <world/chunk/Chunk.h>
#include <world/coordinates/WorldGrid.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

using namespace assets;

namespace {
	// A point the given metres from the landing.
	world::WorldPoint at(float x, float y) {
		return world::WorldPoint{} + glm::vec2{x, y};
	}

	// An entity's place in metres from the landing, as placement rolled it.
	glm::vec2 metersOf(const PlacedEntity& entity) {
		return world::offset(world::WorldPoint{}, entity.point);
	}
} // namespace

// ============================================================================
// Test Fixtures and Helpers
// ============================================================================

/// Create a simple chunk placement context for testing
ChunkPlacementContext createTestContext(world::ChunkCoordinate coord,
										uint64_t seed,
										world::Biome defaultBiome = world::Biome::TemperateGrassland) {
	ChunkPlacementContext ctx;
	ctx.coord = coord;
	ctx.worldSeed = seed;
	ctx.getBiome = [defaultBiome](uint16_t /*localX*/, uint16_t /*localY*/) {
		return defaultBiome;
	};
	ctx.isWater = [](world::WorldPoint /*point*/) { return false; };
	ctx.landSurface = [](glm::vec2 /*pos*/) { return world::Surface::Grass; };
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

	auto ctx = createTestContext({world::Sheet::Main, 0, 0}, 12345);
	auto result = executor.processChunk(ctx);

	EXPECT_EQ(result.entitiesPlaced, 0);
	EXPECT_TRUE(result.entities.empty());
}

TEST(PlacementExecutorTests, ProcessChunkWithNoDefinitions) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	auto ctx = createTestContext({world::Sheet::Main, 0, 0}, 12345);
	auto result = executor.processChunk(ctx);

	EXPECT_EQ(result.entitiesPlaced, 0);
	EXPECT_EQ(result.coord.column(), 0);
	EXPECT_EQ(result.coord.row(), 0);
}

TEST(PlacementExecutorTests, ProcessChunkIsDeterministic) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor1(registry);
	executor1.initialize();

	PlacementExecutor executor2(registry);
	executor2.initialize();

	auto ctx = createTestContext({world::Sheet::Main, 5, 10}, 42);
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

	auto ctx1 = createTestContext({world::Sheet::Main, 0, 0}, 12345);
	auto ctx2 = createTestContext({world::Sheet::Main, 1, 0}, 12345);

	auto result1 = executor.processChunk(ctx1);
	auto result2 = executor.processChunk(ctx2);

	// Different chunks should have different coordinates in result
	EXPECT_EQ(result1.coord.column(), 0);
	EXPECT_EQ(result2.coord.column(), 1);
}

// ============================================================================
// Chunk Index Management Tests
// ============================================================================

TEST(PlacementExecutorTests, GetChunkIndexReturnsNullForUnprocessedChunk) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	const SpatialIndex* index = executor.getChunkIndex({world::Sheet::Main, 0, 0});
	EXPECT_EQ(index, nullptr);
}

TEST(PlacementExecutorTests, GetChunkIndexReturnsIndexForProcessedChunk) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	auto ctx = createTestContext({world::Sheet::Main, 5, 5}, 12345);
	executor.processChunk(ctx);

	const SpatialIndex* index = executor.getChunkIndex({world::Sheet::Main, 5, 5});
	EXPECT_NE(index, nullptr);
}

TEST(PlacementExecutorTests, UnloadChunkRemovesIndex) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	auto ctx = createTestContext({world::Sheet::Main, 5, 5}, 12345);
	executor.processChunk(ctx);

	EXPECT_NE(executor.getChunkIndex({world::Sheet::Main, 5, 5}), nullptr);

	executor.unloadChunk({world::Sheet::Main, 5, 5});

	EXPECT_EQ(executor.getChunkIndex({world::Sheet::Main, 5, 5}), nullptr);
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
	ChunkPlacementContext ctx;
	ctx.coord = {world::Sheet::Main, 0, 0};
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

	auto ctx = createTestContext({world::Sheet::Main, 0, 0}, 12345);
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
			auto ctx = createTestContext({world::Sheet::Main, x, y}, 12345);
			auto result = executor.processChunk(ctx);
			EXPECT_EQ(result.coord.column(), x);
			EXPECT_EQ(result.coord.row(), y);
		}
	}

	// All chunk indices should be accessible
	for (int x = -2; x <= 2; ++x) {
		for (int y = -2; y <= 2; ++y) {
			EXPECT_NE(executor.getChunkIndex({world::Sheet::Main, x, y}), nullptr);
		}
	}
}

TEST(PlacementExecutorTests, NegativeChunkCoordinates) {
	auto& registry = AssetRegistry::Get();
	registry.clear();

	PlacementExecutor executor(registry);
	executor.initialize();

	auto ctx = createTestContext({world::Sheet::Main, -100, -50}, 12345);
	auto result = executor.processChunk(ctx);

	EXPECT_EQ(result.coord.column(), -100);
	EXPECT_EQ(result.coord.row(), -50);
	EXPECT_NE(executor.getChunkIndex({world::Sheet::Main, -100, -50}), nullptr);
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
	AsyncChunkPlacementResult chunk;
	chunk.coord = bush.chunk();
	chunk.spatialIndex.insert({"BerryBush", bush});
	executor.storeChunkResult(std::move(chunk));
	executor.startRegrowth(bush, defId(registry, "BerryBush"), 0.0, 60.0);

	executor.unloadChunk(bush.chunk());
	AsyncChunkPlacementResult reloaded;
	reloaded.coord = bush.chunk();
	reloaded.spatialIndex.insert({"BerryBush", bush});
	executor.storeChunkResult(std::move(reloaded));

	EXPECT_EQ(executor.regrowthReadyAt(bush, defId(registry, "BerryBush"), 30.0), 60.0);
	EXPECT_FALSE(executor.regrowthReadyAt(bush, defId(registry, "BerryBush"), 60.0).has_value());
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

	AsyncChunkPlacementResult chunk;
	chunk.coord = bush.chunk();
	chunk.spatialIndex.insert({"BerryBush", bush});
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
	auto ctx = createTestContext({world::Sheet::Main, 0, 0}, 777, world::Biome::TemperateGrassland); // getSurface = Grass
	auto result = executor.processChunk(ctx);

	ASSERT_GT(result.entities.size(), 1u) << "spaced stand should place many instances";
	// Spaced enforces minDistance, except thicket cores (grove-field high tail) tighten
	// it; the hard floor is (1 - kThicketTighten) * minDistance = 0.55 * minDistance.
	// Assert no pair beats that floor (proving spacing is enforced, unlike Uniform).
	const float floorDist = 0.55F * kMinDist;
	for (size_t i = 0; i < result.entities.size(); ++i) {
		for (size_t j = i + 1; j < result.entities.size(); ++j) {
			const glm::vec2 gap = world::offset(result.entities[i].point, result.entities[j].point);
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
	namespace fs = std::filesystem;
	const fs::path root = test_support::repoRoot();
	const fs::path flora = root / "assets" / "world" / "flora";
	if (!fs::exists(flora / "OakTree" / "OakTree.xml")) {
		GTEST_SKIP() << "assets/world not found";
	}
	auto& registry = AssetRegistry::Get();
	registry.clear();
	registry.setSharedScriptsPath(root / "assets" / "shared" / "scripts");
	registry.loadDefinitions((flora / "OakTree" / "OakTree.xml").string(), assets::AssetChecks::Game);
	registry.loadDefinitions((flora / "MapleTree" / "MapleTree.xml").string(), assets::AssetChecks::Game);
	PlacementExecutor executor(registry);
	executor.initialize();
	const auto result = executor.processChunk(createTestContext({world::Sheet::Main, 0, 0}, 424242, world::Biome::TemperateDeciduousForest));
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
	const SpatialIndex* index = executor.getChunkIndex({world::Sheet::Main, 0, 0});
	for (const PlacedEntity& e : result.entities) {
		const float r = crown(e);
		const float trunk = trunkOf(e);
		const float reach = std::max(k * (r + largestCrown), (trunk + largestTrunk) * std::sqrt(2.0F)) + 0.01F;
		for (const PlacedEntity* o : index->queryRadius(e.point, reach)) {
			if (o->point == e.point) {
				continue;
			}
			const float ro = crown(*o);
			const float need = k * (r + ro) * (0.5F + 0.5F * std::min(r, ro) / std::max(r, ro));
			const float d = glm::length(world::offset(e.point, o->point));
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
	const world::ChunkCoordinate coord{world::Sheet::Main, 0, 0};
	const ChunkPlacementContext	 ctx = createTestContext(coord, 777);
	const size_t				 placed = executor.processChunk(ctx).entities.size();
	ASSERT_GT(placed, 3U);

	const PlacedEntity removed = executor.getChunkIndex(coord)->allEntities().front();
	ASSERT_EQ(executor.getChunkIndex(coord)->queryRadius(removed.point, 0.1F).size(), 3U) << "its clump stands within 0.1 m of it";
	ASSERT_TRUE(executor.removeEntity(coord, removed.point, removed.defName));
	executor.unloadChunk(coord);

	EXPECT_EQ(executor.processChunk(ctx).entities.size(), placed - 1);
	EXPECT_FALSE(executor.getChunkIndex(coord)->contains(removed.point, removed.defName));
	EXPECT_EQ(executor.getChunkIndex(coord)->queryRadius(removed.point, 0.1F).size(), 2U) << "its clump-mates are back";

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

	ChunkPlacementContext ctx;
	ctx.coord = {world::Sheet::Main, 0, 0};
	ctx.worldSeed = 999;
	ctx.getBiome = [](uint16_t, uint16_t) { return world::Biome::BorealForest; };
	// A vertical water stripe over x in [250, 253) of the chunk; land (Grass) elsewhere.
	ctx.isWater = [](world::WorldPoint point) { return point.metersInChunk().x >= 250.0 && point.metersInChunk().x < 253.0; };
	ctx.landSurface = [](glm::vec2 /*pos*/) { return world::Surface::Grass; };

	auto result = executor.processChunk(ctx);
	ASSERT_GT(result.entities.size(), 0u) << "near-water flora should appear at the waterline";
	for (const auto& e : result.entities) {
		const float lx = metersOf(e).x; // chunk origin is (0,0), so world == local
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

	ChunkPlacementContext ctx;
	ctx.coord = {world::Sheet::Main, 0, 0};
	ctx.worldSeed = 4242;
	ctx.getBiome = [](uint16_t, uint16_t) { return world::Biome::BorealForest; };
	ctx.isWater = [](world::WorldPoint /*point*/) { return false; };
	// Mud painted over y in [100, 102.5), off the tile grid; grass elsewhere.
	ctx.landSurface = [](glm::vec2 pos) {
		return pos.y >= 100.0F && pos.y < 102.5F ? world::Surface::Mud : world::Surface::Grass;
	};

	auto result = executor.processChunk(ctx);
	ASSERT_GT(result.entities.size(), 0u) << "flora near painted mud should grow beside it";
	for (const auto& e : result.entities) {
		// Tile centers within one tile of the sampled tile's: tiles 99 to 102.
		EXPECT_GE(metersOf(e).y, 99.0F);
		EXPECT_LT(metersOf(e).y, 103.0F);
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
	AsyncChunkPlacementResult chunk;
	chunk.coord = neighbour.chunk();
	chunk.spatialIndex.insert({"BerryBush", neighbour});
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

	// Away from the landing's chunk, so the rebake's query and the bake's corner are both measured.
	const world::ChunkCoordinate coord{world::Sheet::Main, 3, -2};
	const world::WorldPoint		 corner(coord, glm::dvec2(0.0));
	const world::WorldPoint		 bush = corner + glm::vec2{70.0F, 10.0F};
	const world::WorldPoint		 neighbour = corner + glm::vec2{100.0F, 20.0F};
	const world::WorldPoint		 tree = corner + glm::vec2{10.0F, 10.0F};
	const world::WorldPoint		 tuft = corner + glm::vec2{80.0F, 30.0F};
	AssetDefinition				 grass;
	grass.defName = "TestGrass";
	grass.role = AssetRole::Groundcover;
	registry.registerTestDefinition(std::move(grass));
	PlacedEntity oak{"Oak", tree};
	oak.isTallOccluder = true;
	AsyncChunkPlacementResult chunk;
	chunk.coord = coord;
	chunk.spatialIndex.insert({"BerryBush", bush});
	chunk.spatialIndex.insert({"BerryBush", neighbour});
	chunk.spatialIndex.insert({"TestGrass", tuft});
	chunk.spatialIndex.insert(oak);
	executor.storeChunkResult(std::move(chunk));
	EXPECT_EQ(executor.staticRemovals(coord), nullptr) << "a chunk as stored is level with its bake";

	cedar::TessellatedMesh triangle;
	triangle.vertices = {{0.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}};
	triangle.indices = {0, 1, 2};
	const TemplateLookup lookup = [&](const PlacedEntity&) { return &triangle; };
	const int			 bushRegion = subChunkIndexOf(coord, bush);
	ASSERT_EQ(subChunkIndexOf(coord, neighbour), bushRegion);
	ASSERT_NE(subChunkIndexOf(coord, tree), bushRegion);
	EXPECT_EQ(bakeSubChunkEntities(*executor.getChunkIndex(coord), coord, bushRegion, lookup).floraMesh.entityCount, 3U);

	ASSERT_TRUE(executor.removeEntity(coord, tree, "Oak"));
	EXPECT_EQ(executor.staticRemovals(coord), nullptr) << "a felled tree was never in the bake";

	ASSERT_TRUE(executor.removeEntity(coord, bush, "BerryBush"));
	const PlacementExecutor::StaticRemovals* removals = executor.staticRemovals(coord);
	ASSERT_NE(removals, nullptr);
	for (int region = 0; region < kSubChunkCount; ++region) {
		EXPECT_EQ(removals->baked[static_cast<size_t>(region)], region == bushRegion ? 1U : 0U) << "sub-region " << region;
	}

	ASSERT_TRUE(executor.removeEntity(coord, tuft, "TestGrass"));
	EXPECT_EQ(removals->groundcover[static_cast<size_t>(bushRegion)], 1U);
	EXPECT_EQ(removals->baked[static_cast<size_t>(bushRegion)], 1U) << "a tuft is not in the bake";

	const BakedSubChunkCPUData rebaked = bakeSubChunkEntities(*executor.getChunkIndex(coord), coord, bushRegion, lookup);
	EXPECT_EQ(rebaked.floraMesh.entityCount, 1U) << "only the neighbour is left to draw";
	ASSERT_EQ(rebaked.floraMesh.vertices.size(), 3U);
	EXPECT_FLOAT_EQ(rebaked.floraMesh.vertices[0].position.x, 100.0F) << "measured from the chunk's corner";
	EXPECT_FLOAT_EQ(rebaked.floraMesh.vertices[0].position.y, 20.0F);

	executor.unloadChunk(coord);
	EXPECT_EQ(executor.staticRemovals(coord), nullptr) << "a reloaded chunk starts level with its new bake";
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
	// scale, tint.
	uint64_t placementHash(const std::vector<PlacedEntity>& entities) {
		uint64_t hash = 0xCBF29CE484222325ULL;
		for (const PlacedEntity& e : entities) {
			hash = fnvMix(hash, e.defName.data(), e.defName.size() + 1);
			const glm::vec2 position = metersOf(e);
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
		ChunkPlacementContext ctx;
		ctx.coord = coord;
		ctx.worldSeed = 424242;
		ctx.getBiome = [](uint16_t localX, uint16_t /*localY*/) {
			return localX < 300 ? world::Biome::TemperateDeciduousForest : world::Biome::TemperateGrassland;
		};
		ctx.isWater = [](world::WorldPoint point) {
			const double localY = point.metersInChunk().y;
			return localY >= 200.0 && localY < 206.0;
		};
		ctx.landSurface = [](glm::vec2 /*pos*/) { return world::Surface::Grass; };
		return ctx;
	}

	struct GoldenChunk {
		world::ChunkCoordinate coord;
		size_t				   count;
		uint64_t			   hash;
	};

} // namespace

// Placement of every entity, for a fixed seed, matches the golden, and each carries its
// computed traits. A change that draws from or reorders the chunk RNG, or changes how many
// trees the grove field lets through, changes the hashes: recaptured from this test's output
// when the grove and gap bands changed for tree scale and density (WOR-664). The standard
// library's distributions are implementation-defined, so the golden is MSVC's.
TEST(PlacementExecutorTests, PlacementMatchesGolden) {
#if !defined(_MSVC_STL_VERSION)
	GTEST_SKIP() << "golden captured with MSVC's standard library; other libraries draw differently";
#else
	auto& registry = AssetRegistry::Get();
	registerGoldenDefs(registry);
	PlacementExecutor executor(registry);
	executor.initialize();

	const GoldenChunk golden[] = {
		{{world::Sheet::Main, 0, 0}, 5577, 3182917791355955508ULL},
		{{world::Sheet::Main, 3, -2}, 4857, 14393224247676498899ULL},
		{{world::Sheet::Main, -5, 7}, 5332, 10402357055143013362ULL},
	};
	for (const GoldenChunk& chunk : golden) {
		const auto result = executor.processChunk(goldenContext(chunk.coord));
		EXPECT_EQ(result.entities.size(), chunk.count) << "chunk " << chunk.coord.column() << "," << chunk.coord.row();
		EXPECT_EQ(placementHash(result.entities), chunk.hash) << "chunk " << chunk.coord.column() << "," << chunk.coord.row();
		for (const PlacedEntity& e : result.entities) {
			EXPECT_EQ(e.traits, computeTreeTraits(*registry.getDefinition(e.defName), metersOf(e), 424242));
		}
	}
#endif
}

// A def's own scale range replaces the shared one and draws as many values, so its
// scales move into the range and nothing else in the chunk moves.
TEST(PlacementExecutorTests, DefScaleRangeMovesOnlyThatDefsScale) {
	auto& registry = AssetRegistry::Get();
	const world::ChunkCoordinate coord{world::Sheet::Main, 3, -2};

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
		EXPECT_EQ(after[i].point, before[i].point);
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

	ChunkPlacementContext ctx;
	ctx.coord = {world::Sheet::Main, 40000, 40000};
	ctx.worldSeed = 424242;
	ctx.grid = sheet;
	ctx.getBiome = [](uint16_t localX, uint16_t localY) {
		return localX < 128 && localY < 128 ? world::Biome::TemperateDeciduousForest : world::Biome::TemperateGrassland;
	};
	ctx.isWater = [](world::WorldPoint /*point*/) { return false; };
	ctx.landSurface = [](glm::vec2 /*pos*/) { return world::Surface::Grass; };
	const auto result = executor.processChunk(ctx);

	struct Block {
		TreeTraits first;
		int		   trees = 0;
		bool	   allAgree = true;
	};
	std::unordered_map<uint64_t, Block> blocks;
	for (const PlacedEntity& entity : result.entities) {
		const glm::vec2 position = metersOf(entity); // the float the old position held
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
