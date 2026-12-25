// What the entity renderer holds for a chunk follows the camera's view (world-coordinates.md section 9): a placed chunk
// is baked when it enters the view and dropped when it leaves the trail, a chunk held but never in view holds nothing,
// and the frame's walks cost the view whatever is held. The ground's textures follow the same hold: kept through the
// trail, released past it. Needs a GL context for the baked meshes' buffers; skips on a
// headless box, like the other GL tests.

#include "world/rendering/EntityRenderer.h"

#include "world/rendering/ChunkRenderer.h"
#include "world/rendering/GroundTileBank.h"

#include "BaseShader.h"
#include "world/rendering/GlTest.test.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/DrawBound.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/RenderFrame.h>
#include <assets/placement/SpatialIndex.h>
#include <cedar/backend/gl/GLBackend.h>
#include <cedar/primitives/Primitives.h>
#include <world/camera/WorldCamera.h>
#include <world/chunk/ChunkHold.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>

#include <GL/glew.h>
#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

	struct GlFixture {
		GLFWwindow* window = nullptr;
		bool		ok = false;
		std::string failure;

		GlFixture() {
			failure = worldsim::test::startGlfw();
			if (!failure.empty()) {
				return;
			}
			window = worldsim::test::createHiddenWindow(64, "entity-renderer-test", failure);
			if (window == nullptr) {
				return;
			}
			glfwMakeContextCurrent(window);
			std::unique_ptr<cedar::backend::gl::GLBackend> backend = cedar::backend::gl::GLBackend::create();
			if (backend == nullptr) {
				failure = "GLBackend::create failed";
				glfwDestroyWindow(window);
				window = nullptr;
				return;
			}
			cedar::Primitives::init(std::move(backend), base_shader::source());
			ok = true;
		}

		~GlFixture() {
			if (ok) {
				cedar::Primitives::shutdown();
			}
			if (window != nullptr) {
				glfwDestroyWindow(window);
			}
		}

		GlFixture(const GlFixture&) = delete;
		GlFixture& operator=(const GlFixture&) = delete;
	};

	constexpr uint64_t kSeed = 424242;
	constexpr int	   kBushes = 4;
	// A baked bush is one triangle: three vertices and three indices.
	// A vertex is held with its offset from the bush's spot (StandingFlora.h).
	constexpr size_t kBushBytes = (3 * (sizeof(assets::BakedVertex) + sizeof(uint32_t))) + (3 * sizeof(uint32_t));
	// Held by a building, far past the camera's trail: rows 20 to 29, columns 0 to 19.
	constexpr int kHeldRows = 10;
	constexpr int kHeldColumns = 20;

	const world::ChunkCoordinate kHome{world::Sheet::Main, 0, 0};
	const world::ChunkCoordinate kAway{world::Sheet::Main, 6, 0};

	/// Holds a bake on its worker until released, the way the ChunkJobs tests hold a job, so a test acts while it runs.
	struct BakeGate {
		std::promise<void>		 started;
		std::promise<void>		 release;
		std::shared_future<void> released = release.get_future().share();
		std::atomic<bool>		 signalled{false};
	};

	world::WorldPoint inChunk(world::ChunkCoordinate chunk, glm::dvec2 meters) {
		return world::WorldPoint::fromCorner(chunk, meters);
	}

	world::WorldPoint bushAt(int bush) {
		// One bush to a sub-region, so each removal moves one sub-region's edit count.
		return inChunk(kHome, {10.0 + (static_cast<double>(bush) * assets::kSubChunkWorldSize), 10.0});
	}

	class EntityRendererTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			SKIP_OR_FAIL_WITHOUT_GL(gl);
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			assets::AssetDefinition grass;
			grass.defName = "TestGrass";
			grass.role = assets::AssetRole::Groundcover;
			registry.registerTestDefinition(std::move(grass));

			triangle.vertices = {{0.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}};
			triangle.indices = {0, 1, 2};
			chunks = std::make_unique<world::ChunkManager>(std::make_unique<world::SyntheticWorldSampler>(kSeed, world::SyntheticMap{}));
			chunks->setLoadRadius(1);
			chunks->setUnloadRadius(2);
			executor = std::make_unique<assets::PlacementExecutor>(registry);
			executor->initialize();
			renderer = std::make_unique<worldview::EntityRenderer>(*chunks, *executor, [this](const assets::PlacedEntity& entity) {
				return bushTemplate(entity);
			});
			camera.setCenter(inChunk(kHome, {10.0, 10.0}));
			moveCamera(kHome);
			placeView();
			settle();
		}

		void TearDown() override {
			renderer.reset();
			executor.reset();
			chunks.reset();
			assets::AssetRegistry::Get().clear();
		}

		/// The bush's template, on the bake's worker: held there while a gate is set, and throwing while throws are left.
		const cedar::TessellatedMesh* bushTemplate(const assets::PlacedEntity& entity) {
			if (entity.templateId != 1) {
				return nullptr;
			}
			if (BakeGate* held = gate.load(); held != nullptr) {
				if (!held->signalled.exchange(true)) {
					held->started.set_value();
				}
				held->released.wait();
			}
			int left = throwsLeft.load();
			while (left > 0 && !throwsLeft.compare_exchange_weak(left, left - 1)) {
			}
			if (left > 0) {
				throw std::runtime_error("test bake failure");
			}
			return &triangle;
		}

		/// Moves the View hold to `chunk` without waiting for any ground, so a test can move it while a bake holds a worker.
		void pointCamera(world::ChunkCoordinate chunk) {
			camera.setCenter(inChunk(chunk, {10.0, 10.0}));
			chunks->update(camera.center());
		}

		/// Queues the view's bakes by bringing the camera back from past the trail, and holds them on their workers.
		/// A gate the fixture keeps until the chunk manager's workers are gone, so a cancelled bake still returning from
		/// its wait never reads a gate that has gone.
		BakeGate& newGate() { return *gates.emplace_back(std::make_unique<BakeGate>()); }

		void holdHomeBake(BakeGate& held) {
			moveCamera(kAway);
			frame();
			moveCamera(kHome);
			placeView();
			gate = &held;
			frame();
			held.started.get_future().wait();
		}

		void releaseBake(BakeGate& held) {
			gate = nullptr;
			held.release.set_value();
		}

		/// The camera to `chunk`, with its ground generated.
		void moveCamera(world::ChunkCoordinate chunk) {
			camera.setCenter(inChunk(chunk, {10.0, 10.0}));
			chunks->update(camera.center());
			chunks->finishPendingGeneration();
			chunks->update(camera.center());
		}

		/// Places a chunk as the placement processor does: its entities handed to the executor, then marked placed.
		/// Each has kBushes bushes, a tuft of grass, and a tree.
		void place(world::ChunkCoordinate chunk, int bushes = kBushes) {
			assets::AsyncChunkPlacementResult result{.grid = world::WorldGrid::active()};
			result.coord = chunk;
			for (int bush = 0; bush < bushes; ++bush) {
				result.spatialIndex.insert(entity("TestBush", inChunk(chunk, bushAt(bush).metersFromCorner()), 1));
			}
			result.spatialIndex.insert(entity("TestGrass", inChunk(chunk, {300.0, 300.0}), 0));
			assets::PlacedEntity tree = entity("TestTree", inChunk(chunk, {200.0, 200.0}), 0);
			tree.isTallOccluder = true;
			result.spatialIndex.insert(tree);
			executor->storeChunkResult(std::move(result));
			chunks->markPlaced(chunk);
		}

		static assets::PlacedEntity entity(const std::string& defName, world::WorldPoint at, uint32_t templateId) {
			assets::PlacedEntity placed;
			placed.defName = defName;
			placed.offset = assets::ChunkOffset::of(at);
			placed.templateId = templateId;
			return placed;
		}

		void placeView() {
			for (const world::ChunkCoordinate& chunk : chunks->viewChunks()) {
				if (!chunks->placed(chunk)) {
					place(chunk);
				}
			}
		}

		void frame() {
			const assets::RenderFrame renderFrame(camera, 800, 600, 16.0F);
			// The ground pass draws every placed chunk here, so the entity pass is limited only by the view.
			renderer->render(chunks->placedChunks(), noSprites, kHome, assets::DrawBound::everywhere(), renderFrame);
		}

		/// Frames until every placed chunk in view is baked and uploaded, waiting on each frame's bakes rather than the
		/// clock. Bounded by the frames a bake that keeps throwing takes to be given up on.
		void settle() {
			for (int frames = 0; frames < 200; ++frames) {
				frame();
				if (renderer->viewBakes().jobCount() == 0 && renderer->viewBakes().viewBaked()) {
					frame(); // the last bake's upload
					return;
				}
				renderer->viewBakes().waitAll();
			}
			ADD_FAILURE() << "the view's bakes never arrived";
		}

		/// A chunk holds nothing for drawing: no baked mesh on the GPU or waiting for it, no grass, no statics.
		::testing::AssertionResult holdsNothing(world::ChunkCoordinate chunk) const {
			const worldview::EntityRenderer::ChunkBytes bytes = renderer->chunkBytes(chunk);
			if (bytes.bakedGpu == 0 && bytes.bakedPending == 0 && bytes.groundcover == 0 && bytes.depthStatics == 0 &&
				!renderer->viewBakes().drawn(chunk)) {
				return ::testing::AssertionSuccess();
			}
			return ::testing::AssertionFailure() << "chunk " << chunk.column() << "," << chunk.row() << " holds baked " << bytes.bakedGpu
												 << " (pending " << bytes.bakedPending << "), grass " << bytes.groundcover << ", statics "
												 << bytes.depthStatics << (renderer->viewBakes().drawn(chunk) ? ", drawn" : "");
		}

		/// Holds and places the far chunks with a building's hold.
		std::vector<world::ChunkCoordinate> holdFarChunks() {
			std::vector<world::ChunkCoordinate> held;
			for (int row = 20; row < 20 + kHeldRows; ++row) {
				for (int column = 0; column < kHeldColumns; ++column) {
					held.emplace_back(world::Sheet::Main, column, row);
				}
			}
			chunks->hold(world::HoldKind::Building, held);
			chunks->finishPendingGeneration();
			chunks->update(camera.center());
			for (const world::ChunkCoordinate& chunk : held) {
				EXPECT_TRUE(chunks->groundReady(chunk));
				place(chunk);
			}
			return held;
		}

		GlFixture								   gl;
		cedar::TessellatedMesh					   triangle;
		std::unique_ptr<world::ChunkManager>	   chunks;
		std::unique_ptr<assets::PlacementExecutor> executor;
		std::unique_ptr<worldview::EntityRenderer> renderer;
		world::WorldCamera						   camera;
		const std::vector<assets::EntitySprite>	   noSprites;
		std::vector<std::unique_ptr<BakeGate>>	   gates;
		std::atomic<BakeGate*>					   gate{nullptr};
		std::atomic<int>						   throwsLeft{0};
	};

} // namespace

