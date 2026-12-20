#include "ChunkManager.h"
#include "MockWorldSampler.h"

#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <gtest/gtest.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <future>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

using namespace world;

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

TEST_F(ChunkManagerTest, AnchorRangesFollowTheAnchorsOwnRange) {
	EXPECT_EQ(ChunkManager::anchorLoadRange(46.0F), 128.0F);
	EXPECT_EQ(ChunkManager::anchorKeepRange(46.0F), 256.0F);
	EXPECT_EQ(ChunkManager::anchorLoadRange(300.0F), 300.0F);
	EXPECT_EQ(ChunkManager::anchorKeepRange(300.0F), 600.0F);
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

// Astride the seam meridian the camera's ring, an anchor's chunks, and the visible chunks all take the column the
// grid wraps to: the last column west of the seam, never a column below zero.
TEST_F(ChunkManagerTest, ChunksAstrideTheSeamTakeTheWrappedColumn) {
	const WorldGrid::Scope smallSheet{test::smallWrappingSheet()};
	const int32_t		   lastColumn = test::kSmallSheetColumns - 1;
	manager->setLoadRadius(0);
	manager->setUnloadRadius(0);
	const std::vector<ChunkAnchor> mover{{at(10.0, 256.0), 46.0F}};
	manager->update(at(-100.0, 256.0), mover);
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

// A camera ring and an anchor's span that run past the sheet's last row load nothing there: the grid names no chunk
// past the edge.
TEST_F(ChunkManagerTest, NothingLoadsPastTheLastRow) {
	const WorldGrid::Scope smallSheet{test::smallWrappingSheet()};
	const int32_t		   lastRow = test::kSmallSheetRows - 1;
	const double		   lastRowMiddle = lastRow * 512.0 + 256.0;
	manager->setLoadRadius(1);
	manager->setUnloadRadius(1);
	const std::vector<ChunkAnchor> mover{{at(256.0, lastRowMiddle + 250.0), 46.0F}};
	manager->update(at(256.0, lastRowMiddle), mover);
	manager->finishPendingGeneration();
	EXPECT_EQ(manager->centerChunk(), ChunkCoordinate(Sheet::Main, 0, lastRow));
	EXPECT_EQ(manager->loadedChunkCount(), 6U) << "three columns of the last two rows";
	for (const Chunk* chunk : manager->getLoadedChunks()) {
		EXPECT_LE(chunk->coordinate().row(), lastRow);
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
// Simulation Anchor Tests
// ============================================================================
//
// The camera sits far away with load radius 0, so it holds exactly one chunk of its
// own and every other loaded chunk is the anchors' doing. Anchors are colonists
// (R = 30 m sight + 16 m buffer) unless a test says otherwise.

class ChunkManagerAnchorTest : public ChunkManagerTest {
  protected:
	void SetUp() override {
		ChunkManagerTest::SetUp();
		manager->setLoadRadius(0);
		manager->setUnloadRadius(0);
	}

	void update(std::initializer_list<WorldPoint> anchors, float rangeMeters = kColonistRange) {
		std::vector<ChunkAnchor> list;
		for (const WorldPoint& anchor : anchors) {
			list.push_back({anchor, rangeMeters});
		}
		manager->update(farCamera(), list);
	}

	[[nodiscard]] bool loaded(int32_t x, int32_t y) const {
		return manager->isLoaded(ChunkCoordinate(Sheet::Main, x, y));
	}

	[[nodiscard]] size_t anchorChunkCount() const { return manager->loadedChunkCount() - 1; }

	[[nodiscard]] WorldPoint farCamera() const { return at(-100000.0, -100000.0); }

	static constexpr float kColonistRange = 46.0F;
};

TEST_F(ChunkManagerTest, AnchoredChunkSurvivesCameraLeaving) {
	manager->setLoadRadius(1);
	manager->setUnloadRadius(2);
	const std::vector<ChunkAnchor> colony{{at(256.0F, 256.0F), 46.0F}};

	manager->update(at(256.0F, 256.0F), colony);
	manager->finishPendingGeneration();

	// Pan far away: the camera's ring unloads, the colony's chunk stays
	manager->update(at(5000.0F, 5000.0F), colony);
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 0, 0)));
	EXPECT_FALSE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 1, 0)));
	EXPECT_FALSE(manager->isLoaded(ChunkCoordinate(Sheet::Main, -1, -1)));
	EXPECT_EQ(manager->centerChunk(), ChunkCoordinate(Sheet::Main, 9, 9));
}

