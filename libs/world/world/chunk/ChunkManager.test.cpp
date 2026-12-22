#include "ChunkManager.h"
#include "MockWorldSampler.h"

#include "world/camera/WorldCamera.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <gtest/gtest.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <future>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

using namespace world;

namespace {

	/// The chunks within `range` of `point`, as a mover takes them.
	std::vector<ChunkCoordinate> chunksNear(WorldPoint point, float range) {
		std::vector<ChunkCoordinate> chunks;
		appendSpan(WorldGrid::active(), chunksWithin(point, range), chunks);
		return chunks;
	}

	constexpr float kColonistRange = 46.0F;

} // namespace

// ============================================================================
// ChunkManager Basic Tests
// ============================================================================

class ChunkManagerTest : public ::testing::Test {
  protected:
	void SetUp() override {
		auto sampler = std::make_unique<MockWorldSampler>(kTestSeed);
		manager = std::make_unique<ChunkManager>(std::move(sampler));
	}

	static constexpr uint64_t kTestSeed = 12345;
	WorldGrid::Scope		  grid{test::earthSheet()};
	const test::TestPoints	  at{test::origin()};
	// Each loaded chunk generates its 262k tiles on a worker and the manager's
	// destructor waits for them, so a test loads only as many chunks as it checks.
	std::unique_ptr<ChunkManager> manager;
};

TEST_F(ChunkManagerTest, InitiallyEmpty) {
	EXPECT_EQ(manager->loadedChunkCount(), 0);
}

TEST_F(ChunkManagerTest, InitialCenterChunk) {
	ChunkCoordinate center = manager->centerChunk();

	EXPECT_EQ(center.column(), 0);
	EXPECT_EQ(center.row(), 0);
}

TEST_F(ChunkManagerTest, DefaultLoadRadius) {
	EXPECT_EQ(manager->loadRadius(), 2);
}

TEST_F(ChunkManagerTest, DefaultUnloadRadius) {
	EXPECT_EQ(manager->unloadRadius(), 4);
}

// ============================================================================
// Loading Tests
// ============================================================================

TEST_F(ChunkManagerTest, UpdateLoadsChunksAtOrigin) {
	manager->setLoadRadius(0);
	manager->update(at(0.0F, 0.0F));

	EXPECT_GT(manager->loadedChunkCount(), 0);
}

TEST_F(ChunkManagerTest, LoadsCorrectNumberOfChunks) {
	manager->setLoadRadius(1);
	manager->update(at(256.0F, 256.0F));

	// With radius 1: 3x3 = 9 chunks
	EXPECT_EQ(manager->loadedChunkCount(), 9);
}

TEST_F(ChunkManagerTest, LoadRadiusAffectsChunkCount) {
	manager->setLoadRadius(1);
	manager->update(at(0.0F, 0.0F));

	size_t countRadius1 = manager->loadedChunkCount();

	// Reset
	manager = std::make_unique<ChunkManager>(std::make_unique<MockWorldSampler>(kTestSeed));
	manager->setLoadRadius(0);
	manager->update(at(0.0F, 0.0F));

	size_t countRadius0 = manager->loadedChunkCount();

	EXPECT_GT(countRadius1, countRadius0);
}

TEST_F(ChunkManagerTest, GetChunkReturnsNullForUnloaded) {
	// Don't call update
	const Chunk* chunk = manager->getChunk(ChunkCoordinate(Sheet::Main, 0, 0));

	EXPECT_EQ(chunk, nullptr);
}

TEST_F(ChunkManagerTest, LoadedChunksHaveCorrectCoordinate) {
	manager->setLoadRadius(0);
	manager->update(at(256.0F, 256.0F));
	EXPECT_EQ(manager->getChunk(ChunkCoordinate(Sheet::Main, 0, 0)), nullptr) << "handed out only once generated";
	manager->finishPendingGeneration();

	const Chunk* chunk = manager->getChunk(ChunkCoordinate(Sheet::Main, 0, 0));
	ASSERT_NE(chunk, nullptr);
	EXPECT_EQ(chunk->coordinate().column(), 0);
	EXPECT_EQ(chunk->coordinate().row(), 0);
}

// ============================================================================
// Unloading Tests
// ============================================================================

TEST_F(ChunkManagerTest, MovingCameraUnloadsDistantChunks) {
	// First load at origin
	manager->setLoadRadius(0);
	manager->setUnloadRadius(1);
	manager->update(at(0.0F, 0.0F));

	// Chunk at origin should be loaded
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 0, 0)));

	manager->finishPendingGeneration();

	// Move camera far away (beyond unload radius)
	manager->update(at(5000.0F, 5000.0F));

	// Chunk at origin should now be unloaded (distance > unload radius)
	EXPECT_FALSE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 0, 0)));
}

TEST_F(ChunkManagerTest, ChunksWithinUnloadRadiusRemain) {
	manager->setLoadRadius(0);
	manager->setUnloadRadius(3);
	manager->update(at(256.0F, 256.0F));

	manager->finishPendingGeneration();

	// Move camera slightly (chunk 0,0 to chunk 1,1)
	manager->update(at(768.0F, 768.0F));

	// Chunk (0, 0) is 1.41 chunks away (chebyshev = 1), should still be loaded
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 0, 0)));
}

// On a sheet that wraps, the chunks either side of the half-width line are columns 127 and 128 and neighbours: crossing
// the line keeps the chunk behind, and a chunk farther round still goes.
TEST_F(ChunkManagerTest, UnloadDistanceCountsAcrossTheHalfWidthLine) {
	const WorldGrid::Scope smallSheet{test::smallWrappingSheet()};
	const double		   halfWidth = test::kSmallSheetColumns * 256.0;
	manager->setLoadRadius(0);
	manager->setUnloadRadius(1);
	manager->update(at(halfWidth - 100.0, 10.0));
	ASSERT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 127, 0)));
	manager->finishPendingGeneration();

	manager->update(at(halfWidth + 100.0, 10.0));
	EXPECT_EQ(manager->centerChunk(), ChunkCoordinate(Sheet::Main, 128, 0));
	ASSERT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 128, 0)));
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 127, 0))) << "one chunk away across the line";
	manager->finishPendingGeneration();

	manager->update(at(halfWidth + 1200.0, 10.0));
	EXPECT_FALSE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 127, 0))) << "three chunks away";
}