// Chunks a building holds, placed and never in view, are never baked and hold nothing for drawing, and the frame walks
// the view's chunks however many are held.
TEST_F(EntityRendererTest, AHeldChunkNeverInViewHoldsNothingAndCostsTheFrameNothing) {
	const size_t viewChunks = chunks->viewChunks().size();
	ASSERT_EQ(renderer->viewBakes().bakesQueued(), viewChunks);
	const worldview::EntityRenderer::ChunkBytes home = renderer->chunkBytes(kHome);
	EXPECT_EQ(home.bakedGpu, kBushes * kBushBytes);
	EXPECT_GT(home.groundcover, 0U);
	EXPECT_GT(home.depthStatics, 0U);
	const uint32_t walked = renderer->lastChunksWalked();
	EXPECT_GT(walked, 0U);

	const std::vector<world::ChunkCoordinate> held = holdFarChunks();
	frame();
	settle();
	EXPECT_EQ(renderer->viewBakes().bakesQueued(), viewChunks) << "a held chunk out of view was baked";
	for (const world::ChunkCoordinate& chunk : held) {
		EXPECT_TRUE(holdsNothing(chunk));
	}
	EXPECT_EQ(renderer->lastChunksWalked(), walked) << "the frame walked chunks the view does not have";
}

// A chunk the camera leaves past its trail, still held and placed, drops what its drawing held, and a bake still queued
// for it never arrives.
TEST_F(EntityRendererTest, LeavingTheTrailDropsWhatTheChunkHeld) {
	chunks->hold(world::HoldKind::Building, std::vector{kHome});
	moveCamera({world::Sheet::Main, 6, 0});
	frame();
	EXPECT_TRUE(chunks->placed(kHome));
	EXPECT_TRUE(holdsNothing(kHome));

	// Back, and away again while its bake runs: the bake finishes into a handle nobody holds.
	BakeGate& held = newGate();
	holdHomeBake(held);
	pointCamera(kAway);
	frame();
	EXPECT_EQ(renderer->viewBakes().jobCount(), 0U);
	releaseBake(held);
	chunks->finishPendingGeneration();
	chunks->update(camera.center());
	frame();
	EXPECT_TRUE(holdsNothing(kHome));
}

