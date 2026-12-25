#include "scenes/game/dev/ChunkMemoryJson.h"

#include "scenes/game/dev/DevCoordinate.h"

#include <ecs/LandingPoints.test.h>
#include <world/globe/MadeUpGround.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <set>
#include <string>
#include <vector>

namespace {

	using world::globe::GroundScope;

	// The camera's view holds the chunks 300 m round the middle of one, all made.
	class ChunkMemoryJsonTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			made.stand(world::test::origin().place(), 300.0, world::HoldKind::View);
			ASSERT_GE(viewed(), 5U);
		}
		// Holds the chunk in the middle alone.
		void hold(world::HoldKind kind) { made.stand(world::test::origin().place(), 1.0, kind); }
		size_t viewed() { return keeper.names(GroundScope::All).size(); }

		world::globe::test_support::MadeUpGround made{world::WorldGrid::active().planet()};
		world::globe::GroundKeeper&				 keeper = made.keeper();
		const world::ChunkCoordinate			 middle = world::test::chunkAt(0, 0);
		const std::string						 middleText = world_sim::devChunkText(middle);
	};

} // namespace

TEST_F(ChunkMemoryJsonTest, ListsEveryLoadedChunk) {
	hold(world::HoldKind::Mover);
	hold(world::HoldKind::Mover);
	ASSERT_TRUE(keeper.markPlaced(middle, keeper.version(middle)));
	const world_sim::ChunkMemoryReport report = world_sim::chunkMemoryReport({.ground = &keeper});
	const std::string				   json = world_sim::chunkMemoryJson(report, {.privateBytes = 1'000'000, .heapBytes = 600'000});
	ASSERT_TRUE(nlohmann::json::accept(json)) << json;
	const auto parsed = nlohmann::json::parse(json);

	std::set<std::string> loaded;
	for (const world::ChunkCoordinate chunk : keeper.names(GroundScope::All)) {
		loaded.insert(world_sim::devChunkText(chunk));
	}
	std::set<std::string> listed;
	for (const auto& chunk : parsed.at("chunks")) {
		listed.insert(chunk.at("chunk").get<std::string>());
		const bool isMiddle = chunk.at("chunk").get<std::string>() == middleText;
		EXPECT_EQ(chunk.at("placed").get<bool>(), isMiddle);
		EXPECT_EQ(chunk.at("biome").get<std::string>(), world::biomeToString(world::Biome::TemperateGrassland));
		EXPECT_GT(chunk.at("ground").get<size_t>(), 0U);
		EXPECT_EQ(chunk.at("cpu").get<size_t>(), chunk.at("ground").get<size_t>());
		EXPECT_EQ(chunk.at("holds").at("mover").get<bool>(), isMiddle);
		EXPECT_TRUE(chunk.at("holds").at("view").get<bool>()) << "every chunk is the camera's";
		EXPECT_FALSE(chunk.at("holds").at("building").get<bool>());
	}
	EXPECT_EQ(parsed.at("chunks").size(), viewed());
	EXPECT_EQ(listed, loaded);
	EXPECT_EQ(parsed.at("totals").at("chunks").get<size_t>(), viewed());
	EXPECT_EQ(parsed.at("totals").at("placed").get<size_t>(), 1U);
	EXPECT_EQ(parsed.at("totals").at("unloadedRecords").get<size_t>(), 0U);
	EXPECT_EQ(parsed.at("totals").at("heldByKind").at("mover").at("chunks").get<uint64_t>(), 1U);
	EXPECT_EQ(parsed.at("totals").at("heldByKind").at("view").at("chunks").get<uint64_t>(), viewed());
	EXPECT_EQ(parsed.at("totals").at("heldByKind").at("site").at("chunks").get<uint64_t>(), 0U);
	EXPECT_EQ(parsed.at("processPrivateBytes").get<uint64_t>(), 1'000'000U);
	EXPECT_EQ(parsed.at("processHeapBytes").get<uint64_t>(), 600'000U);
}

TEST_F(ChunkMemoryJsonTest, CountsAChunkTwoKindsHoldOnceInTheHeldTotal) {
	hold(world::HoldKind::Building);
	hold(world::HoldKind::Mover);
	const auto parsed = nlohmann::json::parse(world_sim::chunkMemoryJson(world_sim::chunkMemoryReport({.ground = &keeper}), {}));
	size_t	   originCpu = 0;
	size_t	   allCpu = 0;
	for (const auto& chunk : parsed.at("chunks")) {
		allCpu += chunk.at("cpu").get<size_t>();
		if (chunk.at("chunk").get<std::string>() == middleText) {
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
	EXPECT_EQ(byKind.at("view").at("chunks").get<size_t>(), viewed());
	EXPECT_EQ(byKind.at("view").at("cpu").get<size_t>(), allCpu);
	EXPECT_EQ(world_sim::thingHeldChunkCount(keeper), 1U);
}

TEST_F(ChunkMemoryJsonTest, AddsWhatDrawingHoldsAndTotalsIt) {
	const auto report = world_sim::chunkMemoryReport({
						  .ground = &keeper,
						  .drawing =
						  [this](world::ChunkCoordinate chunk) {
							  world_sim::ChunkDrawMemory memory;
							  if (chunk == middle) {
								  memory = {.textureGpu = 1000, .bakedGpu = 200, .bakedPending = 30, .groundcover = 4000, .depthStatics = 50, .drawn = true};
							  }
							  return memory;
						  },
	  });
	const auto parsed = nlohmann::json::parse(world_sim::chunkMemoryJson(report, {}));
	size_t	   ground = 0;
	for (const auto& chunk : parsed.at("chunks")) {
		ground += chunk.at("ground").get<size_t>();
		if (chunk.at("chunk").get<std::string>() == middleText) {
			EXPECT_TRUE(chunk.at("drawn").get<bool>());
			EXPECT_EQ(chunk.at("gpu").get<size_t>(), 1200U);
			EXPECT_EQ(chunk.at("cpu").get<size_t>(), chunk.at("ground").get<size_t>() + 4080U);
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