// Astride the seam meridian the camera's ring, a mover's chunks, and the visible chunks all take the column the
// grid wraps to: the last column west of the seam, never a column below zero.
TEST_F(ChunkManagerTest, ChunksAstrideTheSeamTakeTheWrappedColumn) {
	const WorldGrid::Scope smallSheet{test::smallWrappingSheet()};
	const int32_t		   lastColumn = test::kSmallSheetColumns - 1;
	manager->setLoadRadius(0);
	manager->setUnloadRadius(0);
	manager->hold(HoldKind::Mover, chunksNear(at(10.0, 256.0), moverNearRange(kColonistRange)));
	manager->update(at(-100.0, 256.0));
	manager->finishPendingGeneration();
	EXPECT_EQ(manager->centerChunk(), ChunkCoordinate(Sheet::Main, lastColumn, 0));
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, lastColumn, 0))) << "the camera's chunk";
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 0, 0))) << "the mover's own chunk";
	EXPECT_EQ(manager->loadedChunkCount(), 2U) << "the mover's reach west of the seam is the camera's chunk";

	const std::vector<const Chunk*> visible = manager->getVisibleChunks(at(-10.0, 100.0), glm::dvec2(20.0, 10.0));
	ASSERT_EQ(visible.size(), 2U);
	EXPECT_EQ(visible[0]->coordinate(), ChunkCoordinate(Sheet::Main, lastColumn, 0));
	EXPECT_EQ(visible[1]->coordinate(), ChunkCoordinate(Sheet::Main, 0, 0));
}

// A camera ring and a mover's span that run past the sheet's lowest or highest row load nothing there: the grid names
// no chunk past the edge.
TEST_F(ChunkManagerTest, NothingLoadsPastTheEdgeRows) {
	const WorldGrid::Scope smallSheet{test::smallWrappingSheet()};
	manager->setLoadRadius(1);
	manager->setUnloadRadius(1);
	for (const bool low : {true, false}) {
		SCOPED_TRACE(low ? "the lowest row" : "the highest row");
		const int32_t edgeRow = low ? -test::kSmallSheetRows : test::kSmallSheetRows - 1;
		const double  edgeRowMiddle = edgeRow * 512.0 + 256.0;
		const auto	  moverChunks = chunksNear(at(256.0, edgeRowMiddle + (low ? -250.0 : 250.0)), moverNearRange(kColonistRange));
		manager->hold(HoldKind::Mover, moverChunks);
		manager->update(at(256.0, edgeRowMiddle));
		manager->finishPendingGeneration();
		EXPECT_EQ(manager->centerChunk(), ChunkCoordinate(Sheet::Main, 0, edgeRow));
		EXPECT_EQ(manager->loadedChunkCount(), 6U) << "three columns of the two rows at the edge";
		for (const Chunk* chunk : manager->getLoadedChunks()) {
			EXPECT_EQ(chunk->coordinate().sheet(), Sheet::Main) << "no chunk of a cap";
			EXPECT_TRUE(WorldGrid::active().contains(chunk->coordinate()));
		}
		manager->release(HoldKind::Mover, moverChunks);
	}
}

// ============================================================================
// Center Chunk Tracking Tests
// ============================================================================

TEST_F(ChunkManagerTest, CenterChunkUpdatesWithCamera) {
	manager->setLoadRadius(0);
	manager->update(at(0.0F, 0.0F));
	EXPECT_EQ(manager->centerChunk(), ChunkCoordinate(Sheet::Main, 0, 0));

	manager->update(at(600.0F, 0.0F));
	EXPECT_EQ(manager->centerChunk(), ChunkCoordinate(Sheet::Main, 1, 0));

	// West of the sheet's zero is across its seam, in its last columns.
	manager->update(at(-600.0F, -600.0F));
	EXPECT_EQ(manager->centerChunk(), WorldGrid::active().neighbor(ChunkCoordinate(Sheet::Main, 0, 0), -2, -2));
}

// ============================================================================
// GetLoadedChunks Tests
// ============================================================================

TEST_F(ChunkManagerTest, GetLoadedChunksReturnsAllChunks) {
	manager->setLoadRadius(1);
	manager->update(at(256.0F, 256.0F));
	manager->finishPendingGeneration();

	auto chunks = manager->getLoadedChunks();

	EXPECT_EQ(chunks.size(), manager->loadedChunkCount());
}

TEST_F(ChunkManagerTest, GetLoadedChunksConstVersion) {
	manager->setLoadRadius(1);
	manager->update(at(256.0F, 256.0F));
	manager->finishPendingGeneration();

	const ChunkManager& constManager = *manager;
	auto chunks = constManager.getLoadedChunks();

	EXPECT_EQ(chunks.size(), manager->loadedChunkCount());
}

// ============================================================================
// GetVisibleChunks Tests
// ============================================================================

TEST_F(ChunkManagerTest, GetVisibleChunksBasic) {
	manager->setLoadRadius(0);
	manager->update(at(256.0F, 256.0F));
	manager->finishPendingGeneration();

	// Query a rectangle that covers chunk (0, 0)
	auto visibleChunks = manager->getVisibleChunks(at(0.0, 0.0), glm::dvec2(512.0, 512.0));

	// Should include at least chunk (0, 0)
	EXPECT_GE(visibleChunks.size(), 1);
}

TEST_F(ChunkManagerTest, GetVisibleChunksReturnsOnlyLoadedChunks) {
	manager->setLoadRadius(1);
	manager->update(at(256.0F, 256.0F));
	manager->finishPendingGeneration();

	// Query a very large area
	auto visibleChunks = manager->getVisibleChunks(at(-10000.0, -10000.0), glm::dvec2(20000.0, 20000.0));

	// Should return all loaded chunks (none outside the loaded area)
	EXPECT_EQ(visibleChunks.size(), manager->loadedChunkCount());
}

// ============================================================================
// Configuration Tests
// ============================================================================

TEST_F(ChunkManagerTest, SetLoadRadius) {
	manager->setLoadRadius(5);
	EXPECT_EQ(manager->loadRadius(), 5);
}

TEST_F(ChunkManagerTest, SetUnloadRadius) {
	manager->setUnloadRadius(7);
	EXPECT_EQ(manager->unloadRadius(), 7);
}

