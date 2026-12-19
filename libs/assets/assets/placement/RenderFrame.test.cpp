// The render frame's translation gate (world-coordinates.md sections 7 and 13): the same scene drawn at whole-chunk
// shifts, near the landing and thousands of kilometres out, hands cedar the same floats.

#include "assets/placement/RenderFrame.h"

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

namespace assets {
	namespace {

		constexpr int	kViewportWidth = 1920;
		constexpr int	kViewportHeight = 1080;
		constexpr float kPixelsPerMeter = 16.0F;

		// A point moved by whole chunks: the same place in its chunk.
		world::WorldPoint shifted(world::WorldPoint point, std::int32_t columns, std::int32_t rows) {
			const world::ChunkCoordinate chunk = point.chunk();
			return {world::ChunkCoordinate(world::Sheet::Main, chunk.column() + columns, chunk.row() + rows), point.metersInChunk()};
		}

		struct Shift {
			std::int32_t columns = 0;
			std::int32_t rows = 0;
		};

		// Near the landing, a few chunks over, and about 10,000 km out on each axis and both together.
		constexpr std::array<Shift, 5> kShifts{{{0, 0}, {3, -2}, {19532, 0}, {0, -19532}, {-15000, 11000}}};

	} // namespace

	TEST(RenderFrameTest, TheSameSceneHandsCedarTheSameFloatsAtAnyWholeChunkShift) {
		// A camera part way across a chunk, a colonist and a tree around it (one over the chunk border), and the chunks
		// whose cached data the frame draws.
		const world::WorldPoint						 camera = world::WorldPoint{} + glm::dvec2(130.25, -47.5);
		const std::array<world::WorldPoint, 3>		 things{camera + glm::dvec2(3.125, 1.5), camera + glm::dvec2(-401.0, 22.75), camera + glm::dvec2(0.001, -0.002)};
		const std::array<world::ChunkCoordinate, 3> chunks{camera.chunk(), world::ChunkCoordinate(world::Sheet::Main, -1, 0), world::ChunkCoordinate(world::Sheet::Main, 1, -2)};

		world::WorldCamera nearCamera;
		nearCamera.setCenter(camera);
		nearCamera.setZoom(1.5F);
		const RenderFrame near(nearCamera, kViewportWidth, kViewportHeight, kPixelsPerMeter);

		for (const Shift shift : kShifts) {
			SCOPED_TRACE(testing::Message() << "shift " << shift.columns << ", " << shift.rows << " chunks");
			world::WorldCamera farCamera;
			farCamera.setCenter(shifted(camera, shift.columns, shift.rows));
			farCamera.setZoom(1.5F);
			const RenderFrame far(farCamera, kViewportWidth, kViewportHeight, kPixelsPerMeter);

			EXPECT_EQ(far.cameraPosition(), near.cameraPosition());
			EXPECT_EQ(far.camera(), near.camera());
			const VisibleBounds nearView = near.visible(2.0F);
			const VisibleBounds farView = far.visible(2.0F);
			EXPECT_EQ(farView.minX, nearView.minX);
			EXPECT_EQ(farView.maxX, nearView.maxX);
			EXPECT_EQ(farView.minY, nearView.minY);
			EXPECT_EQ(farView.maxY, nearView.maxY);
			for (const world::WorldPoint& thing : things) {
				const glm::vec2 meters = far.meters(shifted(thing, shift.columns, shift.rows));
				EXPECT_EQ(meters, near.meters(thing));
				EXPECT_EQ(far.toScreen(meters), near.toScreen(near.meters(thing)));
			}
			for (const world::ChunkCoordinate& chunk : chunks) {
				const glm::vec2 origin = far.origin(world::ChunkCoordinate(world::Sheet::Main, chunk.column() + shift.columns, chunk.row() + shift.rows));
				EXPECT_EQ(origin, near.origin(chunk));
				EXPECT_EQ(far.cameraFrom(origin), near.cameraFrom(near.origin(chunk))) << "a chunk's cached data draws with the same camera";
			}
		}
	}

	TEST(RenderFrameTest, TheCameraIsUnderAChunkFromTheAnchor) {
		world::WorldCamera camera;
		camera.setCenter(world::WorldPoint{} + glm::dvec2(9'999'871.5, -4'000'000.25));
		const RenderFrame frame(camera, kViewportWidth, kViewportHeight, kPixelsPerMeter);
		EXPECT_EQ(frame.anchor(), camera.center().chunk());
		EXPECT_GE(frame.cameraPosition().x, 0.0F);
		EXPECT_LT(frame.cameraPosition().x, 512.0F);
		EXPECT_GE(frame.cameraPosition().y, 0.0F);
		EXPECT_LT(frame.cameraPosition().y, 512.0F);
		EXPECT_EQ(frame.cameraPosition(), glm::vec2(frame.meters(camera.center())));
		EXPECT_EQ(frame.origin(frame.anchor()), glm::vec2(0.0F, 0.0F));
		EXPECT_EQ(frame.playOrigin(), frame.origin(world::ChunkCoordinate(world::Sheet::Main, 0, 0))) << "the play frame's zero is chunk (0,0)'s corner";
	}

} // namespace assets
