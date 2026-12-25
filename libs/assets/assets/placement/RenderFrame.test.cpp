// The render frame's gate (world-coordinates.md sections 7 and 13): a scene drawn anywhere on the planet hands cedar small
// floats, and puts everything where it is on the screen, whichever chunk's data it is drawn from.

#include "assets/placement/RenderFrame.h"

#include "world/camera/WorldCamera.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <string>

namespace assets {
	namespace {

		constexpr int	kViewportWidth = 1920;
		constexpr int	kViewportHeight = 1080;
		constexpr float kPixelsPerMeter = 16.0F;

		RenderFrame frameAt(const world::WorldCamera& camera) {
			return RenderFrame(camera, kViewportWidth, kViewportHeight, kPixelsPerMeter);
		}

	} // namespace

	class RenderFrameTest : public ::testing::TestWithParam<world::test::TestPlace> {};
	INSTANTIATE_TEST_SUITE_P(
		Places,
		RenderFrameTest,
		::testing::ValuesIn(world::test::kTestPlaces),
		[](const ::testing::TestParamInfo<world::test::TestPlace>& place) { return std::string(place.param.name); }
	);

	// Things round a camera off its chunk's middle are drawn as far from it, and the same way, as they are on the ground.
	TEST_P(RenderFrameTest, ThingsAreDrawnWhereTheyStandFromTheCamera) {
		const world::WorldPoint middle = world::WorldPoint::fromMiddle(world::test::pointAt(GetParam()).chunk());
		world::WorldCamera		camera;
		camera.setCenter(middle + glm::dvec2(130.25, -47.5));
		camera.setZoom(1.5F);
		const RenderFrame frame = frameAt(camera);

		EXPECT_EQ(frame.anchor(), camera.center().chunk());
		EXPECT_EQ(frame.origin(frame.anchor()), glm::vec2(0.0F, 0.0F));
		EXPECT_LT(glm::length(frame.cameraPosition()), 1000.0F) << "small, wherever the camera is";
		EXPECT_LT(glm::distance(frame.cameraPosition(), frame.meters(camera.center())), 0.001F);

		const cedar::Vec2 center = frame.toScreen(frame.cameraPosition());
		EXPECT_FLOAT_EQ(center.x, 960.0F);
		EXPECT_FLOAT_EQ(center.y, 540.0F);
		for (const glm::dvec2 from : {glm::dvec2(3.125, 1.5), glm::dvec2(-38.0, 21.75), glm::dvec2(0.25, -0.5)}) {
			const glm::vec2 drawn = frame.meters(camera.center() + from) - frame.cameraPosition();
			EXPECT_NEAR(glm::length(drawn), glm::length(from), 0.002);
			EXPECT_LT(glm::distance(drawn, glm::vec2(from)), 0.002F + 1e-3F * static_cast<float>(glm::length(from))) << "north is up at the camera";
		}
	}

	// A place in a chunk is one spot of the frame, drawn through the chunk's own camera or as a place, and the chunk's data
	// never changes for it.
	TEST_P(RenderFrameTest, AChunksOwnDataIsDrawnWhereItsPlacesAre) {
		const world::WorldPoint middle = world::WorldPoint::fromMiddle(world::test::pointAt(GetParam()).chunk());
		for (const glm::dvec2 cameraFrom : {glm::dvec2(0.0), glm::dvec2(130.25, -47.5), glm::dvec2(-90.0, 200.0)}) {
			world::WorldCamera camera;
			camera.setCenter(middle + cameraFrom);
			camera.setZoom(1.5F);
			const RenderFrame frame = frameAt(camera);
			for (const world::ChunkCoordinate chunk : world::test::chunksAround(camera.center().chunk(), 1)) {
				const cedar::Primitives::WorldCamera chunkCamera = frame.cameraOf(chunk);
				for (const glm::vec2 inChunk : {glm::vec2(0.0F), glm::vec2(40.0F, -75.0F), glm::vec2(-20.5F, 90.25F)}) {
					const glm::vec2 drawn = frame.meters(chunk, inChunk);
					EXPECT_LT(glm::distance(drawn, frame.meters(world::WorldPoint::fromMiddle(chunk, inChunk))), 0.002F);
					// The chunk's camera looks at the same spot from as far, turned with the chunk's axes
					const glm::vec2 fromCamera = inChunk - glm::vec2(chunkCamera.position.x, chunkCamera.position.y);
					EXPECT_LT(glm::distance(frame.axesOf(chunk).toView(fromCamera), drawn - frame.cameraPosition()), 0.002F);
				}
			}
		}
	}

} // namespace assets