// ============================================================================
// Counted holds
// ============================================================================
//
// The camera sits far away with load radius 0, so it holds exactly one chunk of its own and every other loaded chunk
// is the test's holds' doing.

class ChunkManagerHoldTest : public ChunkManagerTest {
  protected:
	void SetUp() override {
		ChunkManagerTest::SetUp();
		manager->setLoadRadius(0);
		manager->setUnloadRadius(0);
		manager->update(at(-100000.0, -100000.0));
	}

	[[nodiscard]] bool loaded(int32_t x, int32_t y) const { return manager->isLoaded(ChunkCoordinate(Sheet::Main, x, y)); }

	[[nodiscard]] size_t heldChunkCount() const { return manager->loadedChunkCount() - 1; }

	const std::vector<ChunkCoordinate> origin{ChunkCoordinate(Sheet::Main, 0, 0)};
};

TEST_F(ChunkManagerTest, HeldChunkSurvivesCameraLeaving) {
	manager->setLoadRadius(1);
	manager->setUnloadRadius(2);
	manager->hold(HoldKind::Mover, chunksNear(at(256.0F, 256.0F), moverNearRange(kColonistRange)));

	manager->update(at(256.0F, 256.0F));
	manager->finishPendingGeneration();

	// Pan far away: the camera's ring unloads, the colony's chunk stays
	manager->update(at(5000.0F, 5000.0F));
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 0, 0)));
	EXPECT_TRUE(manager->heldBy(ChunkCoordinate(Sheet::Main, 0, 0), HoldKind::Mover));
	EXPECT_FALSE(manager->heldBy(ChunkCoordinate(Sheet::Main, 0, 0), HoldKind::View));
	EXPECT_FALSE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 1, 0)));
	EXPECT_FALSE(manager->isLoaded(ChunkCoordinate(Sheet::Main, -1, -1)));
	EXPECT_EQ(manager->centerChunk(), ChunkCoordinate(Sheet::Main, 9, 9));
}

// Each kind's holds are counted apart: the chunk stays while any hold is left, and unloads on the last.
TEST_F(ChunkManagerHoldTest, HoldsAreCountedByKind) {
	manager->hold(HoldKind::Mover, origin);
	manager->hold(HoldKind::Mover, origin);
	manager->hold(HoldKind::Building, origin);
	EXPECT_EQ(manager->holdCount(origin[0], HoldKind::Mover), 2U);
	EXPECT_EQ(manager->holdCount(origin[0], HoldKind::Building), 1U);
	manager->finishPendingGeneration();
	const Chunk* chunk = manager->getChunk(origin[0]);
	ASSERT_NE(chunk, nullptr);

	manager->release(HoldKind::Mover, origin);
	manager->release(HoldKind::Mover, origin);
	EXPECT_FALSE(manager->heldBy(origin[0], HoldKind::Mover));
	EXPECT_TRUE(manager->heldBy(origin[0], HoldKind::Building));
	EXPECT_EQ(manager->getChunk(origin[0]), chunk) << "the building's hold keeps it";

	manager->release(HoldKind::Building, origin);
	EXPECT_FALSE(manager->held(origin[0]));
	EXPECT_FALSE(loaded(0, 0));
	EXPECT_EQ(heldChunkCount(), 0U);
}

// A chunk's record is there from its first hold, before its ground; given back before its ground is ready, the chunk
// is dropped and its job never hands it out.
TEST_F(ChunkManagerHoldTest, AChunkGivenBackWhileGeneratingIsDropped) {
	const std::shared_ptr<ChunkChanges> changes = manager->subscribe();
	manager->hold(HoldKind::Mover, origin);
	EXPECT_TRUE(manager->held(origin[0]));
	EXPECT_TRUE(loaded(0, 0));
	EXPECT_FALSE(manager->groundReady(origin[0]));

	manager->release(HoldKind::Mover, origin);
	EXPECT_FALSE(loaded(0, 0));
	manager->finishPendingGeneration();
	EXPECT_EQ(manager->getChunk(origin[0]), nullptr);
	for (const ChunkChange& change : changes->take()) {
		EXPECT_NE(change.coordinate, origin[0]) << "a dropped chunk is never reported";
	}
}

// A thousand holds in one chunk cost one chunk.
TEST_F(ChunkManagerHoldTest, ManyHoldsInOneChunkCostOneChunk) {
	for (int i = 0; i < 1000; ++i) {
		manager->hold(HoldKind::Mover, origin);
	}
	EXPECT_TRUE(loaded(0, 0));
	EXPECT_EQ(heldChunkCount(), 1U);
	EXPECT_EQ(manager->holdCount(origin[0], HoldKind::Mover), 1000U);
	manager->finishPendingGeneration();
}

// The camera's View hold is its load square, row by row, and what is in view; chunks it leaves stay held until they
// are past the unload radius, so a pan away and back inside that trail loads nothing again.
TEST_F(ChunkManagerTest, CameraPanInsideItsTrailReloadsNothing) {
	manager->setLoadRadius(1);
	manager->setUnloadRadius(2);
	manager->update(at(256.0F, 256.0F));
	manager->finishPendingGeneration();
	ASSERT_EQ(manager->viewChunks().size(), 9U);
	EXPECT_EQ(manager->viewChunks().front(), WorldGrid::active().neighbor(ChunkCoordinate(Sheet::Main, 0, 0), -1, -1).value());
	const std::vector<const Chunk*> before = manager->getLoadedChunks();

	for (const glm::dvec2 camera : {glm::dvec2(768.0, 256.0), glm::dvec2(768.0, 768.0), glm::dvec2(256.0, 768.0), glm::dvec2(256.0, 256.0)}) {
		manager->update(at(camera.x, camera.y));
		manager->finishPendingGeneration();
	}
	for (const Chunk* chunk : before) {
		EXPECT_EQ(manager->getChunk(chunk->coordinate()), chunk) << "chunk " << chunk->coordinate().column() << ", " << chunk->coordinate().row() << " loaded again";
	}
	EXPECT_EQ(manager->viewChunks().size(), 9U);

	manager->update(at(2304.0F, 256.0F)); // chunk (4, 0): column 1 is three chunks off
	EXPECT_FALSE(manager->heldBy(ChunkCoordinate(Sheet::Main, 1, 0), HoldKind::View));
	EXPECT_TRUE(manager->heldBy(ChunkCoordinate(Sheet::Main, 2, 0), HoldKind::View)) << "two chunks off, in the trail";
	EXPECT_EQ(std::count(manager->viewChunks().begin(), manager->viewChunks().end(), ChunkCoordinate(Sheet::Main, 2, 0)), 0)
		<< "in the trail, not in view";
}

