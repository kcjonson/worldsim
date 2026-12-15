// The tile pass's translation gate (world-coordinates.md sections 7 and 13): the same view at whole-chunk shifts, near
// the landing and thousands of kilometres out, picks the same chunks around the camera and hands each the same origin.

#include "world/rendering/ChunkRenderer.h"

#include <assets/placement/RenderFrame.h>
#include <world/camera/WorldCamera.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <vector>

namespace {

	struct Picked {
		world::ChunkCoordinate chunk;
		glm::vec2			   origin{0.0F, 0.0F};
	};

	// What the frame at `camera` moved by whole chunks picks, each chunk counted back by the same shift.
	std::vector<Picked> pickedAt(world::WorldPoint camera, float zoom, std::int32_t columns, std::int32_t rows) {
		world::WorldCamera view;
		view.setCenter(world::WorldPoint(world::ChunkCoordinate(camera.chunk().x + columns, camera.chunk().y + rows), camera.metersInChunk()));
		view.setZoom(zoom);
		const assets::RenderFrame frame(view, 1920, 1080, 8.0F);
		std::vector<Picked>		  picked;
		for (const world::ChunkCoordinate chunk : worldview::chunksInView(frame)) {
			picked.push_back({world::ChunkCoordinate(chunk.x - columns, chunk.y - rows), frame.origin(chunk)});
		}
		return picked;
	}

} // namespace

TEST(ChunkRendererTest, TheSameViewPicksTheSameChunksAndOriginsAtAnyWholeChunkShift) {
	// A camera near a chunk corner, so the view takes four chunks at the closer zoom and more zoomed out.
	const world::WorldPoint camera = world::WorldPoint{} + glm::dvec2(-3.5, 509.25);
	for (const float zoom : {0.25F, 1.0F, 3.0F}) {
		const std::vector<Picked> near = pickedAt(camera, zoom, 0, 0);
		ASSERT_GE(near.size(), 4U) << "zoom " << zoom;
		for (const auto [columns, rows] : std::array<std::pair<std::int32_t, std::int32_t>, 4>{{{5, -2}, {19532, 0}, {0, -19532}, {-15000, 11000}}}) {
			const std::vector<Picked> far = pickedAt(camera, zoom, columns, rows);
			ASSERT_EQ(far.size(), near.size()) << "zoom " << zoom << ", shift " << columns << ", " << rows;
			for (size_t index = 0; index < near.size(); ++index) {
				EXPECT_EQ(far[index].chunk, near[index].chunk);
				EXPECT_EQ(far[index].origin, near[index].origin);
			}
		}
	}
}
