#include "AsyncChunkProcessor.h"

#include "PlacementExecutor.h"

#include <assets/AssetRegistry.h>

#include <world/chunk/ApronField.h>
#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <future>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

using namespace assets;

namespace {

	// The seed of the shipped quickstart planet, so the world under test is the one a
	// player lands on.
	constexpr uint64_t kQuickstartSeed = 424242;
	constexpr uint64_t kOtherWorldSeed = 987654321;

	// One ready chunk at the origin of an all-grassland world with the given seed, so what the chunk
	// grows is decided by the world seed alone.
	std::unique_ptr<world::ChunkManager> loadOriginChunk(uint64_t worldSeed) {
		auto chunks = std::make_unique<world::ChunkManager>(std::make_unique<world::SyntheticWorldSampler>(worldSeed, world::SyntheticMap{}));
		chunks->setLoadRadius(0);
		chunks->update(world::WorldPoint{} + glm::vec2(0.0F, 0.0F));
		chunks->finishPendingGeneration();
		return chunks;
	}

	// Spaced like a tree stand, so both uses of the seed in placement show up: the
	// per-chunk RNG and the grove field that thins the stand into glades. Marked
	// groundcover so the worker's bake skips it; nothing generates a template for this
	// def, and the bake would log an error for every instance it looked up. Each one
	// holds a resource pool of several harvests, so one can be left partly harvested.
	AssetDefinition makeStandDef() {
		AssetDefinition def;
		def.defName = "Groundcover_TestStand";
		def.role = AssetRole::Groundcover;

		HarvestableCapability harvestable;
		harvestable.totalResourceMin = 3;
		harvestable.totalResourceMax = 9;
		def.capabilities.harvestable = harvestable;

		BiomePlacement placement;
		placement.biomeName = world::biomeToString(world::Biome::TemperateGrassland);
		placement.spawnChance = 0.05F;
		placement.distribution = Distribution::Spaced;
		placement.spacing.minDistance = 8.0F;
		def.placement.biomes.push_back(placement);
		return def;
	}

	// x, y in the chunk, defName, rotation, scale, brightness: the fields placement rolls, in a
	// sortable form so two layouts compare regardless of the index's iteration order.
	using Placement = std::tuple<float, float, std::string, float, float, float>;

	std::vector<Placement> layoutOf(const std::vector<PlacedEntity>& entities) {
		std::vector<Placement> layout;
		layout.reserve(entities.size());
		for (const PlacedEntity& entity : entities) {
			const glm::vec2 position(entity.offset.meters());
			layout.emplace_back(position.x, position.y, entity.defName, entity.rotation, entity.scale, entity.colorTint.r);
		}
		std::sort(layout.begin(), layout.end());
		return layout;
	}

	::testing::AssertionResult sameLayout(const std::vector<Placement>& actual, const std::vector<Placement>& expected) {
		if (actual == expected) {
			return ::testing::AssertionSuccess();
		}
		std::vector<Placement> shared;
		std::set_intersection(actual.begin(), actual.end(), expected.begin(), expected.end(), std::back_inserter(shared));
		return ::testing::AssertionFailure() << actual.size() << " entities placed against " << expected.size() << " expected, "
											 << shared.size() << " in common";
	}

	// The reference: placement computed straight from the executor with `seed`, no processor involved.
	std::vector<Placement> placeDirectly(const PlacementExecutor& executor, const world::Chunk& chunk, uint64_t seed) {
		ChunkPlacementContext ctx{.grid = world::WorldGrid::active()};
		ctx.coord = chunk.coordinate();
		ctx.worldSeed = seed;
		ctx.getBiome = [&chunk](uint16_t x, uint16_t y) {
			return chunk.getTile(x, y).primaryBiome;
		};
		world::ChunkNeighborhood neighborhood(chunk.coordinate(), chunk.biomeData(), chunk.worldSeed(), chunk.worldGrid());
		ctx.neighborBiome = [&neighborhood](int32_t columnSteps, int32_t rowSteps, uint16_t x, uint16_t y) {
			return neighborhood.biomes(columnSteps, rowSteps).at(x, y).primary;
		};
		// The sampled world is all land, so the polygon water test the processor uses is false everywhere too.
		ctx.isWater = [](glm::dvec2 /*metersInChunk*/) {
			return false;
		};
		ctx.landSurface = [](glm::dvec2 /*metersInChunk*/) {
			return world::Surface::Grass;
		};
		return layoutOf(executor.computeChunkEntities(ctx).entities);
	}