// ============================================================================
// Chunk jobs
// ============================================================================

namespace {

	/// What a RecordingSampler saw, shared with the test that reads it.
	struct SamplerRecord {
		std::mutex					 mutex;
		std::vector<ChunkCoordinate> sampled;
		std::vector<std::thread::id> threads;
		int							 running = 0;
		int							 mostAtOnce = 0;
		std::chrono::milliseconds	 hold{0};
		/// While set, the first sample waits on it, holding its worker, and says so through reachedGate.
		std::shared_future<void> gate;
		std::promise<void>		 reachedGate;
	};

	/// The mock world, recording which chunks are sampled, on which threads, and how many at once.
	class RecordingSampler final : public IWorldSampler {
	  public:
		RecordingSampler(uint64_t seed, std::shared_ptr<SamplerRecord> shared)
			: IWorldSampler(WorldGrid::active()),
			  inner(seed),
			  record(std::move(shared)) {}

		[[nodiscard]] ChunkSampleResult sampleChunk(ChunkCoordinate coord) const override {
			std::shared_future<void> gate;
			{
				const std::lock_guard lock(record->mutex);
				record->sampled.push_back(coord);
				record->threads.push_back(std::this_thread::get_id());
				record->mostAtOnce = std::max(record->mostAtOnce, ++record->running);
				gate = std::exchange(record->gate, {});
			}
			if (gate.valid()) {
				record->reachedGate.set_value();
				gate.wait();
			}
			std::this_thread::sleep_for(record->hold);
			ChunkSampleResult result = inner.sampleChunk(coord);
			const std::lock_guard lock(record->mutex);
			--record->running;
			return result;
		}

		[[nodiscard]] uint64_t getWorldSeed() const override { return inner.getWorldSeed(); }

	  private:
		MockWorldSampler			   inner;
		std::shared_ptr<SamplerRecord> record;
	};

} // namespace

// Sampling and generation run on the manager's workers, never on the thread that asked, and never more at once than
// there are workers.
TEST_F(ChunkManagerTest, ChunkWorkRunsOnBoundedWorkersOffTheCallingThread) {
	constexpr size_t kWorkers = 3;
	auto			 record = std::make_shared<SamplerRecord>();
	record->hold = std::chrono::milliseconds(30);
	manager = std::make_unique<ChunkManager>(std::make_unique<RecordingSampler>(kTestSeed, record), grove::CanopyCover{}, kWorkers);
	manager->setLoadRadius(1);
	manager->update(at(256.0F, 256.0F));
	manager->finishPendingGeneration();

	ASSERT_EQ(record->sampled.size(), 9U);
	EXPECT_EQ(manager->getLoadedChunks().size(), 9U);
	for (const std::thread::id thread : record->threads) {
		EXPECT_NE(thread, std::this_thread::get_id()) << "a chunk was sampled on the thread that asked for it";
	}
	EXPECT_LE(record->mostAtOnce, static_cast<int>(kWorkers));
	EXPECT_GE(record->mostAtOnce, 2) << "the workers ran side by side";
}

// A chunk unloaded before its job starts is never sampled or generated, and one unloaded while its job runs is never
// handed out: the job finishes into a chunk nobody keeps.
TEST_F(ChunkManagerTest, UnloadedChunksJobsNeverRunOrPublish) {
	auto			   record = std::make_shared<SamplerRecord>();
	std::promise<void> release;
	record->gate = release.get_future().share();
	manager = std::make_unique<ChunkManager>(std::make_unique<RecordingSampler>(kTestSeed, record), grove::CanopyCover{}, 1);
	manager->setLoadRadius(1);
	manager->setUnloadRadius(1);
	bool cameraLoads = true;
	manager->setCameraLoads([&cameraLoads](ChunkCoordinate) { return cameraLoads; });
	manager->update(at(256.0F, 256.0F));
	ASSERT_EQ(manager->loadedChunkCount(), 9U);
	record->reachedGate.get_future().wait();

	// The first job holds the one worker; the camera leaves and loads nothing where it goes
	cameraLoads = false;
	manager->update(at(5000.0F, 256.0F));
	EXPECT_EQ(manager->loadedChunkCount(), 0U);
	EXPECT_EQ(manager->jobs().queuedCount(), 0U) << "the eight queued jobs were cancelled";

	// A job queued now runs after anything left in the queue
	release.set_value();
	auto sentinel = manager->jobs().submit<int>(ChunkJobPriority::Hold, [] { return 0; });
	sentinel.wait();
	manager->update(at(5000.0F, 256.0F));

	const std::lock_guard lock(record->mutex);
	EXPECT_EQ(record->sampled.size(), 1U) << "only the job already running when its chunk unloaded was sampled";
	EXPECT_EQ(manager->getLoadedChunks().size(), 0U);
	EXPECT_EQ(manager->getChunk(record->sampled.front()), nullptr) << "the running job's chunk was dropped, not handed out";
}

