// The tile pass's translation gate (world-coordinates.md sections 7 and 13): the same view at whole-chunk shifts, near
// the landing and thousands of kilometres out, hands each chunk the camera's View hold has in view
// (ChunkManager::viewChunks, what the renderer draws) the same draw: its origin, the camera, and its scissor box, or none.
// And a chunk in view is drawn only once its view has arrived.

#include "world/rendering/ChunkRenderer.h"

#include <assets/placement/DrawBound.h>
#include <assets/placement/RenderFrame.h>
#include <world/camera/WorldCamera.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/IWorldSampler.h>
#include <world/chunk/MockWorldSampler.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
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

	// A sampler that makes no ground: which chunks the View hold has is all these tests read, so each generation fails
	// at once rather than building 262k tiles.
	class NoGroundSampler final : public world::IWorldSampler {
	  public:
		NoGroundSampler() : IWorldSampler(world::WorldGrid::active()) {}
		[[nodiscard]] world::ChunkSampleResult sampleChunk(world::ChunkCoordinate /*coord*/) const override {
			throw std::runtime_error("no ground in the tile pass's tests");
		}
		[[nodiscard]] uint64_t getWorldSeed() const override { return 0; }
	};

	// What the game's chunk manager has in view for this camera and window, row by row: the game's radii round all the
	// window shows.
	std::vector<world::ChunkCoordinate> viewChunksOf(const world::WorldCamera& view) {
		world::ChunkManager chunks(std::make_unique<NoGroundSampler>(), world::grove::CanopyCover{}, 1);
		chunks.setLoadRadius(1);
		chunks.setUnloadRadius(2);
		chunks.update(view.center(), view.visibleGround(kViewportWidth, kViewportHeight, kPixelsPerMeter).boxFrom(view.center()).size);
		return chunks.viewChunks();
	}

	// What the frame at `camera` moved by whole chunks draws of its square, each chunk counted back by the same shift,
	// the columns round the sheet.
	std::vector<Picked> drawnAt(world::WorldPoint camera, float zoom, int framebufferScale, std::int32_t columns, std::int32_t rows) {
		const world::WorldGrid& grid = world::WorldGrid::active();
		world::WorldCamera		view;
		view.setCenter(world::WorldPoint::fromCorner(grid.neighbor(camera.chunk(), columns, rows).value(), camera.metersFromCorner()));
		view.setZoom(zoom);
		const assets::RenderFrame frame(view, kViewportWidth, kViewportHeight, kPixelsPerMeter);
		const assets::DrawBound	  bound = assets::DrawBound::everywhere();
		std::vector<Picked>		  picked;
		for (const world::ChunkCoordinate chunk : viewChunksOf(view)) {
			picked.push_back(
				{grid.neighbor(chunk, -columns, -rows).value(),
				 worldview::chunkDraw(frame, chunk, bound, kViewportWidth * framebufferScale, kViewportHeight * framebufferScale)}
			);
		}
		return picked;
	}

} // namespace