	// Launch the chunk and block until it is integrated. No deadline: a slow runner can't be told
	// from a hang by the clock, so a task that never finishes is left to the assets-tests ctest TIMEOUT.
	::testing::AssertionResult placeAndWait(AsyncChunkProcessor& processor, const std::shared_ptr<const world::Chunk>& chunk) {
		processor.launchTask(chunk, world::ChunkJobPriority::View);
		if (!processor.isProcessing(chunk->coordinate())) {
			return ::testing::AssertionFailure() << "launchTask did not start the chunk";
		}
		processor.waitAll();
		return ::testing::AssertionSuccess();
	}

	class AsyncChunkProcessorTests : public ::testing::Test {
	  protected:
		// Generating a chunk is the slow part, so each world is built once for the suite.
		static void SetUpTestSuite() {
			quickstartWorld = loadOriginChunk(kQuickstartSeed);
			otherWorld = loadOriginChunk(kOtherWorldSeed);
		}
		static void TearDownTestSuite() {
			quickstartWorld.reset();
			otherWorld.reset();
		}

		void SetUp() override {
			AssetRegistry& registry = AssetRegistry::Get();
			registry.clear();
			registry.registerTestDefinition(makeStandDef());

			executor = std::make_unique<PlacementExecutor>(registry);
			executor->initialize();
		}
		void TearDown() override { AssetRegistry::Get().clear(); }

		static std::shared_ptr<const world::Chunk> quickstartChunk() { return quickstartWorld->sharedChunk({world::Sheet::Main, 0, 0}); }
		static std::shared_ptr<const world::Chunk> otherChunk() { return otherWorld->sharedChunk({world::Sheet::Main, 0, 0}); }

		// What the executor holds for the chunk once a processor has integrated it.
		[[nodiscard]] std::vector<Placement> storedLayout(const world::Chunk& chunk) const {
			const SpatialIndex* index = executor->getChunkIndex(chunk.coordinate());
			return index != nullptr ? layoutOf(index->allEntities()) : std::vector<Placement>{};
		}

		// What is left to harvest in each placed entity, in the layout's order; nullopt where nothing is.
		[[nodiscard]] std::vector<std::optional<uint32_t>> poolsOf(const std::vector<Placement>& layout) const {
			std::vector<std::optional<uint32_t>> pools;
			pools.reserve(layout.size());
			for (const Placement& placed : layout) {
				pools.push_back(executor->getResourceCount(world::WorldPoint{} + glm::vec2{std::get<0>(placed), std::get<1>(placed)},std::get<2>(placed)));
			}
			return pools;
		}

		// Drops a chunk's placement data, as the processor does when the chunk unloads.
		void evict(const world::Chunk& chunk) { executor->unloadChunk(chunk.coordinate()); }

		// A one-worker manager over an all-grassland world with nothing loaded, for a test that follows its changes.
		static std::unique_ptr<world::ChunkManager> emptyManager() {
			return std::make_unique<world::ChunkManager>(
				std::make_unique<world::SyntheticWorldSampler>(kQuickstartSeed, world::SyntheticMap{}), world::grove::CanopyCover{}, 1
			);
		}

		// The same with its origin chunk generated, and the camera keeping nothing else.
		static std::unique_ptr<world::ChunkManager> originManager() {
			auto chunks = emptyManager();
			chunks->setLoadRadius(0);
			chunks->setUnloadRadius(0);
			chunks->update(world::WorldPoint{} + glm::vec2(10.0F, 10.0F));
			chunks->finishPendingGeneration();
			return chunks;
		}

		inline static std::unique_ptr<world::ChunkManager> quickstartWorld;
		inline static std::unique_ptr<world::ChunkManager> otherWorld;

		std::unique_ptr<PlacementExecutor>				   executor;
	};

} // namespace

// A chunk is placed from the seed its own world carries.
TEST_F(AsyncChunkProcessorTests, PlacesWithTheChunksOwnSeed) {
	const std::shared_ptr<const world::Chunk> chunk = quickstartChunk();
	ASSERT_NE(chunk, nullptr);
	ASSERT_EQ(chunk->worldSeed(), kQuickstartSeed);

	AsyncChunkProcessor processor(*quickstartWorld, *executor);
	ASSERT_TRUE(placeAndWait(processor, chunk));

	const std::vector<Placement> expected = placeDirectly(*executor, *chunk, kQuickstartSeed);
	ASSERT_FALSE(expected.empty()) << "the test world should grow something";
	EXPECT_TRUE(sameLayout(storedLayout(*chunk), expected));
}