// A bush removed while its chunk is out of view is drawn removed when the chunk comes back: from past the trail (baked
// afresh), from the trail (its sub-region baked again), and while its bake is on its way (baked again after the upload).
TEST_F(EntityRendererTest, AStaticRemovedOutOfViewDrawsRemovedOnReturn) {
	chunks->hold(world::HoldKind::Building, std::vector{kHome});
	const auto removeBush = [&](int bush) {
		ASSERT_TRUE(executor->removeEntity(kHome, bushAt(bush), "TestBush"));
	};

	moveCamera({world::Sheet::Main, 6, 0});
	frame();
	ASSERT_FALSE(renderer->viewBakes().drawn(kHome)) << "past the trail";
	removeBush(0);
	moveCamera(kHome);
	settle();
	EXPECT_EQ(renderer->chunkBytes(kHome).bakedGpu, (kBushes - 1) * kBushBytes) << "baked afresh";

	moveCamera({world::Sheet::Main, 2, 0});
	frame();
	ASSERT_TRUE(renderer->viewBakes().drawn(kHome)) << "in the trail";
	removeBush(1);
	moveCamera(kHome);
	settle();
	EXPECT_EQ(renderer->chunkBytes(kHome).bakedGpu, (kBushes - 2) * kBushBytes) << "its sub-region baked again";

	BakeGate& held = newGate();
	holdHomeBake(held);
	removeBush(2);
	releaseBake(held);
	settle();
	EXPECT_EQ(renderer->chunkBytes(kHome).bakedGpu, (kBushes - 3) * kBushBytes) << "removed while its bake was on its way";
}

