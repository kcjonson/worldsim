#include "scenes/game/dev/UnmadeGround.h"

#include <ecs/LandingPoints.test.h>

#include <gtest/gtest.h>

#include <chrono>
#include <string>

namespace {

	constexpr world_sim::Screen kScreen{.width = 1600, .height = 900, .pixelsPerMeter = 8.0F};

} // namespace

// The camera stands on a chunk's western side at a zoom whose view is 100 m wide, so half the screen is the next chunk.
TEST(UnmadeGround, ShareIsThePartOfTheScreenWhoseChunkWasNotDrawn) {
	world::WorldCamera camera;
	camera.setCenter(ecs::test::pointFromLanding(glm::vec2(0.0F, 100.0F)));
	camera.setZoom(2.0F);
	const world::ChunkCoordinate east = ecs::test::pointFromLanding(glm::vec2(10.0F, 100.0F)).chunk();
	ASSERT_NE(east, ecs::test::pointFromLanding(glm::vec2(-10.0F, 100.0F)).chunk());

	EXPECT_FLOAT_EQ(world_sim::unmadeGroundShare(camera, kScreen, [](world::ChunkCoordinate) { return true; }), 0.0F);
	EXPECT_FLOAT_EQ(world_sim::unmadeGroundShare(camera, kScreen, [](world::ChunkCoordinate) { return false; }), 1.0F);
	EXPECT_NEAR(world_sim::unmadeGroundShare(camera, kScreen, [&](world::ChunkCoordinate chunk) { return chunk == east; }), 0.5F, 0.01F);
}

TEST(UnmadeGround, ARecordingHoldsEachFrameAfterItsFirstUntilStopped) {
	world_sim::UnmadeGroundRecording recording;
	std::string						 error;
	EXPECT_FALSE(recording.control({{"op", "stop"}}, error).has_value()) << "nothing to stop";
	EXPECT_FALSE(recording.control({}, error).has_value());
	ASSERT_TRUE(recording.control({{"op", "start"}}, error).has_value());

	const std::chrono::steady_clock::time_point begin{};
	recording.add(0.75F, begin);
	recording.add(0.25F, begin + std::chrono::milliseconds(10));
	recording.add(0.0F, begin + std::chrono::milliseconds(18));
	EXPECT_EQ(recording.control({{"op", "stop"}}, error), R"({"frames":[[10.000,0.25000],[8.000,0.00000]]})");
	EXPECT_FALSE(recording.running());
}
