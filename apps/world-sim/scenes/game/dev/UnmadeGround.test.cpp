#include "scenes/game/dev/UnmadeGround.h"

#include <ecs/LandingPoints.test.h>

#include <gtest/gtest.h>

#include <chrono>
#include <string>

namespace {

	constexpr world_sim::Screen kScreen{.width = 1600, .height = 900, .pixelsPerMeter = 8.0F};

} // namespace

// The camera stands on the border of two chunks at a zoom whose view is 100 m wide, so each is some half of the screen.
TEST(UnmadeGround, ShareIsThePartOfTheScreenWhoseChunkWasNotDrawn) {
	const auto along = [](float east) { return ecs::test::pointFromLanding(glm::vec2(east, -100.0F)); };
	float	   inWest = -10.0F;
	float	   inEast = inWest;
	while (along(inEast).chunk() == along(inWest).chunk()) {
		inEast += 20.0F;
		ASSERT_LT(inEast, 2000.0F);
	}
	const world::ChunkCoordinate east = along(inEast).chunk();
	while (inEast - inWest > 0.01F) {
		const float middle = (inWest + inEast) * 0.5F;
		(along(middle).chunk() == east ? inEast : inWest) = middle;
	}
	world::WorldCamera camera;
	camera.setCenter(along(inEast));
	camera.setZoom(2.0F);
	constexpr int kColumns = 320;
	constexpr int kRows = 180;
	int			  ofEast = 0;
	for (int column = 0; column < kColumns; ++column) {
		for (int row = 0; row < kRows; ++row) {
			const float x = (static_cast<float>(column) + 0.5F) * static_cast<float>(kScreen.width) / static_cast<float>(kColumns);
			const float y = (static_cast<float>(row) + 0.5F) * static_cast<float>(kScreen.height) / static_cast<float>(kRows);
			ofEast += camera.screenToWorld(x, y, kScreen.width, kScreen.height, kScreen.pixelsPerMeter).chunk() == east ? 1 : 0;
		}
	}
	const float share = static_cast<float>(ofEast) / static_cast<float>(kColumns * kRows);
	ASSERT_GT(share, 0.2F);
	ASSERT_LT(share, 0.8F);

	EXPECT_FLOAT_EQ(world_sim::unmadeGroundShare(camera, kScreen, [](world::ChunkCoordinate) { return true; }), 0.0F);
	EXPECT_FLOAT_EQ(world_sim::unmadeGroundShare(camera, kScreen, [](world::ChunkCoordinate) { return false; }), 1.0F);
	EXPECT_NEAR(world_sim::unmadeGroundShare(camera, kScreen, [&](world::ChunkCoordinate chunk) { return chunk == east; }), share, 0.01F);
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