// A chunk whose ground is rebuilt while its bake runs draws nothing of the old placement, and is baked afresh when it is
// placed again; placed again while the bake runs, it draws the new placement, not the old.
TEST_F(EntityRendererTest, AChunkRebuiltOrPlacedAgainWhileItsBakeRunsDrawsTheNewPlacement) {
	{
		BakeGate& held = newGate();
		holdHomeBake(held);
		chunks->rebuildGround(kHome);
		frame();
		releaseBake(held);
		settle();
		EXPECT_EQ(renderer->chunkBytes(kHome).bakedGpu, 0U) << "rebuilt while its bake ran";
		EXPECT_EQ(renderer->chunkBytes(kHome).groundcover, 0U);
		place(kHome);
		settle();
		EXPECT_EQ(renderer->chunkBytes(kHome).bakedGpu, kBushes * kBushBytes) << "placed again after";
	}
	{
		BakeGate& held = newGate();
		holdHomeBake(held);
		chunks->rebuildGround(kHome);
		place(kHome, 2);
		frame();
		releaseBake(held);
		settle();
		EXPECT_EQ(renderer->chunkBytes(kHome).bakedGpu, 2 * kBushBytes) << "placed again while its bake ran";
	}
}

// A bake that throws is tried again and arrives; one that always throws is given up on, and the view counts as baked so
// the loading scene's hand-over goes ahead.
TEST_F(EntityRendererTest, AFailedBakeIsTriedAgainThenGivenUp) {
	moveCamera(kAway);
	frame();
	throwsLeft = 1;
	moveCamera(kHome);
	placeView();
	settle();
	EXPECT_EQ(throwsLeft.load(), 0);
	for (const world::ChunkCoordinate& chunk : chunks->viewChunks()) {
		EXPECT_EQ(renderer->chunkBytes(chunk).bakedGpu, kBushes * kBushBytes) << chunk.column() << "," << chunk.row();
	}

	moveCamera(kAway);
	frame();
	throwsLeft = 1'000'000;
	moveCamera(kHome);
	placeView();
	bool viewBaked = false;
	for (int frames = 0; frames < 200 && !viewBaked; ++frames) {
		viewBaked = renderer->bakeView();
		renderer->viewBakes().waitAll();
	}
	throwsLeft = 0;
	EXPECT_TRUE(viewBaked) << "the loading gate waits for ever on a bake that always throws";
	EXPECT_EQ(renderer->chunkBytes(kHome).bakedGpu, 0U);
	EXPECT_EQ(renderer->viewBakes().jobCount(), 0U);
}

