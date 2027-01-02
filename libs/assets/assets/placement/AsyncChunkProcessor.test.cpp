#include "AsyncChunkProcessor.h"

#include "PlacedGround.test.h"
#include "PlacementExecutor.h"

#include <assets/AssetRegistry.h>

#include <world/chunk/ChunkJobs.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/GroundKeeper.h>
#include <worldgen/data/Biome.h>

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

	// All grassland, so what a chunk grows is decided by the world's seed alone.
	const std::shared_ptr<const world::PlanetGround>& grassland() {
		static const std::shared_ptr<const world::PlanetGround> planet = assets::testing::dryPlanet(worldgen::Biome::TemperateGrassland);
		return planet;
	}

	// A world with one chunk's ground made, the one about the test origin, and held for as long as it is wanted.
	class OneChunk {
	  public:
		explicit OneChunk(uint64_t worldSeed)
			: seed(worldSeed),
			  keeper(
				  {.chunks = grassland()->chunks(),
				   .make = [](world::ChunkCoordinate chunk) { return grassland()->make(chunk); },
				   .field = world::defaultSurfaceFieldParams(),
				   .workers = 1}
			  ) {
			takeAgain();
		}

		void letGo() {
			keeper.release(hold);
			keeper.update();
		}
		void takeAgain() {
			hold = keeper.hold({.outline = {world::test::origin().place()}, .takeMeters = 1.0, .keepMeters = 1.0});
			keeper.finish();
		}
		[[nodiscard]] bool isPlaced() const { return keeper.isPlaced(chunk, world::globe::GroundScope::All); }

		[[nodiscard]] AsyncChunkProcessor::Args with(PlacementExecutor& executor) {
			return {
				.ground = keeper,
				.planet = grassland(),
				.placement = executor,
				.worldSeed = seed,
				.field = world::defaultSurfaceFieldParams()
			};
		}

		const world::ChunkCoordinate chunk = world::test::origin().chunk();
		const uint64_t				 seed;
		world::globe::GroundKeeper	 keeper;

	  private:
		world::globe::GroundKeeper::HoldId hold{};
	};

	// Spaced like a tree stand, so both uses of the seed in placement show up: each
	// spot's own rolls and the grove field that thins the stand into glades. Marked
	// groundcover, which needs no template, and nothing generates one for this def. Each one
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

	// x, y in the chunk in whole micrometres, defName, rotation, scale, brightness: the fields placement rolls, in a
	// sortable form so two layouts compare regardless of the index's iteration order.
	using Placement = std::tuple<int32_t, int32_t, std::string, float, float, float>;

	std::vector<Placement> layoutOf(const std::vector<PlacedEntity>& entities) {
		std::vector<Placement> layout;
		layout.reserve(entities.size());
		for (const PlacedEntity& entity : entities) {
			layout.emplace_back(
				entity.offset.xMicrometers(),
				entity.offset.yMicrometers(),
				entity.defName,
				entity.rotation,
				entity.scale,
				entity.colorTint.r
			);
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

	world::WorldPoint pointOf(const Placement& placed) {
		return world::WorldPoint::fromMiddle(world::test::origin().chunk(), glm::dvec2(std::get<0>(placed), std::get<1>(placed)) * 1e-6);
	}

	// The reference: placement computed straight from the executor with `seed`, no processor involved.
	std::vector<Placement> placeDirectly(const PlacementExecutor& executor, uint64_t seed) {
		return layoutOf(
			executor.computeChunkEntities(assets::testing::contextOn(grassland(), executor, world::test::origin().chunk(), seed)).entities
		);
	}

	// Queues the chunk and waits until it is handed over. No deadline: a slow runner can't be told from a hang by the
	// clock, so a job that never finishes is left to the assets-tests ctest TIMEOUT. The update publishes nothing: a quick
	// worker can have placed the chunk by the end of it.
	::testing::AssertionResult placeAndWait(AsyncChunkProcessor& processor, const OneChunk& world) {
		processor.update(AsyncChunkProcessor::kNone);
		if (!processor.isProcessing(world.chunk)) {
			return ::testing::AssertionFailure() << "the chunk was not queued";
		}
		processor.waitAll();
		return ::testing::AssertionSuccess();
	}

	class AsyncChunkProcessorTests : public ::testing::Test {
	  protected:
		void SetUp() override {
			AssetRegistry& registry = AssetRegistry::Get();
			registry.clear();
			registry.registerTestDefinition(makeStandDef());

			executor = std::make_unique<PlacementExecutor>(registry);
			executor->initialize();
		}
		void TearDown() override { AssetRegistry::Get().clear(); }

		// What the executor holds for the chunk once a processor has handed it over.
		[[nodiscard]] std::vector<Placement> storedLayout() const {
			const SpatialIndex* index = executor->getChunkIndex(world::test::origin().chunk());
			return index != nullptr ? layoutOf(index->allEntities()) : std::vector<Placement>{};
		}

		// What is left to harvest in each placed entity, in the layout's order; nullopt where nothing is.
		[[nodiscard]] std::vector<std::optional<uint32_t>> poolsOf(const std::vector<Placement>& layout) const {
			std::vector<std::optional<uint32_t>> pools;
			pools.reserve(layout.size());
			for (const Placement& placed : layout) {
				pools.push_back(executor->getResourceCount(pointOf(placed), std::get<2>(placed)));
			}
			return pools;
		}

		OneChunk						   world{kQuickstartSeed};
		std::unique_ptr<PlacementExecutor> executor;
	};

} // namespace

// A chunk is placed by its world's seed, and two worlds grow it differently.
TEST_F(AsyncChunkProcessorTests, AChunkIsPlacedByItsWorldsSeed) {
	std::vector<Placement> quickstartLayout;
	{
		AsyncChunkProcessor processor(world.with(*executor));
		ASSERT_TRUE(placeAndWait(processor, world));
		quickstartLayout = storedLayout();
	}
	ASSERT_FALSE(quickstartLayout.empty()) << "the test world should grow something";
	EXPECT_TRUE(sameLayout(quickstartLayout, placeDirectly(*executor, kQuickstartSeed)));

	OneChunk			other(kOtherWorldSeed);
	AsyncChunkProcessor processor(other.with(*executor));
	ASSERT_TRUE(placeAndWait(processor, other));
	EXPECT_TRUE(sameLayout(storedLayout(), placeDirectly(*executor, kOtherWorldSeed)));
	EXPECT_TRUE(quickstartLayout != storedLayout()) << "different seeds should not grow the same chunk";
}

// The reported symptom: a chunk that scrolls out and is loaded again comes back different.
// GameLoadingScene places the first chunks and GameScene every one after, each with a processor of its own.
TEST_F(AsyncChunkProcessorTests, ReloadedChunkKeepsItsLayout) {
	AsyncChunkProcessor loading(world.with(*executor));
	ASSERT_TRUE(placeAndWait(loading, world));
	const std::vector<Placement> atLoad = storedLayout();
	ASSERT_FALSE(atLoad.empty());
	executor->unloadChunk(world.chunk);

	AsyncChunkProcessor streaming(world.with(*executor));
	ASSERT_TRUE(placeAndWait(streaming, world));
	EXPECT_TRUE(sameLayout(storedLayout(), atLoad));
}

// The game's processor takes over from the loading scene's: what that one placed stands from the first update on.
TEST_F(AsyncChunkProcessorTests, AProcessorAfterAnotherLeavesWhatIsPlaced) {
	{
		AsyncChunkProcessor loading(world.with(*executor));
		ASSERT_TRUE(placeAndWait(loading, world));
	}
	const SpatialIndex* placed = executor->getChunkIndex(world.chunk);
	ASSERT_NE(placed, nullptr);
	const uint64_t version = placed->membershipVersion();

	AsyncChunkProcessor game(world.with(*executor));
	game.update(AsyncChunkProcessor::kNone);
	EXPECT_FALSE(game.isProcessing(world.chunk));
	ASSERT_NE(executor->getChunkIndex(world.chunk), nullptr);
	EXPECT_EQ(executor->getChunkIndex(world.chunk)->membershipVersion(), version);

	world.keeper.remake(std::vector{world::test::origin().place()});
	world.keeper.finish();
	game.update(AsyncChunkProcessor::kNone);
	EXPECT_TRUE(game.isProcessing(world.chunk)) << "other ground is placed afresh";
}

// A felled tree stays felled: what removeEntity took out of a chunk is not placed again when the
// chunk scrolls out and is loaded again, and the rest of the chunk comes back as it was.
TEST_F(AsyncChunkProcessorTests, RemovedEntityStaysRemovedWhenItsChunkReloads) {
	AsyncChunkProcessor loading(world.with(*executor));
	ASSERT_TRUE(placeAndWait(loading, world));
	std::vector<Placement> expected = storedLayout();
	ASSERT_GT(expected.size(), 1U);

	const auto				removed = expected.begin() + static_cast<std::ptrdiff_t>(expected.size() / 2);
	const world::WorldPoint removedAt = pointOf(*removed);
	const std::string		removedDef = std::get<2>(*removed);
	ASSERT_TRUE(executor->removeEntity(world.chunk, removedAt, removedDef));
	expected.erase(removed);
	const std::vector<std::optional<uint32_t>> pools = poolsOf(expected);
	executor->unloadChunk(world.chunk);

	AsyncChunkProcessor streaming(world.with(*executor));
	ASSERT_TRUE(placeAndWait(streaming, world));
	EXPECT_TRUE(sameLayout(storedLayout(), expected));
	EXPECT_FALSE(executor->getResourceCount(removedAt, removedDef).has_value()) << "nothing is left to harvest where it stood";
	EXPECT_EQ(poolsOf(expected), pools) << "the ones still standing keep their pools";
	// The entity list leaves it out as the index does.
	EXPECT_TRUE(sameLayout(placeDirectly(*executor, kQuickstartSeed), expected));
}

// A partly harvested node comes back with what was left in it and an emptied one comes back empty,
// neither refilled.
TEST_F(AsyncChunkProcessorTests, HarvestedPoolsKeepTheirCountsWhenTheirChunkReloads) {
	AsyncChunkProcessor loading(world.with(*executor));
	ASSERT_TRUE(placeAndWait(loading, world));
	const std::vector<Placement> atLoad = storedLayout();
	ASSERT_GT(atLoad.size(), 2U);
	std::vector<std::optional<uint32_t>> pools = poolsOf(atLoad);
	ASSERT_EQ(std::count(pools.begin(), pools.end(), std::optional<uint32_t>{}), 0);

	const auto draw = [&](size_t placed, uint32_t units) {
		return executor->decrementResourceCount(pointOf(atLoad[placed]), std::get<2>(atLoad[placed]), units);
	};
	const size_t partly = atLoad.size() / 2;
	const size_t emptied = partly + 1;
	ASSERT_EQ(draw(partly, 1), 1U);
	pools[partly] = *pools[partly] - 1;
	ASSERT_EQ(draw(emptied, *pools[emptied]), *pools[emptied]);
	pools[emptied] = std::nullopt;
	executor->unloadChunk(world.chunk);

	AsyncChunkProcessor streaming(world.with(*executor));
	ASSERT_TRUE(placeAndWait(streaming, world));
	EXPECT_EQ(poolsOf(atLoad), pools);
}

// The processor follows the ground: a placement queued for a chunk that was dropped since is cancelled, and never reaches
// the executor. One still queued as the processor goes is cancelled with it.
TEST_F(AsyncChunkProcessorTests, ThePlacementOfADroppedChunkIsCancelled) {
	// The one worker is held by a job that waits on the test, so placements stay queued
	std::promise<void> release;
	std::promise<void> started;
	auto held = world.keeper.jobs().submit<int>(world::ChunkJobPriority::View, [gate = release.get_future().share(), &started]() {
		started.set_value();
		gate.wait();
		return 0;
	});
	started.get_future().wait();
	{
		AsyncChunkProcessor gone(world.with(*executor));
		gone.update();
		ASSERT_TRUE(gone.isProcessing(world.chunk));
	}
	EXPECT_EQ(world.keeper.jobs().queuedCount(), 0U) << "its job went with the processor";

	AsyncChunkProcessor processor(world.with(*executor));
	processor.update();
	ASSERT_TRUE(processor.isProcessing(world.chunk));
	world.letGo();
	const std::size_t queued = world.keeper.jobs().queuedCount(); // the freeing of its ground among them
	EXPECT_EQ(processor.update(), 0U);
	EXPECT_FALSE(processor.isProcessing(world.chunk));
	EXPECT_EQ(world.keeper.jobs().queuedCount(), queued - 1) << "the cancelled job left the queue";

	release.set_value();
	held.wait();
	processor.waitAll();
	EXPECT_EQ(executor->getChunkIndex(world.chunk), nullptr);
	EXPECT_FALSE(world.isPlaced());
}

// A placement that finished for a chunk dropped since is not published: update drops before it publishes.
TEST_F(AsyncChunkProcessorTests, TheFinishedPlacementOfADroppedChunkIsNeverPublished) {
	AsyncChunkProcessor processor(world.with(*executor));
	processor.update(AsyncChunkProcessor::kNone);
	ASSERT_TRUE(processor.isProcessing(world.chunk));

	// The one worker takes jobs in the order they were queued, so the placement is done once this later one is
	auto after = world.keeper.jobs().submit<int>(world::ChunkJobPriority::Hold, [] { return 0; });
	after.wait();

	world.letGo();
	EXPECT_EQ(processor.update(), 0U);
	EXPECT_FALSE(processor.isProcessing(world.chunk));
	processor.waitAll();
	EXPECT_EQ(executor->getChunkIndex(world.chunk), nullptr);
	EXPECT_FALSE(world.isPlaced());
}

// The thread that drops a chunk frees nothing itself, and its things go in the job that frees its ground.
TEST_F(AsyncChunkProcessorTests, ADroppedChunksThingsAreFreedOnAWorker) {
	AsyncChunkProcessor processor(world.with(*executor));
	ASSERT_TRUE(placeAndWait(processor, world));

	std::promise<void> release;
	std::promise<void> started;
	auto held = world.keeper.jobs().submit<int>(world::ChunkJobPriority::View, [gate = release.get_future().share(), &started]() {
		started.set_value();
		gate.wait();
		return 0;
	});
	started.get_future().wait();
	world.letGo();
	const std::size_t queued = world.keeper.jobs().queuedCount();
	const std::size_t spent = world.keeper.jobs().spentCount();
	processor.update();
	EXPECT_EQ(executor->getChunkIndex(world.chunk), nullptr);
	EXPECT_EQ(world.keeper.jobs().spentCount(), spent + 1) << "its index waits for the worker";
	EXPECT_EQ(world.keeper.jobs().queuedCount(), queued);
	release.set_value();
	held.wait();
}

#ifdef DEVELOPMENT_BUILD
// Publishing a chunk asks for no def by name, however many things stand on it: their pools were rolled on the worker.
TEST_F(AsyncChunkProcessorTests, PublishingLooksUpNoNames) {
	AsyncChunkProcessor processor(world.with(*executor));
	processor.update(AsyncChunkProcessor::kNone);
	auto after = world.keeper.jobs().submit<int>(world::ChunkJobPriority::Hold, [] { return 0; });
	after.wait(); // the one worker has placed the chunk by now

	AssetRegistry& registry = AssetRegistry::Get();
	registry.countNameLookups(true);
	EXPECT_EQ(processor.update(), 1U);
	EXPECT_EQ(registry.nameLookups(), 0U);
	registry.countNameLookups(false);
	const std::vector<Placement> stored = storedLayout();
	ASSERT_GT(stored.size(), 10U);
	EXPECT_TRUE(std::ranges::all_of(poolsOf(stored), [](const std::optional<uint32_t>& pool) { return pool.has_value(); }));
}
#endif

// However little time there is an update publishes one in view and one of the rest, each in the order they were queued.
TEST_F(AsyncChunkProcessorTests, ChunksLandAFewAtATimeAndInTheirTurn) {
	const world::WorldPoint origin = world::test::origin();
	const auto				holdAt = [&](double metersEast, world::HoldKind kind) {
		 const world::WorldPoint at = origin + glm::vec2(static_cast<float>(metersEast), 0.0F);
		 world.keeper.hold({.kind = kind, .outline = {at.place()}, .takeMeters = 1.0, .keepMeters = 1.0});
		 world.keeper.finish();
		 return at.chunk();
	};
	AsyncChunkProcessor processor(world.with(*executor));
	ASSERT_TRUE(placeAndWait(processor, world));

	// East before west, so neither the chunks' names nor their holds give the order away
	const std::vector<world::ChunkCoordinate> viewed = [&] {
		std::vector<world::ChunkCoordinate> chunks;
		for (const double east : {1800.0, -1800.0, 1200.0}) {
			chunks.push_back(holdAt(east, world::HoldKind::View));
			processor.update(AsyncChunkProcessor::kNone);
		}
		return chunks;
	}();
	const world::ChunkCoordinate colonists = holdAt(-1200.0, world::HoldKind::Mover);
	processor.update(AsyncChunkProcessor::kNone);
	for (const world::ChunkCoordinate chunk : {viewed[0], viewed[1], viewed[2], colonists}) {
		ASSERT_TRUE(processor.isProcessing(chunk));
	}
	auto after = world.keeper.jobs().submit<int>(world::ChunkJobPriority::Hold, [] { return 0; });
	after.wait();

	const auto isPlaced = [&](world::ChunkCoordinate chunk) {
		return executor->getChunkIndex(chunk) != nullptr;
	};
	constexpr AsyncChunkProcessor::Duration kNoTimeAtAll(1);
	EXPECT_EQ(processor.update(kNoTimeAtAll), 2U);
	EXPECT_TRUE(isPlaced(colonists)) << "last in line, but someone stands there";
	EXPECT_TRUE(isPlaced(viewed[0]));
	EXPECT_EQ(processor.update(kNoTimeAtAll), 1U);
	EXPECT_TRUE(isPlaced(viewed[1]));
	EXPECT_FALSE(isPlaced(viewed[2]));
	EXPECT_EQ(processor.update(AsyncChunkProcessor::kAll), 1U);
	EXPECT_TRUE(isPlaced(viewed[2]));
}

// The processor works from the ground's changes: a chunk whose ground came ready is queued once, published, and marked
// placed; with nothing changed an update queues nothing; and the chunk's things go when it is dropped.
TEST_F(AsyncChunkProcessorTests, PlacementFollowsTheGroundsChanges) {
	AsyncChunkProcessor processor(world.with(*executor));
	ASSERT_TRUE(placeAndWait(processor, world)) << "queued from the ground there as the processor began";
	ASSERT_NE(executor->getChunkIndex(world.chunk), nullptr);
	EXPECT_TRUE(world.isPlaced());

	executor->unloadChunk(world.chunk);
	processor.update(AsyncChunkProcessor::kNone);
	EXPECT_FALSE(processor.isProcessing(world.chunk)) << "nothing changed, so nothing is queued";

	executor->storeChunkResult({.coord = world.chunk});
	world.letGo();
	EXPECT_FALSE(world.isPlaced()) << "that it was placed goes with the chunk";
	processor.update();
	EXPECT_EQ(executor->getChunkIndex(world.chunk), nullptr);
}

// A chunk that comes back is placed again, and one with other ground has its things dropped and is placed by the new
// ground. Placed is told each time.
TEST_F(AsyncChunkProcessorTests, AChunkIsPlacedAgainWhenItsGroundIsMadeAgain) {
	const std::shared_ptr<world::globe::GroundChanges> watcher = world.keeper.subscribe(world::globe::GroundScope::All);
	const auto										   placedCount = [&] {
		const std::vector<world::globe::GroundChange> changes = watcher->take();
		return std::ranges::count(changes, world::globe::GroundChange{world.chunk, world::globe::GroundChangeKind::Placed});
	};
	AsyncChunkProcessor processor(world.with(*executor));
	ASSERT_TRUE(placeAndWait(processor, world));
	EXPECT_EQ(placedCount(), 1);

	world.letGo();
	processor.update();
	ASSERT_EQ(executor->getChunkIndex(world.chunk), nullptr);
	world.takeAgain();
	ASSERT_TRUE(placeAndWait(processor, world));
	EXPECT_TRUE(world.isPlaced());
	EXPECT_EQ(placedCount(), 1);

	ASSERT_NE(executor->getChunkIndex(world.chunk), nullptr);
	world.keeper.remake(std::vector{world::test::origin().place()});
	world.keeper.finish();
	EXPECT_FALSE(world.isPlaced()) << "the new ground has none of its things yet";
	processor.update(AsyncChunkProcessor::kNone);
	EXPECT_EQ(executor->getChunkIndex(world.chunk), nullptr) << "what stood on the old ground went";
	EXPECT_TRUE(processor.isProcessing(world.chunk));
	processor.waitAll();
	EXPECT_NE(executor->getChunkIndex(world.chunk), nullptr);
	EXPECT_TRUE(world.isPlaced());
	EXPECT_EQ(placedCount(), 1);
}