// One processor serves every chunk of a session, so the seed has to come from the chunk:
// two worlds put through the same processor come out as two layouts.
TEST_F(AsyncChunkProcessorTests, EachChunkKeepsItsOwnWorldsLayout) {
	const std::shared_ptr<const world::Chunk> quickstart = quickstartChunk();
	const std::shared_ptr<const world::Chunk> other = otherChunk();
	ASSERT_NE(quickstart, nullptr);
	ASSERT_NE(other, nullptr);
	ASSERT_EQ(quickstart->coordinate(), other->coordinate());

	AsyncChunkProcessor processor(*quickstartWorld, *executor);

	ASSERT_TRUE(placeAndWait(processor, quickstart));
	const std::vector<Placement> quickstartLayout = storedLayout(*quickstart);
	evict(*quickstart);

	ASSERT_TRUE(placeAndWait(processor, other));
	const std::vector<Placement> otherLayout = storedLayout(*other);

	EXPECT_TRUE(sameLayout(quickstartLayout, placeDirectly(*executor, *quickstart, kQuickstartSeed)));
	EXPECT_TRUE(sameLayout(otherLayout, placeDirectly(*executor, *other, kOtherWorldSeed)));
	EXPECT_TRUE(quickstartLayout != otherLayout) << "different seeds should not grow the same chunk";
}

// The reported symptom: a chunk that scrolls out and is loaded again comes back different.
// GameLoadingScene places the first chunks and GameScene every one after, each with a processor of its own.
TEST_F(AsyncChunkProcessorTests, ReloadedChunkKeepsItsLayout) {
	const std::shared_ptr<const world::Chunk> chunk = quickstartChunk();
	ASSERT_NE(chunk, nullptr);

	AsyncChunkProcessor loading(*quickstartWorld, *executor);
	ASSERT_TRUE(placeAndWait(loading, chunk));
	const std::vector<Placement> atLoad = storedLayout(*chunk);
	ASSERT_FALSE(atLoad.empty());
	evict(*chunk);

	AsyncChunkProcessor streaming(*quickstartWorld, *executor);
	ASSERT_TRUE(placeAndWait(streaming, chunk));
	EXPECT_TRUE(sameLayout(storedLayout(*chunk), atLoad));
}

// A felled tree stays felled: what removeEntity took out of a chunk is not placed again when the
// chunk scrolls out and is loaded again, and the rest of the chunk comes back as it was.
TEST_F(AsyncChunkProcessorTests, RemovedEntityStaysRemovedWhenItsChunkReloads) {
	const std::shared_ptr<const world::Chunk> chunk = quickstartChunk();
	ASSERT_NE(chunk, nullptr);

	AsyncChunkProcessor loading(*quickstartWorld, *executor);
	ASSERT_TRUE(placeAndWait(loading, chunk));
	std::vector<Placement> expected = storedLayout(*chunk);
	ASSERT_GT(expected.size(), 1U);

	const auto		  removed = expected.begin() + static_cast<std::ptrdiff_t>(expected.size() / 2);
	const world::WorldPoint removedAt = world::WorldPoint{} + glm::vec2{std::get<0>(*removed), std::get<1>(*removed)};
	const std::string removedDef = std::get<2>(*removed);
	ASSERT_TRUE(executor->removeEntity(chunk->coordinate(), removedAt, removedDef));
	expected.erase(removed);
	const std::vector<std::optional<uint32_t>> pools = poolsOf(expected);
	evict(*chunk);

	AsyncChunkProcessor streaming(*quickstartWorld, *executor);
	ASSERT_TRUE(placeAndWait(streaming, chunk));
	EXPECT_TRUE(sameLayout(storedLayout(*chunk), expected));
	EXPECT_FALSE(executor->getResourceCount(removedAt, removedDef).has_value()) << "nothing is left to harvest where it stood";
	EXPECT_EQ(poolsOf(expected), pools) << "the ones still standing keep their pools";
	// The entity list, which the worker bakes the chunk's mesh from, leaves it out as the index does.
	EXPECT_TRUE(sameLayout(placeDirectly(*executor, *chunk, kQuickstartSeed), expected));
}