// The View hold's chunks are what a cameraLoads filter lets it take, so a pan along an explored edge can swap a chunk at
// one side for one at the other between the same first and last chunk, at the same count: the new chunk is baked, and the
// old one drops what it held when it leaves the trail.
TEST_F(EntityRendererTest, APanThatSwapsEdgeChunksAtTheSameEndsBakesTheNewAndDropsTheOld) {
	const world::ChunkCoordinate here{world::Sheet::Main, 10, 10};
	const world::ChunkCoordinate first{world::Sheet::Main, 10, 9};
	const world::ChunkCoordinate west{world::Sheet::Main, 9, 10};
	const world::ChunkCoordinate east{world::Sheet::Main, 12, 10};
	const world::ChunkCoordinate last{world::Sheet::Main, 11, 11};
	const std::unordered_set<world::ChunkCoordinate> explored{first, west, east, last};
	chunks->setCameraLoads([explored](world::ChunkCoordinate chunk) { return explored.contains(chunk); });
	moveCamera(here);
	placeView();
	settle();
	ASSERT_EQ(chunks->viewChunks(), (std::vector{first, west, last}));
	EXPECT_EQ(renderer->chunkBytes(west).bakedGpu, kBushes * kBushBytes);

	moveCamera({world::Sheet::Main, 11, 10});
	placeView();
	settle();
	ASSERT_EQ(chunks->viewChunks(), (std::vector{first, east, last})) << "the same ends and count";
	EXPECT_EQ(renderer->chunkBytes(east).bakedGpu, kBushes * kBushBytes) << "the chunk the pan brought in was not baked";

	moveCamera({world::Sheet::Main, 14, 10});
	frame();
	EXPECT_FALSE(chunks->heldBy(west, world::HoldKind::View));
	EXPECT_TRUE(holdsNothing(west)) << "past the trail";
}