TEST_F(ChunkManagerAnchorTest, ChunkLoadsOnlyWithinLoadRange) {
	// 129 m short of the (0,0)/(1,0) border: out of the 128 m load range
	update({at(383.0F, 256.0F)});
	EXPECT_TRUE(loaded(0, 0));
	EXPECT_FALSE(loaded(1, 0));
	EXPECT_EQ(anchorChunkCount(), 1U);

	// 127 m short: in range
	update({at(385.0F, 256.0F)});
	EXPECT_TRUE(loaded(1, 0));
	EXPECT_EQ(anchorChunkCount(), 2U);
}

// A mover that sees farther than a colonist (R = 250 m) loads out to R and keeps out to 2R.
TEST_F(ChunkManagerAnchorTest, LongSightedMoverHoldsChunksOutToItsRange) {
	constexpr float kRange = 250.0F;
	// 212 m short of the (0,0)/(1,0) border: past a colonist's 128 m, inside R
	update({at(300.0F, 256.0F)}, kColonistRange);
	EXPECT_FALSE(loaded(1, 0));
	update({at(300.0F, 256.0F)}, kRange);
	EXPECT_TRUE(loaded(1, 0));
	EXPECT_FALSE(loaded(-1, 0)) << "300 m from the west border is outside R";
	EXPECT_EQ(anchorChunkCount(), 2U);
	manager->finishPendingGeneration();
	const Chunk* east = manager->getChunk(ChunkCoordinate(Sheet::Main, 1, 0));

	// 412 m from the border: a colonist would drop it (keep 256 m), this mover keeps it (2R = 500 m)
	update({at(100.0F, 256.0F)}, kRange);
	manager->finishPendingGeneration();
	EXPECT_EQ(manager->getChunk(ChunkCoordinate(Sheet::Main, 1, 0)), east);
	update({at(100.0F, 256.0F)}, kColonistRange);
	EXPECT_FALSE(loaded(1, 0));

	// 507 m: past 2R
	update({at(300.0F, 256.0F)}, kRange);
	manager->finishPendingGeneration();
	update({at(5.0F, 256.0F)}, kRange);
	EXPECT_FALSE(loaded(1, 0));
}

TEST_F(ChunkManagerAnchorTest, PacingAcrossLoadBoundaryDoesNotThrash) {
	update({at(385.0F, 256.0F)});
	manager->finishPendingGeneration();
	ASSERT_TRUE(loaded(1, 0));
	const Chunk* east = manager->getChunk(ChunkCoordinate(Sheet::Main, 1, 0));

	// Back and forth across the load boundary, and out to the edge of the keep range:
	// the chunk loaded once and is held throughout
	for (const float x : {383.0F, 385.0F, 383.0F, 300.0F, 257.0F, 385.0F, 257.0F}) {
		update({at(x, 256.0F)});
		EXPECT_EQ(manager->getChunk(ChunkCoordinate(Sheet::Main, 1, 0)), east) << "anchor at x=" << x;
	}

	// 256 m from the border is outside the keep range
	update({at(256.0F, 256.0F)});
	EXPECT_FALSE(loaded(1, 0));
	EXPECT_TRUE(loaded(0, 0));
}

TEST_F(ChunkManagerAnchorTest, AnchorNearCornerHoldsFourChunks) {
	update({at(500.0F, 500.0F)});
	manager->finishPendingGeneration();
	EXPECT_TRUE(loaded(0, 0));
	EXPECT_TRUE(loaded(1, 0));
	EXPECT_TRUE(loaded(0, 1));
	EXPECT_TRUE(loaded(1, 1));
	EXPECT_EQ(anchorChunkCount(), 4U);

	// Halfway between the corner and the chunk center: all four are still kept
	update({at(378.0F, 378.0F)});
	EXPECT_EQ(anchorChunkCount(), 4U);
}

TEST_F(ChunkManagerAnchorTest, RemovingAnchorLetsChunkUnload) {
	update({at(256.0F, 256.0F)});
	manager->finishPendingGeneration();
	ASSERT_TRUE(loaded(0, 0));

	update({});
	EXPECT_FALSE(loaded(0, 0));
	EXPECT_EQ(anchorChunkCount(), 0U);
}