// A chunk made by jobs is the chunk made on the calling thread from the same sample: tiles, render tiles, and terrain
// rings, to the bit. Its view, built by its own job once the camera arrives long after its ground was generated, is the
// view built on the spot from a chunk just generated: macro and distance field to the bit, at the same version.
TEST_F(ChunkManagerTest, JobMadeChunkMatchesOneMadeInPlace) {
	grove::CanopyCover cover;
	cover.byBiome.fill(0.5F);
	manager = std::make_unique<ChunkManager>(std::make_unique<MockWorldSampler>(kTestSeed), cover);
	manager->setLoadRadius(0);
	manager->setUnloadRadius(0);
	const ChunkCoordinate coord(Sheet::Main, 3, -2);
	const std::vector	  held{coord};
	manager->hold(HoldKind::Building, held);
	manager->update(at(-100000.0, -100000.0));
	manager->finishPendingGeneration();
	ASSERT_NE(manager->getChunk(coord), nullptr);
	EXPECT_EQ(manager->getChunk(coord)->view(), nullptr);
	manager->update(WorldPoint(WorldGrid::active(), coord, glm::dvec2(256.0)));
	manager->finishPendingGeneration();
	const Chunk* fromJob = manager->getChunk(coord);
	ASSERT_NE(fromJob, nullptr);
	ASSERT_NE(fromJob->view(), nullptr);

	const MockWorldSampler sampler(kTestSeed);
	auto inPlace = std::make_unique<Chunk>(coord, sampler.sampleChunk(coord), sampler.getWorldSeed(), WorldGrid::active(), cover);
	inPlace->generate();
	const ChunkView atGeneration = inPlace->buildView();

	EXPECT_EQ(std::memcmp(fromJob->renderData(), inPlace->renderData(), sizeof(TileRenderData) * kRenderTilesSide * kRenderTilesSide), 0);
	const ChunkView& late = *fromJob->view();
	ASSERT_EQ(late.groundMacro.size(), kGroundMacroBytes);
	EXPECT_EQ(late.groundMacro, atGeneration.groundMacro);
	EXPECT_EQ(late.groundVersion, atGeneration.groundVersion);
	const TerrainDistanceField& field = late.distanceField;
	EXPECT_EQ(field.version, atGeneration.distanceField.version);
	EXPECT_EQ(field.version, fromJob->terrainPolygons().version);
	EXPECT_EQ(field.tileMap, atGeneration.distanceField.tileMap);
	EXPECT_EQ(field.nearTexels, atGeneration.distanceField.nearTexels);
	EXPECT_EQ(field.farTexels, atGeneration.distanceField.farTexels);
	EXPECT_EQ(field.shoreProfile, atGeneration.distanceField.shoreProfile);
	EXPECT_EQ(field.channelFrame, atGeneration.distanceField.channelFrame);
	bool tilesMatch = true;
	for (uint16_t y = 0; y < kChunkSize && tilesMatch; ++y) {
		for (uint16_t x = 0; x < kChunkSize && tilesMatch; ++x) {
			tilesMatch = std::memcmp(&fromJob->getTile(x, y), &inPlace->getTile(x, y), sizeof(TileData)) == 0;
		}
	}
	EXPECT_TRUE(tilesMatch);
	ASSERT_EQ(fromJob->terrainPolygons().rings.size(), inPlace->terrainPolygons().rings.size());
	for (size_t i = 0; i < fromJob->terrainPolygons().rings.size(); ++i) {
		EXPECT_EQ(fromJob->terrainPolygons().rings[i].ring, inPlace->terrainPolygons().rings[i].ring);
	}
}

// ============================================================================
// Ready states and chunk changes
// ============================================================================

// A chunk's ground is ready once it is generated and it is placed once marked; each step, a rebuild of its ground, and
// its unloading reach a reader's change list once and in order, and the unloading ends both states.
TEST_F(ChunkManagerTest, ReadyStatesAndTheirChanges) {
	const ChunkCoordinate home(Sheet::Main, 0, 0);
	manager->setLoadRadius(0);
	manager->setUnloadRadius(0);
	const std::shared_ptr<ChunkChanges> reader = manager->subscribe();
	EXPECT_TRUE(reader->take().empty());

	manager->update(at(256.0F, 256.0F));
	EXPECT_FALSE(manager->groundReady(home)) << "still generating";
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{home, ChunkChangeKind::ViewEntered}}));
	manager->finishPendingGeneration();
	EXPECT_TRUE(manager->groundReady(home));
	EXPECT_FALSE(manager->placed(home));
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{home, ChunkChangeKind::GroundReady}}));

	manager->markPlaced(home);
	manager->markPlaced(home);
	manager->markPlaced(ChunkCoordinate(Sheet::Main, 5, 5));
	EXPECT_TRUE(manager->placed(home));
	EXPECT_FALSE(manager->placed(ChunkCoordinate(Sheet::Main, 5, 5))) << "a chunk with no ground is never placed";
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{home, ChunkChangeKind::Placed}}));

	const std::shared_ptr<const Chunk> before = manager->sharedChunk(home);
	const uint32_t					   version = before->terrainPolygons().version;
	const uint32_t					   groundVersion = before->groundVersion();
	manager->rebuildGround(home);
	EXPECT_NE(manager->getChunk(home), before.get()) << "a new chunk, so a job reading the old one reads it whole";
	EXPECT_EQ(before->terrainPolygons().version, version);
	EXPECT_EQ(manager->getChunk(home)->terrainPolygons().version, version + 1);
	EXPECT_EQ(manager->getChunk(home)->groundVersion(), groundVersion + 1);
	EXPECT_FALSE(manager->placed(home)) << "the rebuilt ground's entities are not handed over yet";
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{home, ChunkChangeKind::GroundRebuilt}}));
	manager->finishPendingGeneration();
	ASSERT_NE(manager->getChunk(home)->view(), nullptr) << "in view, so the rebuilt ground's view is built again";
	EXPECT_EQ(manager->getChunk(home)->viewVersion(), groundVersion + 1);
	EXPECT_EQ(manager->getChunk(home)->view()->distanceField.version, version + 1);
	manager->markPlaced(home);
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{home, ChunkChangeKind::Placed}}));

	manager->update(at(5000.0F, 256.0F));
	EXPECT_FALSE(manager->groundReady(home));
	EXPECT_FALSE(manager->placed(home));
	EXPECT_TRUE(manager->placedChunks().empty());
	const ChunkCoordinate arrived = at(5000.0F, 256.0F).chunk();
	EXPECT_EQ(
		reader->take(),
		(std::vector<ChunkChange>{{home, ChunkChangeKind::ViewLeft}, {home, ChunkChangeKind::Unloaded}, {arrived, ChunkChangeKind::ViewEntered}})
	);
}