TEST(ChunkRendererTest, TheSameViewDrawsTheSameChunksAtAnyWholeChunkShift) {
	// At zoom 3 the view is 80 m by 45 m about the camera: its right edge is 0.4 m into chunk (1, 0) and its bottom edge
	// 0.3 m into chunk (0, 1), so two chunks show a sliver under a metre wide. Further out the view takes more chunks.
	const world::WorldPoint camera = world::test::origin() + glm::dvec2(472.4, 489.8);
	for (const float zoom : {0.25F, 1.0F, 3.0F}) {
		for (const int framebufferScale : {1, 2}) {
			SCOPED_TRACE(testing::Message() << "zoom " << zoom << ", framebuffer x" << framebufferScale);
			const std::vector<Picked> near = drawnAt(camera, zoom, framebufferScale, 0, 0);
			ASSERT_GE(near.size(), 4U);
			for (const auto [columns, rows] : std::array<std::pair<std::int32_t, std::int32_t>, 4>{{{5, -2}, {19532, 0}, {0, -11000}, {-15000, 11000}}}) {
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

TEST(ChunkRendererTest, AViewAstrideTheSeamDrawsTheChunksEitherSide) {
	// The view's columns run west to east from the last column round to the first, and the last draws a chunk west of
	// the camera's; the chunk east of the camera's is out of view.
	const world::WorldGrid::Scope grid{world::test::smallWrappingSheet()};
	world::WorldCamera			  view;
	view.setCenter(world::test::origin() + glm::dvec2(10.0, 200.0));
	view.setZoom(1.0F);
	const assets::RenderFrame frame(view, kViewportWidth, kViewportHeight, kPixelsPerMeter);
	const std::int32_t		  last = world::WorldGrid::active().columnsAround() - 1;
	const assets::DrawBound	  bound = assets::DrawBound::everywhere();
	std::vector<world::ChunkCoordinate> drawn;
	for (const world::ChunkCoordinate chunk : viewChunksOf(view)) {
		if (worldview::chunkDraw(frame, chunk, bound, kViewportWidth, kViewportHeight).has_value()) {
			drawn.push_back(chunk);
		}
	}
	const std::vector<world::ChunkCoordinate> expected{{world::Sheet::Main, last, 0}, {world::Sheet::Main, 0, 0}};
	EXPECT_EQ(drawn, expected);
	EXPECT_EQ(frame.origin(expected.front()), glm::vec2(-world::kChunkWorldSize, 0.0F));
}

// A placed chunk held out of view comes into view. Until its view lands the ground pass leaves it out, and so the entity
// pass, which draws only the placed chunks the ground pass drew, draws nothing on it: no tree over ground not drawn. A
// chunk whose textures on the GPU are still current draws at once, view or not. Once the view lands it draws.
TEST(ChunkRendererTest, NoEntityDrawsOnAChunkTheGroundPassLeftOut) {
	const world::WorldGrid::Scope grid{world::test::earthSheet()};
	world::ChunkManager			  manager(std::make_unique<world::MockWorldSampler>(12345), world::grove::CanopyCover{}, 1);
	manager.setLoadRadius(0);
	manager.setUnloadRadius(0);
	const world::WorldPoint		 camera = world::test::origin() + glm::dvec2(256.0, 256.0);
	const world::ChunkCoordinate home = camera.chunk();
	const std::vector			 held{home};
	manager.hold(world::HoldKind::Building, held);
	manager.update(world::test::origin() + glm::dvec2(-100000.0, -100000.0));
	manager.finishPendingGeneration();
	manager.markPlaced(home);
	ASSERT_TRUE(manager.placed(home));

	// The one worker is held by this gate, so the view job queued when the camera arrives waits.
	std::promise<void>			   open;
	const std::shared_future<void> opened = open.get_future().share();
	std::promise<void>			   started;
	world::ChunkJob<int>		   gate = manager.jobs().submit<int>(world::ChunkJobPriority::View, [opened, &started]() {
		  started.set_value();
		  opened.wait();
		  return 0;
	  });
	started.get_future().wait();
	manager.update(camera);
	ASSERT_EQ(manager.viewChunks(), held);

	const auto					  noTextures = [](const world::Chunk&) { return false; };
	const worldview::ChunksToDraw waiting = worldview::chunksToDraw(manager, noTextures);
	EXPECT_TRUE(waiting.ready.empty()) << "drawn before its view arrived";
	EXPECT_TRUE(waiting.placedReady.empty()) << "its entities would stand over ground not drawn";
	EXPECT_EQ(waiting.awaitingView, 1U);

	const worldview::ChunksToDraw cached = worldview::chunksToDraw(manager, [](const world::Chunk&) { return true; });
	ASSERT_EQ(cached.ready.size(), 1U) << "textures still current on the GPU draw at once";
	EXPECT_TRUE(cached.placedReady.contains(home));

	open.set_value();
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
	while (manager.getChunk(home)->view() == nullptr && std::chrono::steady_clock::now() < deadline) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		manager.update(camera);
	}
	const worldview::ChunksToDraw drawn = worldview::chunksToDraw(manager, noTextures);
	ASSERT_EQ(drawn.ready.size(), 1U);
	EXPECT_EQ(drawn.ready.front(), manager.getChunk(home));
	EXPECT_TRUE(drawn.placedReady.contains(home));
	EXPECT_EQ(drawn.awaitingView, 0U);
	gate.wait();
}
