// What the entity renderer holds for a chunk follows the camera's view (world-coordinates.md section 9): a placed chunk
// is baked when it enters the view and dropped when it leaves the trail, a chunk held but never in view holds nothing,
// and the frame's walks cost the view whatever is held. Needs a GL context for the baked meshes' buffers; skips on a
// headless box, like the other GL tests.

#include "world/rendering/EntityRenderer.h"

#include "BaseShader.h"
#include "world/rendering/GlTest.test.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <cedar/backend/gl/GLBackend.h>
#include <cedar/primitives/Primitives.h>
#include <world/camera/WorldCamera.h>
#include <world/chunk/ChunkHold.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>

#include <GL/glew.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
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
	constexpr size_t kBushBytes = (3 * sizeof(assets::BakedVertex)) + (3 * sizeof(uint32_t));
	// Held by a building, far past the camera's trail: rows 20 to 29, columns 0 to 19.
	constexpr int kHeldRows = 10;
	constexpr int kHeldColumns = 20;

	const world::ChunkCoordinate kHome{world::Sheet::Main, 0, 0};

	world::WorldPoint inChunk(world::ChunkCoordinate chunk, glm::dvec2 meters) {
		return world::WorldPoint(chunk, meters);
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
				return entity.defName == "TestBush" ? &triangle : nullptr;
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

		/// The camera to `chunk`, with its ground generated.
		void moveCamera(world::ChunkCoordinate chunk) {
			camera.setCenter(inChunk(chunk, {10.0, 10.0}));
			chunks->update(camera.center());
			chunks->finishPendingGeneration();
			chunks->update(camera.center());
		}

		/// Places a chunk as the placement processor does: its entities handed to the executor, then marked placed.
		/// Each has kBushes bushes, a tuft of grass, and a tree.
		void place(world::ChunkCoordinate chunk) {
			assets::AsyncChunkPlacementResult result{.grid = world::WorldGrid::active()};
			result.coord = chunk;
			for (int bush = 0; bush < kBushes; ++bush) {
				result.spatialIndex.insert(entity("TestBush", inChunk(chunk, bushAt(bush).metersInChunk()), 1));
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
			renderer->render(noSprites, kHome, assets::DrawBound::everywhere(), renderFrame);
		}

		/// Frames until every placed chunk in view is baked and uploaded.
		void settle() {
			for (int waited = 0; waited < 20000; ++waited) {
				frame();
				if (renderer->viewBakes().jobCount() == 0 && renderer->viewBakes().viewBaked()) {
					frame(); // the last bake's upload
					return;
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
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

	// Back and straight away again: its bake is queued, then dropped with the chunk.
	moveCamera(kHome);
	frame();
	moveCamera({world::Sheet::Main, 6, 0});
	frame();
	EXPECT_EQ(renderer->viewBakes().jobCount(), 0U);
	for (int frames = 0; frames < 50; ++frames) {
		frame();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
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

	moveCamera({world::Sheet::Main, 6, 0});
	frame();
	moveCamera(kHome);
	frame();
	removeBush(2);
	settle();
	EXPECT_EQ(renderer->chunkBytes(kHome).bakedGpu, (kBushes - 3) * kBushBytes) << "removed while its bake was on its way";
}