TEST_F(ChunkManagerAnchorTest, ManyAnchorsInOneChunkCostOneChunk) {
	// 1000 anchors spread over the middle of chunk (0,0), each over 128 m from every border
	std::vector<ChunkAnchor> crowd;
	for (int i = 0; i < 1000; ++i) {
		crowd.push_back({at(200.0F + static_cast<float>(i % 40) * 2.8F, 200.0F + static_cast<float>(i / 40) * 4.4F), kColonistRange});
	}
	manager->update(farCamera(), crowd);
	EXPECT_TRUE(loaded(0, 0));
	EXPECT_EQ(anchorChunkCount(), 1U);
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

// A chunk made by a job is the chunk made on the calling thread from the same sample: tiles, render tiles, ground
// macro, and terrain rings, to the bit.
TEST_F(ChunkManagerTest, JobMadeChunkMatchesOneMadeInPlace) {
	grove::CanopyCover cover;
	cover.byBiome.fill(0.5F);
	manager = std::make_unique<ChunkManager>(std::make_unique<MockWorldSampler>(kTestSeed), cover);
	manager->setLoadRadius(0);
	const ChunkCoordinate coord(Sheet::Main, 3, -2);
	manager->update(WorldPoint(WorldGrid::active(), coord, glm::dvec2(256.0)));
	manager->finishPendingGeneration();
	const Chunk* fromJob = manager->getChunk(coord);
	ASSERT_NE(fromJob, nullptr);

	const MockWorldSampler sampler(kTestSeed);
	auto inPlace = std::make_unique<Chunk>(coord, sampler.sampleChunk(coord), sampler.getWorldSeed(), WorldGrid::active(), cover);
	inPlace->generate();

	EXPECT_EQ(std::memcmp(fromJob->renderData(), inPlace->renderData(), sizeof(TileRenderData) * kRenderTilesSide * kRenderTilesSide), 0);
	EXPECT_EQ(std::memcmp(fromJob->groundMacro(), inPlace->groundMacro(), kGroundMacroBytes), 0);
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
	EXPECT_TRUE(reader->take().empty());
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
	const uint32_t					   renderVersion = before->renderDataVersion();
	manager->rebuildGround(home);
	EXPECT_NE(manager->getChunk(home), before.get()) << "a new chunk, so a job reading the old one reads it whole";
	EXPECT_EQ(before->terrainPolygons().version, version);
	EXPECT_EQ(manager->getChunk(home)->terrainPolygons().version, version + 1);
	EXPECT_EQ(manager->getChunk(home)->renderDataVersion(), renderVersion + 1);
	EXPECT_FALSE(manager->placed(home)) << "the rebuilt ground's entities are not handed over yet";
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{home, ChunkChangeKind::GroundRebuilt}}));
	manager->markPlaced(home);
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{home, ChunkChangeKind::Placed}}));

	manager->update(at(5000.0F, 256.0F));
	EXPECT_FALSE(manager->groundReady(home));
	EXPECT_FALSE(manager->placed(home));
	EXPECT_TRUE(manager->placedChunks().empty());
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{home, ChunkChangeKind::Unloaded}}));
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

// A reader that subscribes late starts with the chunks as they stand, ground first and then placed, each in chunk order;
// a reader that lets its list go is no longer filled, and the others still are.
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
	ASSERT_EQ(changes.size(), 11U);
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

	dropped.reset();
	manager->markPlaced(ChunkCoordinate(Sheet::Main, 0, 0));
	EXPECT_EQ(reader->take(), (std::vector<ChunkChange>{{ChunkCoordinate(Sheet::Main, 0, 0), ChunkChangeKind::Placed}}));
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

// The camera loads only the chunks its filter allows; an anchor loads its own regardless, a chunk
// already loaded stays while the camera holds it, and one the filter turns to allowing loads then.
TEST_F(ChunkManagerTest, CameraLoadsOnlyWhatItsFilterAllows) {
	manager->setLoadRadius(1);
	bool eastAllowed = false;
	manager->setCameraLoads([&eastAllowed](ChunkCoordinate coord) { return coord == ChunkCoordinate(Sheet::Main, 0, 0) || (eastAllowed && coord == ChunkCoordinate(Sheet::Main, 1, 0)); });

	const std::vector<ChunkAnchor> mover{{at(-256.0F, 256.0F), 46.0F}};
	manager->update(at(256.0F, 256.0F), mover);
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 0, 0)));
	EXPECT_TRUE(manager->isLoaded(at(-256.0F, 256.0F).chunk())) << "the mover's own";
	EXPECT_FALSE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 1, 0)));
	EXPECT_EQ(manager->loadedChunkCount(), 2U);

	eastAllowed = true;
	manager->update(at(256.0F, 256.0F), mover);
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 1, 0)));
	EXPECT_EQ(manager->loadedChunkCount(), 3U);

	eastAllowed = false;
	manager->update(at(256.0F, 256.0F), mover);
	EXPECT_TRUE(manager->isLoaded(ChunkCoordinate(Sheet::Main, 1, 0))) << "loaded, so kept while the camera holds it";
}
