#include "scenes/game/dev/ChunkMemoryJson.h"

#include <world/chunk/ChunkManager.h>
#include <world/chunk/MockWorldSampler.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

	constexpr uint64_t kSeed = 12345;

	// The nine chunks round the sheet's zero, generated.
	class ChunkMemoryJsonTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			manager = std::make_unique<world::ChunkManager>(std::make_unique<world::MockWorldSampler>(kSeed));
			manager->setLoadRadius(1);
			manager->update(at(256.0, 256.0));
			manager->finishPendingGeneration();
		}

		world::WorldGrid::Scope				 grid{world::test::earthSheet()};
		const world::test::TestPoints		 at{world::test::origin()};
		std::unique_ptr<world::ChunkManager> manager;
	};

} // namespace

TEST_F(ChunkMemoryJsonTest, ListsEveryLoadedChunk) {
	ASSERT_EQ(manager->loadedChunkCount(), 9U);
	const std::vector<world::ChunkCoordinate> origin{{world::Sheet::Main, 0, 0}};
	manager->hold(world::HoldKind::Mover, origin);
	manager->hold(world::HoldKind::Mover, origin);
	const world_sim::ChunkMemoryReport report = world_sim::chunkMemoryReport({.chunks = manager.get()});
	const std::string				   json = world_sim::chunkMemoryJson(report, {.privateBytes = 1'000'000, .heapBytes = 600'000});
	ASSERT_TRUE(nlohmann::json::accept(json)) << json;
	const auto parsed = nlohmann::json::parse(json);

	std::set<std::string> loaded;
	for (const world::Chunk* chunk : manager->getLoadedChunks()) {
		const world::ChunkCoordinate coordinate = chunk->coordinate();
		loaded.insert("chunk:main," + std::to_string(coordinate.column()) + "," + std::to_string(coordinate.row()));
	}
	std::set<std::string> listed;
	for (const auto& chunk : parsed.at("chunks")) {
		listed.insert(chunk.at("chunk").get<std::string>());
		EXPECT_TRUE(chunk.at("ready").get<bool>());
		EXPECT_FALSE(chunk.at("placed").get<bool>());
		EXPECT_EQ(chunk.at("ground").at("tiles").get<size_t>(), size_t{262'144} * sizeof(world::TileData));
		EXPECT_EQ(chunk.at("cpu").get<size_t>(), chunk.at("ground").at("total").get<size_t>());
		const bool atOrigin = chunk.at("chunk").get<std::string>() == "chunk:main,0,0";
		EXPECT_EQ(chunk.at("holds").at("mover").get<uint32_t>(), atOrigin ? 2U : 0U);
		EXPECT_EQ(chunk.at("holds").at("view").get<uint32_t>(), 1U) << "every chunk is the camera's";
		EXPECT_EQ(chunk.at("holds").at("building").get<uint32_t>(), 0U);
	}
	EXPECT_EQ(parsed.at("chunks").size(), 9U);
	EXPECT_EQ(listed, loaded);
	EXPECT_EQ(parsed.at("totals").at("chunks").get<size_t>(), 9U);
	EXPECT_EQ(parsed.at("totals").at("ready").get<size_t>(), 9U);
	EXPECT_EQ(parsed.at("totals").at("unloadedRecords").get<size_t>(), 0U);
	EXPECT_EQ(parsed.at("totals").at("holds").at("mover").get<uint64_t>(), 2U);
	EXPECT_EQ(parsed.at("totals").at("holds").at("view").get<uint64_t>(), 9U);
	EXPECT_EQ(parsed.at("totals").at("holds").at("site").get<uint64_t>(), 0U);
	EXPECT_EQ(parsed.at("processPrivateBytes").get<uint64_t>(), 1'000'000U);
	EXPECT_EQ(parsed.at("processHeapBytes").get<uint64_t>(), 600'000U);
}

TEST_F(ChunkMemoryJsonTest, CountsAChunkTwoKindsHoldOnceInTheHeldTotal) {
	const std::vector<world::ChunkCoordinate> origin{{world::Sheet::Main, 0, 0}};
	manager->hold(world::HoldKind::Building, origin);
	manager->hold(world::HoldKind::Mover, origin);
	const auto parsed = nlohmann::json::parse(world_sim::chunkMemoryJson(world_sim::chunkMemoryReport({.chunks = manager.get()}), {}));
	size_t	   originCpu = 0;
	size_t	   allCpu = 0;
	for (const auto& chunk : parsed.at("chunks")) {
		allCpu += chunk.at("cpu").get<size_t>();
		if (chunk.at("chunk").get<std::string>() == "chunk:main,0,0") {
			originCpu = chunk.at("cpu").get<size_t>();
		}
	}
	ASSERT_GT(originCpu, 0U);
	const auto& totals = parsed.at("totals");
	EXPECT_EQ(totals.at("held").at("chunks").get<size_t>(), 1U) << "the camera's view holds are not things";
	EXPECT_EQ(totals.at("held").at("cpu").get<size_t>(), originCpu);
	const auto& byKind = totals.at("heldByKind");
	EXPECT_EQ(byKind.at("building").at("chunks").get<size_t>(), 1U);
	EXPECT_EQ(byKind.at("building").at("cpu").get<size_t>(), originCpu);
	EXPECT_EQ(byKind.at("mover").at("chunks").get<size_t>(), 1U);
	EXPECT_EQ(byKind.at("mover").at("cpu").get<size_t>(), originCpu);
	EXPECT_EQ(byKind.at("furniture").at("chunks").get<size_t>(), 0U);
	EXPECT_EQ(byKind.at("view").at("chunks").get<size_t>(), 9U);
	EXPECT_EQ(byKind.at("view").at("cpu").get<size_t>(), allCpu);
	EXPECT_EQ(world_sim::thingHeldChunkCount(*manager), 1U);
}

TEST_F(ChunkMemoryJsonTest, AddsWhatDrawingHoldsAndTotalsIt) {
	const world::ChunkCoordinate drawnChunk{world::Sheet::Main, 0, 0};
	const auto					 report = world_sim::chunkMemoryReport({
						  .chunks = manager.get(),
						  .drawing =
						  [drawnChunk](world::ChunkCoordinate chunk) {
							  world_sim::ChunkDrawMemory memory;
							  if (chunk == drawnChunk) {
								  memory = {.textureGpu = 1000, .bakedGpu = 200, .bakedPending = 30, .groundcover = 4000, .depthStatics = 50, .drawn = true};
							  }
							  return memory;
						  },
	  });
	const auto parsed = nlohmann::json::parse(world_sim::chunkMemoryJson(report, {}));
	size_t	   ground = 0;
	for (const auto& chunk : parsed.at("chunks")) {
		ground += chunk.at("ground").at("total").get<size_t>();
		if (chunk.at("chunk").get<std::string>() == "chunk:main,0,0") {
			EXPECT_TRUE(chunk.at("drawn").get<bool>());
			EXPECT_EQ(chunk.at("gpu").get<size_t>(), 1200U);
			EXPECT_EQ(chunk.at("cpu").get<size_t>(), chunk.at("ground").at("total").get<size_t>() + 4080U);
		} else {
			EXPECT_FALSE(chunk.at("drawn").get<bool>());
		}
	}
	const auto& totals = parsed.at("totals");
	EXPECT_EQ(totals.at("drawn").get<size_t>(), 1U);
	EXPECT_EQ(totals.at("ground").get<size_t>(), ground);
	EXPECT_EQ(totals.at("gpu").get<size_t>(), 1200U);
	EXPECT_EQ(totals.at("drawingCpu").get<size_t>(), 4080U);
	EXPECT_EQ(totals.at("cpu").get<size_t>(), ground + 4080U);
	EXPECT_TRUE(parsed.at("processPrivateBytes").is_null());
	EXPECT_TRUE(parsed.at("processHeapBytes").is_null());
}

#ifdef _WIN32
TEST(ChunkMemoryJson, ReadsTheProcessMemory) {
	const world_sim::ProcessMemory memory = world_sim::processMemory();
	ASSERT_TRUE(memory.privateBytes.has_value());
	ASSERT_TRUE(memory.heapBytes.has_value());
	EXPECT_GT(*memory.heapBytes, 0U);
	EXPECT_GT(*memory.privateBytes, *memory.heapBytes);
}
#endif
