// The tile pass's translation gate (world-coordinates.md sections 7 and 13): the same view at whole-chunk shifts, near
// the landing and thousands of kilometres out, picks the same chunks around the camera and hands each the same draw: its
// origin, the camera, and its scissor box.

#include "world/rendering/ChunkRenderer.h"

#include <assets/placement/DrawBound.h>
#include <assets/placement/RenderFrame.h>
#include <world/camera/WorldCamera.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace {

	constexpr int	kViewportWidth = 1920;
	constexpr int	kViewportHeight = 1080;
	constexpr float kPixelsPerMeter = 8.0F;

	struct Picked {
		world::ChunkCoordinate				 chunk;
		std::optional<worldview::ChunkDraw> draw;
	};

	// What the frame at `camera` moved by whole chunks draws, each chunk counted back by the same shift.
	std::vector<Picked> drawnAt(world::WorldPoint camera, float zoom, int framebufferScale, std::int32_t columns, std::int32_t rows) {
		world::WorldCamera view;
		view.setCenter(world::WorldPoint(world::ChunkCoordinate(world::Sheet::Main, camera.chunk().column() + columns, camera.chunk().row() + rows), camera.metersInChunk()));
		view.setZoom(zoom);
		const assets::RenderFrame frame(view, kViewportWidth, kViewportHeight, kPixelsPerMeter);
		const assets::DrawBound	  bound = assets::DrawBound::everywhere();
		std::vector<Picked>		  picked;
		for (const world::ChunkCoordinate chunk : worldview::chunksInView(frame)) {
			picked.push_back(
				{world::ChunkCoordinate(world::Sheet::Main, chunk.column() - columns, chunk.row() - rows),
				 worldview::chunkDraw(frame, chunk, bound, kViewportWidth * framebufferScale, kViewportHeight * framebufferScale)}
			);
		}
		return picked;
	}

} // namespace

TEST(ChunkRendererTest, TheSameViewDrawsTheSameChunksAtAnyWholeChunkShift) {
	// At zoom 3 the view is 80 m by 45 m about the camera: its right edge is 0.4 m into chunk (1, 0) and its bottom edge
	// 0.3 m into chunk (0, 1), so two chunks show a sliver under a metre wide. Further out the view takes more chunks.
	const world::WorldPoint camera = world::WorldPoint{} + glm::dvec2(472.4, 489.8);
	for (const float zoom : {0.25F, 1.0F, 3.0F}) {
		for (const int framebufferScale : {1, 2}) {
			SCOPED_TRACE(testing::Message() << "zoom " << zoom << ", framebuffer x" << framebufferScale);
			const std::vector<Picked> near = drawnAt(camera, zoom, framebufferScale, 0, 0);
			ASSERT_GE(near.size(), 4U);
			for (const auto [columns, rows] : std::array<std::pair<std::int32_t, std::int32_t>, 4>{{{5, -2}, {19532, 0}, {0, -19532}, {-15000, 11000}}}) {
				SCOPED_TRACE(testing::Message() << "shift " << columns << ", " << rows << " chunks");
				const std::vector<Picked> far = drawnAt(camera, zoom, framebufferScale, columns, rows);
				ASSERT_EQ(far.size(), near.size());
				for (size_t index = 0; index < near.size(); ++index) {
					EXPECT_EQ(far[index].chunk, near[index].chunk);
					ASSERT_EQ(far[index].draw.has_value(), near[index].draw.has_value());
					if (!near[index].draw.has_value()) {
						continue;
					}
					const worldview::ChunkDraw& farDraw = *far[index].draw;
					const worldview::ChunkDraw& nearDraw = *near[index].draw;
					EXPECT_EQ(farDraw.origin, nearDraw.origin);
					EXPECT_EQ(farDraw.cameraPosition, nearDraw.cameraPosition);
					EXPECT_EQ(farDraw.scissor, nearDraw.scissor);
					EXPECT_EQ(farDraw.shown.minX, nearDraw.shown.minX);
					EXPECT_EQ(farDraw.shown.maxX, nearDraw.shown.maxX);
					EXPECT_EQ(farDraw.shown.minY, nearDraw.shown.minY);
					EXPECT_EQ(farDraw.shown.maxY, nearDraw.shown.maxY);
				}
			}
		}
	}
	// The slivers draw: the chunks past the right and bottom edges each have a box under a metre deep.
	const std::vector<Picked> close = drawnAt(camera, 3.0F, 1, 0, 0);
	const auto				  sliver = [&](world::ChunkCoordinate chunk) {
		 for (const Picked& picked : close) {
			 if (picked.chunk == chunk) {
				 return picked.draw;
			 }
		 }
		 return std::optional<worldview::ChunkDraw>{};
	};
	ASSERT_TRUE(sliver(world::ChunkCoordinate(world::Sheet::Main, 1, 0)).has_value());
	EXPECT_LT(sliver(world::ChunkCoordinate(world::Sheet::Main, 1, 0))->shown.maxX - sliver(world::ChunkCoordinate(world::Sheet::Main, 1, 0))->shown.minX, 1.0F);
	ASSERT_TRUE(sliver(world::ChunkCoordinate(world::Sheet::Main, 0, 1)).has_value());
	EXPECT_LT(sliver(world::ChunkCoordinate(world::Sheet::Main, 0, 1))->shown.maxY - sliver(world::ChunkCoordinate(world::Sheet::Main, 0, 1))->shown.minY, 1.0F);
}

TEST(ChunkRendererTest, AViewAstrideTheSeamPicksTheChunksEitherSide) {
	// The view's columns run west to east from the last column round to the first, and the last draws a chunk west of
	// the camera's.
	const world::WorldGrid::Scope grid{world::test::smallWrappingSheet()};
	world::WorldCamera			  view;
	view.setCenter(world::WorldPoint{} + glm::dvec2(10.0, 200.0));
	view.setZoom(1.0F);
	const assets::RenderFrame frame(view, kViewportWidth, kViewportHeight, kPixelsPerMeter);
	const std::int32_t		  last = world::WorldGrid::active().columnsAround() - 1;
	const std::vector<world::ChunkCoordinate> expected{{world::Sheet::Main, last, 0}, {world::Sheet::Main, 0, 0}};
	EXPECT_EQ(worldview::chunksInView(frame), expected);
	EXPECT_EQ(frame.origin(expected.front()), glm::vec2(-world::kChunkWorldSize, 0.0F));
}