// Chunks that come ready or unload in one pass are reported in chunk order, not the order the hash map holds them in,
// so every reader (placement, and the launch and bake order that follow from it) sees the same order on every compiler.
TEST_F(ChunkManagerTest, ChangesOfOnePassComeInChunkOrder) {
	const std::shared_ptr<ChunkChanges> reader = manager->subscribe();
	manager->setLoadRadius(4);
	manager->setUnloadRadius(4);
	manager->update(at(256.0F, 256.0F));
	manager->finishPendingGeneration();

	std::vector<ChunkCoordinate> inChunkOrder;
	for (const Chunk* chunk : manager->getLoadedChunks()) {
		inChunkOrder.push_back(chunk->coordinate());
	}
	ASSERT_EQ(inChunkOrder.size(), 81U);
	const auto coordinatesOf = [](const std::vector<ChunkChange>& changes, ChunkChangeKind kind) {
		std::vector<ChunkCoordinate> coordinates;
		for (const ChunkChange& change : changes) {
			if (change.kind == kind) {
				coordinates.push_back(change.coordinate);
			}
		}
		return coordinates;
	};
	EXPECT_EQ(coordinatesOf(reader->take(), ChunkChangeKind::GroundReady), inChunkOrder);

	manager->update(at(50000.0F, 256.0F));
	EXPECT_EQ(coordinatesOf(reader->take(), ChunkChangeKind::Unloaded), inChunkOrder);
}

// A reader that subscribes late starts with the chunks as they stand, ground first, then placed, then in view, each in
// chunk order; a reader that lets its list go is no longer filled, and the others still are.
TEST_F(ChunkManagerTest, NewReaderStartsWithTheChunksAsTheyStand) {
	manager->setLoadRadius(1);
	manager->update(at(256.0F, 256.0F));
	manager->finishPendingGeneration();
	const ChunkCoordinate east(Sheet::Main, 1, 0);
	const ChunkCoordinate south(Sheet::Main, 0, -1);
	manager->markPlaced(east);
	manager->markPlaced(south);

	std::shared_ptr<ChunkChanges> dropped = manager->subscribe();
	const std::shared_ptr<ChunkChanges> reader = manager->subscribe();
	const std::vector<ChunkChange> changes = reader->take();
	ASSERT_EQ(changes.size(), 20U);
	std::vector<ChunkCoordinate> ground;
	for (size_t i = 0; i < 9; ++i) {
		EXPECT_EQ(changes[i].kind, ChunkChangeKind::GroundReady);
		ground.push_back(changes[i].coordinate);
	}
	const std::vector<const Chunk*> loaded = manager->getLoadedChunks();
	ASSERT_EQ(loaded.size(), ground.size());
	for (size_t i = 0; i < loaded.size(); ++i) {
		EXPECT_EQ(ground[i], loaded[i]->coordinate()) << "in the order getLoadedChunks sorts by";
	}
	EXPECT_EQ(changes[9], (ChunkChange{south, ChunkChangeKind::Placed}));
	EXPECT_EQ(changes[10], (ChunkChange{east, ChunkChangeKind::Placed}));
	for (size_t i = 0; i < 9; ++i) {
		EXPECT_EQ(changes[11 + i], (ChunkChange{ground[i], ChunkChangeKind::ViewEntered}));
	}

	dropped.reset();
	manager->markPlaced(ChunkCoordinate(Sheet::Main, 0, 0));
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{ChunkCoordinate(Sheet::Main, 0, 0), ChunkChangeKind::Placed}}));
}

// ============================================================================
// The view: what only drawing reads
// ============================================================================

// A chunk held for the simulation and never in view has no macro and no distance field: they cost nothing in the
// chunk's memory, and generating its ground made neither.
TEST_F(ChunkManagerHoldTest, AHeldChunkNeverInViewHasNoView) {
	manager->hold(HoldKind::Building, origin);
	manager->finishPendingGeneration();
	const Chunk* chunk = manager->getChunk(origin[0]);
	ASSERT_NE(chunk, nullptr);
	EXPECT_EQ(chunk->view(), nullptr);
	EXPECT_EQ(chunk->viewVersion(), 0U);
	const ChunkMemory memory = chunk->memoryBytes();
	EXPECT_EQ(memory.groundMacro, 0U);
	EXPECT_EQ(memory.distanceField, 0U);
	EXPECT_GT(memory.renderTiles, 0U) << "the render tiles stay with the hold: movement and placement read them";
	EXPECT_EQ(manager->viewsBuilt(), 1U) << "only the camera's own chunk";
}

// A chunk's view is built once when it comes into view, kept while the camera's trail holds it however the camera moves
// inside it, and dropped when it leaves the trail, though something else still holds the chunk.
TEST_F(ChunkManagerTest, AViewIsBuiltOnceOnEnteringAndDroppedOnLeavingTheTrail) {
	manager->setLoadRadius(0);
	manager->setUnloadRadius(1);
	const ChunkCoordinate home(Sheet::Main, 0, 0);
	const ChunkCoordinate east(Sheet::Main, 1, 0);
	const std::vector	  held{home};
	manager->hold(HoldKind::Building, held);
	manager->finishPendingGeneration();
	ASSERT_NE(manager->getChunk(home), nullptr);
	EXPECT_EQ(manager->getChunk(home)->view(), nullptr) << "held, not yet in view";
	const std::shared_ptr<ChunkChanges> reader = manager->subscribe();
	(void)reader->take();

	manager->update(at(256.0F, 256.0F));
	EXPECT_EQ(manager->getChunk(home)->view(), nullptr) << "its job is queued, not run on the calling thread";
	manager->finishPendingGeneration();
	ASSERT_NE(manager->getChunk(home)->view(), nullptr);
	EXPECT_EQ(manager->viewsBuilt(), 1U);
	EXPECT_GT(manager->getChunk(home)->memoryBytes().groundMacro, 0U);
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{home, ChunkChangeKind::ViewEntered}}));

	for (int frame = 0; frame < 3; ++frame) {
		manager->update(at(256.0F, 256.0F));
		manager->finishPendingGeneration();
	}
	manager->update(at(768.0F, 256.0F)); // east: home is in the trail
	manager->finishPendingGeneration();
	manager->update(at(256.0F, 256.0F)); // and back
	manager->finishPendingGeneration();
	EXPECT_EQ(manager->viewsBuilt(), 2U) << "home's once and east's once";
	ASSERT_NE(manager->getChunk(home)->view(), nullptr);
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{east, ChunkChangeKind::ViewEntered}, {east, ChunkChangeKind::GroundReady}}));

	manager->update(at(2304.0F, 256.0F)); // chunk (4, 0): home and east are past the trail
	manager->finishPendingGeneration();
	ASSERT_NE(manager->getChunk(home), nullptr) << "the building still holds it";
	EXPECT_EQ(manager->getChunk(home)->view(), nullptr);
	EXPECT_EQ(manager->getChunk(home)->memoryBytes().groundMacro, 0U);
	EXPECT_EQ(manager->getChunk(home)->memoryBytes().distanceField, 0U);
	EXPECT_FALSE(manager->isLoaded(east));
	const ChunkCoordinate far(Sheet::Main, 4, 0);
	EXPECT_EQ(
		reader->take(),
		(std::vector<ChunkChange>{
			{home, ChunkChangeKind::ViewLeft},
			{east, ChunkChangeKind::ViewLeft},
			{east, ChunkChangeKind::Unloaded},
			{far, ChunkChangeKind::ViewEntered},
			{far, ChunkChangeKind::GroundReady}
		})
	);
	EXPECT_EQ(manager->viewsBuilt(), 3U);
}