// A partly harvested node comes back with what was left in it and an emptied one comes back empty,
// neither refilled.
TEST_F(AsyncChunkProcessorTests, HarvestedPoolsKeepTheirCountsWhenTheirChunkReloads) {
	const std::shared_ptr<const world::Chunk> chunk = quickstartChunk();
	ASSERT_NE(chunk, nullptr);

	AsyncChunkProcessor loading(*quickstartWorld, *executor);
	ASSERT_TRUE(placeAndWait(loading, chunk));
	const std::vector<Placement> atLoad = storedLayout(*chunk);
	ASSERT_GT(atLoad.size(), 2U);
	std::vector<std::optional<uint32_t>> pools = poolsOf(atLoad);
	ASSERT_EQ(std::count(pools.begin(), pools.end(), std::optional<uint32_t>{}), 0);

	const auto draw = [&](size_t placed, uint32_t units) {
		const world::WorldPoint at = world::WorldPoint{} + glm::vec2{std::get<0>(atLoad[placed]), std::get<1>(atLoad[placed])};
		return executor->decrementResourceCount(at, std::get<2>(atLoad[placed]), units);
	};
	const size_t partly = atLoad.size() / 2;
	const size_t emptied = partly + 1;
	ASSERT_EQ(draw(partly, 1), 1U);
	pools[partly] = *pools[partly] - 1;
	ASSERT_EQ(draw(emptied, *pools[emptied]), *pools[emptied]);
	pools[emptied] = std::nullopt;
	evict(*chunk);

	AsyncChunkProcessor streaming(*quickstartWorld, *executor);
	ASSERT_TRUE(placeAndWait(streaming, chunk));
	EXPECT_EQ(poolsOf(atLoad), pools);
}

// A placement cancelled before its job starts never reaches the executor: no index, not placed, no bake, and the
// processor's destructor neither waits on it nor publishes it.
TEST_F(AsyncChunkProcessorTests, CancelledPlacementNeverPublishes) {
	const std::shared_ptr<const world::Chunk> chunk = quickstartChunk();
	ASSERT_NE(chunk, nullptr);

	// One worker, held by a job that waits on the test, so the placement stays queued until it is cancelled
	const std::unique_ptr<world::ChunkManager> chunks = emptyManager();
	world::ChunkJobs&						   jobs = chunks->jobs();
	std::promise<void>						   release;
	std::promise<void> started;
	auto			   held = jobs.submit<int>(world::ChunkJobPriority::View, [gate = release.get_future().share(), &started]() {
		  started.set_value();
		  gate.wait();
		  return 0;
	});
	started.get_future().wait();
	{
		AsyncChunkProcessor processor(*chunks, *executor);
		processor.launchTask(chunk, world::ChunkJobPriority::View);
		ASSERT_TRUE(processor.isProcessing(chunk->coordinate()));
		processor.cancel(chunk->coordinate());
		EXPECT_FALSE(processor.isProcessing(chunk->coordinate()));
		EXPECT_EQ(jobs.queuedCount(), 0U) << "the cancelled job left the queue";
		release.set_value();
		held.wait();
		processor.waitAll();
		EXPECT_EQ(processor.pollCompleted(), 0U);
		EXPECT_TRUE(processor.takeReadyBakes().empty());
	}
	EXPECT_EQ(executor->getChunkIndex(chunk->coordinate()), nullptr);
	EXPECT_TRUE(chunks->placedChunks().empty());
}

// The processor follows the chunk manager: a placement queued for a chunk the manager has since unloaded is cancelled,
// and a generated chunk not yet placed is queued.
TEST_F(AsyncChunkProcessorTests, UpdateCancelsThePlacementOfAnUnloadedChunk) {
	const std::unique_ptr<world::ChunkManager> chunks = originManager();
	const world::ChunkCoordinate			   home{world::Sheet::Main, 0, 0};
	ASSERT_NE(chunks->getChunk(home), nullptr);

	std::promise<void> release;
	auto			   held = chunks->jobs().submit<int>(world::ChunkJobPriority::View, [gate = release.get_future().share()]() {
		  gate.wait();
		  return 0;
	});
	AsyncChunkProcessor processor(*chunks, *executor);
	processor.update();
	ASSERT_TRUE(processor.isProcessing(home));

	// The camera leaves: the chunk unloads (its successor's generation waits behind the held worker)
	chunks->update(world::WorldPoint{} + glm::vec2(5000.0F, 10.0F));
	ASSERT_FALSE(chunks->isLoaded(home));
	processor.update();
	EXPECT_FALSE(processor.isProcessing(home));

	release.set_value();
	held.wait();
	processor.waitAll();
	EXPECT_EQ(executor->getChunkIndex(home), nullptr);
	EXPECT_TRUE(chunks->placedChunks().empty());
}