// At zoom 0.25 in a large window (the game's 3072 by 1728 at twice the size) about forty chunks are in view. Panning two
// chunks every way round the start draws more chunks than a fixed cache of 32 holds: every chunk drawn keeps its textures while the trail has it, so the start's draw the first
// frame the camera is back. A chunk past the trail has its textures released.
TEST(ChunkRendererTrailTest, GroundTexturesAreKeptThroughTheTrailAndReleasedPastIt) {
	GlFixture gl;
	SKIP_OR_FAIL_WITHOUT_GL(gl);
	worldview::GroundTileBank bank({});
	while (bank.bakeNext()) {
	}
	world::ChunkManager		 manager(std::make_unique<world::SyntheticWorldSampler>(kSeed, world::SyntheticMap{}));
	worldview::ChunkRenderer renderer(bank, manager);
	manager.setLoadRadius(1);
	manager.setUnloadRadius(2);
	constexpr int	kWidth = 6144;
	constexpr int	kHeight = 3456;
	constexpr float kPixelsPerMeter = 8.0F; // the game's, at zoom 1
	world::WorldCamera camera;
	camera.setZoom(0.25F);
	const auto showAt = [&](int column, int row) {
		camera.setCenter(world::WorldPoint::fromCorner({world::Sheet::Main, column, row}, {world::kChunkWorldSize / 2.0, world::kChunkWorldSize / 2.0}));
		const glm::dvec2 viewSize = camera.visibleGround(kWidth, kHeight, kPixelsPerMeter).boxFrom(camera.center()).size;
		manager.update(camera.center(), viewSize);
		manager.finishPendingGeneration();
		manager.update(camera.center(), viewSize);
		renderer.render(manager, assets::DrawBound::everywhere(), assets::RenderFrame(camera, kWidth, kHeight, kPixelsPerMeter));
	};
	const auto textured = [&](world::ChunkCoordinate chunk) { return renderer.chunkTextureBytes(chunk).tiles > 0; };

	showAt(20, 20);
	ASSERT_GE(manager.viewChunks().size(), 30U);
	std::vector<world::ChunkCoordinate> drawnHome;
	for (const world::ChunkCoordinate& chunk : manager.viewChunks()) {
		if (renderer.chunkTextureBytes(chunk).drawnLastFrame) {
			drawnHome.push_back(chunk);
		}
	}
	ASSERT_FALSE(drawnHome.empty());

	for (int row = 18; row <= 22; ++row) {
		for (int step = 0; step <= 4; ++step) {
			showAt(row % 2 == 0 ? 18 + step : 22 - step, row);
		}
	}
	for (const world::ChunkCoordinate& chunk : drawnHome) {
		ASSERT_TRUE(manager.heldBy(chunk, world::HoldKind::View));
		EXPECT_TRUE(textured(chunk)) << "chunk " << chunk.column() << "," << chunk.row() << " lost its textures in the trail";
	}

	showAt(20, 20);
	size_t kept = 0;
	for (int row = 10; row <= 30; ++row) {
		for (int column = 10; column <= 30; ++column) {
			kept += textured({world::Sheet::Main, column, row}) ? 1 : 0;
		}
	}
	EXPECT_GT(kept, 32U) << "the trail keeps every chunk it drew";
	EXPECT_EQ(renderer.lastAwaitingViewCount(), 0U);
	for (const world::ChunkCoordinate& chunk : drawnHome) {
		EXPECT_TRUE(renderer.chunkTextureBytes(chunk).drawnLastFrame) << "chunk " << chunk.column() << "," << chunk.row();
	}

	showAt(40, 20);
	for (const world::ChunkCoordinate& chunk : drawnHome) {
		EXPECT_FALSE(manager.heldBy(chunk, world::HoldKind::View));
		EXPECT_FALSE(textured(chunk)) << "past the trail";
	}
}