namespace {

	/// Holds a manager's one worker until opened, so jobs queued meanwhile wait in the queue.
	class WorkerGate {
	  public:
		explicit WorkerGate(ChunkJobs& jobs) {
			std::shared_future<void> opened = open.get_future().share();
			job = jobs.submit<int>(ChunkJobPriority::View, [opened, this]() {
				started.set_value();
				opened.wait();
				return 0;
			});
			started.get_future().wait();
		}
		WorkerGate(const WorkerGate&) = delete;
		WorkerGate& operator=(const WorkerGate&) = delete;
		~WorkerGate() {
			release();
			job.wait();
		}
		void release() {
			if (!released) {
				released = true;
				open.set_value();
			}
		}

	  private:
		std::promise<void> open;
		std::promise<void> started;
		ChunkJob<int>	   job;
		bool			   released = false;
	};

} // namespace

// A view job still queued when its chunk leaves the trail never runs, and the chunk is left with no view.
TEST_F(ChunkManagerTest, AViewJobQueuedWhenItsChunkLeavesTheTrailNeverRuns) {
	manager = std::make_unique<ChunkManager>(std::make_unique<MockWorldSampler>(kTestSeed), grove::CanopyCover{}, 1);
	manager->setLoadRadius(0);
	manager->setUnloadRadius(0);
	const ChunkCoordinate home(Sheet::Main, 0, 0);
	const std::vector	  held{home};
	manager->hold(HoldKind::Building, held);
	manager->update(at(-100000.0, -100000.0));
	manager->finishPendingGeneration();
	const uint64_t builtBefore = manager->viewsBuilt();
	{
		WorkerGate gate(manager->jobs());
		manager->update(at(256.0F, 256.0F));
		EXPECT_EQ(manager->jobs().queuedCount(), 1U) << "home's view job, waiting";
		manager->update(at(-100000.0, -100000.0));
		EXPECT_EQ(manager->jobs().queuedCount(), 1U) << "home's was cancelled; the far chunk's generation waits";
	}
	manager->finishPendingGeneration();
	EXPECT_EQ(manager->getChunk(home)->view(), nullptr);
	EXPECT_EQ(manager->getChunk(home)->memoryBytes().groundMacro, 0U);
	EXPECT_EQ(manager->viewsBuilt(), builtBefore + 1) << "only the far chunk's";
}

// A chunk whose ground is rebuilt while its view job waits gets the view of the rebuilt ground, built once; the old
// job never runs.
TEST_F(ChunkManagerTest, ARebuildWhileTheViewJobWaitsBuildsTheRebuiltGroundsView) {
	manager = std::make_unique<ChunkManager>(std::make_unique<MockWorldSampler>(kTestSeed), grove::CanopyCover{}, 1);
	manager->setLoadRadius(0);
	manager->setUnloadRadius(0);
	const ChunkCoordinate home(Sheet::Main, 0, 0);
	const std::vector	  held{home};
	manager->hold(HoldKind::Building, held);
	manager->update(at(-100000.0, -100000.0));
	manager->finishPendingGeneration();
	const uint64_t builtBefore = manager->viewsBuilt();
	{
		WorkerGate gate(manager->jobs());
		manager->update(at(256.0F, 256.0F));
		manager->rebuildGround(home);
		EXPECT_EQ(manager->jobs().queuedCount(), 1U) << "the old chunk's view job was cancelled, the rebuilt one's queued";
	}
	manager->finishPendingGeneration();
	const Chunk* chunk = manager->getChunk(home);
	ASSERT_NE(chunk->view(), nullptr);
	EXPECT_EQ(chunk->viewVersion(), chunk->groundVersion());
	EXPECT_EQ(chunk->view()->distanceField.version, chunk->terrainPolygons().version);
	EXPECT_EQ(manager->viewsBuilt(), builtBefore + 1);
}

// ============================================================================
// Edge Cases
// ============================================================================

TEST_F(ChunkManagerTest, LoadAtNegativeCoordinates) {
	manager->setLoadRadius(0);
	manager->update(at(-256.0F, -256.0F));

	// The chunk south-west of the sheet's zero, across its seam
	EXPECT_TRUE(manager->isLoaded(WorldGrid::active().neighbor(ChunkCoordinate(Sheet::Main, 0, 0), -1, -1).value()));
}

TEST_F(ChunkManagerTest, MultipleUpdatesIdempotent) {
	manager->setLoadRadius(1);

	manager->update(at(256.0F, 256.0F));
	size_t count1 = manager->loadedChunkCount();

	manager->update(at(256.0F, 256.0F));
	size_t count2 = manager->loadedChunkCount();

	// Same position should not change loaded count
	EXPECT_EQ(count1, count2);
}

TEST_F(ChunkManagerTest, RapidCameraMovement) {
	manager->setLoadRadius(1);
	manager->setUnloadRadius(2);

	// Simulate rapid camera movement
	for (int i = 0; i < 10; i++) {
		float x = static_cast<float>(i * 600);
		manager->update(at(x, 0.0F));
	}

	manager->finishPendingGeneration();
	manager->update(at(6000.0F, 0.0F));

	// Should still have a reasonable number of chunks
	EXPECT_GT(manager->loadedChunkCount(), 0);
	EXPECT_LE(manager->loadedChunkCount(), 25);  // Shouldn't accumulate too many
}