// A placement that finished for a chunk the manager unloaded since is dropped, not published: update cancels before it
// publishes.
TEST_F(AsyncChunkProcessorTests, FinishedPlacementOfAnUnloadedChunkIsNeverPublished) {
	const std::unique_ptr<world::ChunkManager> chunks = originManager();
	const world::ChunkCoordinate			   home{world::Sheet::Main, 0, 0};
	ASSERT_NE(chunks->getChunk(home), nullptr);

	AsyncChunkProcessor processor(*chunks, *executor);
	processor.update();
	ASSERT_TRUE(processor.isProcessing(home));

	// One worker runs view jobs in the order they were queued, so the placement is done once this later one is
	auto after = chunks->jobs().submit<int>(world::ChunkJobPriority::View, [] { return 0; });
	after.wait();

	chunks->update(world::WorldPoint{} + glm::vec2(5000.0F, 10.0F));
	ASSERT_FALSE(chunks->isLoaded(home));
	processor.update();
	EXPECT_FALSE(processor.isProcessing(home));
	const auto bakes = processor.takeReadyBakes();
	EXPECT_TRUE(std::none_of(bakes.begin(), bakes.end(), [&home](const auto& bake) { return bake.first == home; }));

	processor.waitAll();
	EXPECT_EQ(executor->getChunkIndex(home), nullptr);
	EXPECT_FALSE(chunks->placed(home));
}

// The processor works from the manager's changes, not a walk of the loaded chunks: a chunk whose ground came ready is
// queued once, published and marked placed; with nothing changed an update queues nothing, even for a loaded chunk
// with no placement; and the chunk's unloading drops its placement data.
TEST_F(AsyncChunkProcessorTests, PlacementFollowsTheChunkChanges) {
	const std::unique_ptr<world::ChunkManager> chunks = originManager();
	const world::ChunkCoordinate			   home{world::Sheet::Main, 0, 0};

	AsyncChunkProcessor processor(*chunks, *executor);
	processor.update();
	ASSERT_TRUE(processor.isProcessing(home)) << "queued from the ground ready the new reader starts with";
	processor.waitAll();
	ASSERT_NE(executor->getChunkIndex(home), nullptr);
	EXPECT_TRUE(chunks->placed(home));

	executor->unloadChunk(home);
	processor.update();
	EXPECT_FALSE(processor.isProcessing(home)) << "nothing changed, so nothing is queued";
	ASSERT_TRUE(placeAndWait(processor, chunks->sharedChunk(home)));
	ASSERT_NE(executor->getChunkIndex(home), nullptr);

	chunks->update(world::WorldPoint{} + glm::vec2(5000.0F, 10.0F));
	ASSERT_FALSE(chunks->isLoaded(home));
	EXPECT_FALSE(chunks->placed(home)) << "the placed state goes with the chunk";
	processor.update();
	EXPECT_EQ(executor->getChunkIndex(home), nullptr) << "the unloaded change dropped its placement data";
}

// A chunk that loads again is queued from its GroundReady and placed again; a chunk whose ground is rebuilt has its
// placement dropped and is placed again from the rebuilt ground. Placed fires each time.
TEST_F(AsyncChunkProcessorTests, AReloadOrARebuildPlacesTheChunkAgain) {
	const std::unique_ptr<world::ChunkManager> chunks = originManager();
	const world::ChunkCoordinate			   home{world::Sheet::Main, 0, 0};
	const std::shared_ptr<world::ChunkChanges> watcher = chunks->subscribe();
	const auto placedCount = [&watcher, &home] {
		const std::vector<world::ChunkChange> changes = watcher->take();
		return std::count(changes.begin(), changes.end(), world::ChunkChange{home, world::ChunkChangeKind::Placed});
	};

	AsyncChunkProcessor processor(*chunks, *executor);
	processor.update();
	processor.waitAll();
	ASSERT_EQ(placedCount(), 1);

	chunks->update(world::WorldPoint{} + glm::vec2(5000.0F, 10.0F));
	processor.update();
	ASSERT_EQ(executor->getChunkIndex(home), nullptr);
	chunks->update(world::WorldPoint{} + glm::vec2(10.0F, 10.0F));
	chunks->finishPendingGeneration();
	processor.update();
	EXPECT_TRUE(processor.isProcessing(home)) << "the chunk's GroundReady queued it again";
	processor.waitAll();
	EXPECT_TRUE(chunks->placed(home));
	EXPECT_EQ(placedCount(), 1);

	ASSERT_NE(executor->getChunkIndex(home), nullptr);
	chunks->rebuildGround(home);
	EXPECT_FALSE(chunks->placed(home)) << "the rebuilt ground has no entities handed over yet";
	processor.update();
	EXPECT_EQ(executor->getChunkIndex(home), nullptr) << "the old ground's placement went";
	EXPECT_TRUE(processor.isProcessing(home));
	processor.waitAll();
	EXPECT_NE(executor->getChunkIndex(home), nullptr);
	EXPECT_TRUE(chunks->placed(home));
	EXPECT_EQ(placedCount(), 1);
}