// The camera loads only the chunks its filter allows; a mover loads its own regardless, a chunk
// already loaded stays while the camera holds it, and one the filter turns to allowing loads then.
TEST_F(ChunkManagerTest, CameraLoadsOnlyWhatItsFilterAllows) {
	manager->setLoadRadius(1);
	bool eastAllowed = false;
	manager->setCameraLoads([&eastAllowed](ChunkCoordinate coord) { return coord == ChunkCoordinate(Sheet::Main, 0, 0) || (eastAllowed && coord == ChunkCoordinate(Sheet::Main, 1, 0)); });

	manager->hold(HoldKind::Mover, std::vector{at(-256.0F, 256.0F).chunk()});
	manager->update(at(256.0F, 256.0F));
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 0, 0)));
	EXPECT_TRUE(manager->isLoaded(at(-256.0F, 256.0F).chunk())) << "the mover's own";
	EXPECT_FALSE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 1, 0)));
	EXPECT_EQ(manager->loadedChunkCount(), 2U);

	EXPECT_EQ(manager->viewChunks(), std::vector{ChunkCoordinate(Sheet::Main, 0, 0)}) << "what is in view is what the filter let it take";

	eastAllowed = true;
	manager->update(at(256.0F, 256.0F));
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 1, 0)));
	EXPECT_EQ(manager->loadedChunkCount(), 3U);

	eastAllowed = false;
	manager->update(at(256.0F, 256.0F));
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 1, 0))) << "loaded, so kept while the camera holds it";
}

// ============================================================================
// The camera's view and failed generation
// ============================================================================

namespace {

	/// The mock world, except that sampling `failing` throws its first `failures` times.
	class FailingSampler final : public IWorldSampler {
	  public:
		FailingSampler(uint64_t seed, ChunkCoordinate failing, int failures)
			: IWorldSampler(WorldGrid::active()),
			  inner(seed),
			  failing(failing),
			  failuresLeft(failures) {}

		[[nodiscard]] ChunkSampleResult sampleChunk(ChunkCoordinate coord) const override {
			if (coord == failing) {
				++attempts;
				if (failuresLeft.fetch_sub(1) > 0) {
					throw std::runtime_error("the sampler failed");
				}
			}
			return inner.sampleChunk(coord);
		}

		[[nodiscard]] uint64_t getWorldSeed() const override { return inner.getWorldSeed(); }

		mutable std::atomic<int> attempts{0};

	  private:
		MockWorldSampler		 inner;
		ChunkCoordinate			 failing;
		mutable std::atomic<int> failuresLeft;
	};

	/// A sampler that makes no ground: every generation throws at once.
	class NoGroundSampler final : public IWorldSampler {
	  public:
		NoGroundSampler() : IWorldSampler(WorldGrid::active()) {}
		[[nodiscard]] ChunkSampleResult sampleChunk(ChunkCoordinate /*coord*/) const override { throw std::runtime_error("no ground"); }
		[[nodiscard]] uint64_t getWorldSeed() const override { return 0; }
	};

} // namespace

// At the widest zoom in a 3840 by 2160 window the screen spans far past the camera's 3x3 square: every chunk on it is
// in view, and the square follows the zoom and the window's size, not only the camera's chunk.
TEST_F(ChunkManagerTest, EveryChunkOnAWideScreenIsInView) {
	// Every generation fails at once: only which chunks the View hold has is read here, not their ground.
	manager = std::make_unique<ChunkManager>(std::make_unique<NoGroundSampler>(), grove::CanopyCover{}, 1);
	manager->setLoadRadius(1);
	manager->setUnloadRadius(2);
	WorldCamera camera;
	camera.setCenter(at(256.0, 256.0));
	manager->update(camera.center());
	EXPECT_EQ(manager->viewChunks().size(), 9U) << "no view size: the camera's chunk and one round it";

	constexpr int	kWidth = 3840;
	constexpr int	kHeight = 2160;
	constexpr float kPixelsPerMeter = 8.0F;
	camera.setZoom(kZoomLevels.front());
	const VisibleArea screen = camera.visibleArea(kWidth, kHeight, kPixelsPerMeter);
	manager->update(camera.center(), screen.sizeMeters);
	const std::vector<ChunkCoordinate>& inView = manager->viewChunks();
	const std::vector<ChunkCoordinate>	shown = WorldGrid::active().chunksCovering(screen.low, screen.sizeMeters);
	ASSERT_GT(shown.size(), 9U) << "the screen shows more than the 3x3 square";
	for (const ChunkCoordinate& chunk : shown) {
		EXPECT_NE(std::find(inView.begin(), inView.end(), chunk), inView.end()) << "chunk " << chunk.column() << ", " << chunk.row() << " is on the screen";
	}
}

// A held chunk whose generation throws is tried again after a wait, and made; one that keeps throwing is given up after
// the last attempt and stays held, unloaded.
TEST_F(ChunkManagerTest, AFailedGenerationIsTriedAgain) {
	const ChunkCoordinate				   failing(Sheet::Main, 0, 0);
	const std::array<ChunkCoordinate, 1> one{failing};
	auto								   once = std::make_unique<FailingSampler>(kTestSeed, failing, 1);
	const FailingSampler&				   sampled = *once;
	manager = std::make_unique<ChunkManager>(std::move(once), grove::CanopyCover{}, 1);
	manager->setLoadRadius(0);
	manager->setUnloadRadius(0);
	manager->update(at(-100000.0, -100000.0));
	manager->finishPendingGeneration();

	manager->hold(HoldKind::Mover, one);
	while (manager->isLoaded(failing)) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		manager->update(at(-100000.0, -100000.0));
	}
	EXPECT_EQ(sampled.attempts.load(), 1);
	EXPECT_TRUE(manager->held(failing));
	int frames = 1;
	for (; frames < 1000 && !manager->isLoaded(failing); ++frames) {
		manager->update(at(-100000.0, -100000.0));
	}
	EXPECT_GT(frames, 2) << "it waits some frames before trying again, never a busy loop";
	manager->finishPendingGeneration();
	EXPECT_TRUE(manager->groundReady(failing));
	EXPECT_EQ(sampled.attempts.load(), 2);

	auto				  always = std::make_unique<FailingSampler>(kTestSeed, failing, 1000);
	const FailingSampler& refused = *always;
	manager = std::make_unique<ChunkManager>(std::move(always), grove::CanopyCover{}, 1);
	manager->hold(HoldKind::Mover, one);
	manager->finishPendingGeneration();
	EXPECT_EQ(refused.attempts.load(), 3) << "three attempts, then given up";
	EXPECT_TRUE(manager->held(failing));
	EXPECT_FALSE(manager->isLoaded(failing));
}
