// What the entity renderer holds for a chunk follows the camera's view (world-coordinates.md section 9): a placed chunk
// is baked when it enters the view and dropped when no view holds it any more, a chunk held but never in view holds nothing,
// and the frame's walks cost the view whatever is held. Needs a GL context for the baked meshes' buffers; skips on a
// headless box, like the other GL tests.

#include "world/rendering/EntityRenderer.h"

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
#include <world/chunk/HoldKind.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/MadeUpGround.h>

#include <GL/glew.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <future>
#include <memory>
#include <stdexcept>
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

	using world::globe::GroundScope;

	constexpr int	   kBushes = 4;
	// A baked bush is one triangle: three vertices and three indices.
	// A vertex is held with its offset from the bush's spot (StandingFlora.h).
	constexpr size_t kBushBytes = (3 * (sizeof(assets::BakedVertex) + sizeof(uint32_t))) + (3 * sizeof(uint32_t));
	// What the camera shows, and what a view keeps as it leaves.
	constexpr double kViewMeters = 300.0;
	constexpr double kKeepMeters = 1300.0;
	// The radius of the ground a building holds, far past that.
	constexpr double kHeldMeters = 1200.0;

	/// Holds a bake on its worker until released, the way the ChunkJobs tests hold a job, so a test acts while it runs.
	struct BakeGate {
		std::promise<void>		 started;
		std::promise<void>		 release;
		std::shared_future<void> released = release.get_future().share();
		std::atomic<bool>		 signalled{false};
	};

	class EntityRendererTest : public ::testing::Test {
	  protected:
		static world::WorldPoint inChunk(world::ChunkCoordinate chunk, glm::dvec2 meters) { return world::WorldPoint::fromMiddle(chunk, meters); }

		/// One bush to a sub-region, so each removal moves one sub-region's edit count.
		static world::WorldPoint bushIn(world::ChunkCoordinate chunk, int bush) {
			return inChunk(chunk, {(static_cast<double>(bush) - 2.0) * assets::kSubChunkWorldSize + 10.0, 10.0});
		}
		world::WorldPoint bushAt(int bush) const { return bushIn(home, bush); }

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
			land = std::make_unique<world::globe::test_support::MadeUpGround>(world::WorldGrid::active().planet());
			view = keeper().hold(askAt(home));
			executor = std::make_unique<assets::PlacementExecutor>(registry);
			executor->initialize();
			renderer = std::make_unique<worldview::EntityRenderer>(keeper(), *executor, [this](const assets::PlacedEntity& entity) {
				return bushTemplate(entity);
			});
			moveCamera(home);
			placeView();
			settle();
		}

		void TearDown() override {
			renderer.reset();
			executor.reset();
			land.reset();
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

		world::globe::GroundKeeper& keeper() { return land->keeper(); }

		static world::globe::GroundAsk askAt(world::ChunkCoordinate chunk) {
			return {
				.kind = world::HoldKind::View,
				.outline = {world::WorldPoint::fromMiddle(chunk).place()},
				.takeMeters = kViewMeters,
				.keepMeters = kKeepMeters
			};
		}

		/// The chunks the camera shows that are made, the nearest first.
		std::vector<world::ChunkCoordinate> viewChunks() {
			const geometry::globe::Place		middle = camera.center().place();
			std::vector<world::ChunkCoordinate> shown;
			for (const world::globe::ChunkNear& chunk : keeper().loader().near({&middle, 1}, kViewMeters)) {
				if (keeper().ground(chunk.name, GroundScope::View) != nullptr) {
					shown.push_back(chunk.name);
				}
			}
			std::ranges::stable_sort(shown, {}, [&](world::ChunkCoordinate chunk) {
				return world::distanceMeters(world::WorldPoint::fromMiddle(chunk), camera.center());
			});
			return shown;
		}

		/// Moves the view to `chunk` without waiting for any ground, so a test can move it while a bake holds a worker.
		void pointCamera(world::ChunkCoordinate chunk) {
			camera.setCenter(world::WorldPoint::fromMiddle(chunk));
			keeper().move(view, askAt(chunk));
			keeper().update();
		}

		/// A gate the fixture keeps until the ground's workers are gone, so a cancelled bake still returning from its wait
		/// never reads a gate that has gone.
		BakeGate& newGate() { return *gates.emplace_back(std::make_unique<BakeGate>()); }

		/// Queues the view's bakes by bringing the camera back from past what the view keeps, and holds them on their workers.
		void holdHomeBake(BakeGate& held) {
			moveCamera(away);
			frame();
			moveCamera(home);
			placeView();
			gate = &held;
			frame();
			held.started.get_future().wait();
		}

		void releaseBake(BakeGate& held) {
			gate = nullptr;
			held.release.set_value();
		}

		/// The camera to `chunk`, with its ground made.
		void moveCamera(world::ChunkCoordinate chunk) {
			pointCamera(chunk);
			keeper().finish();
		}

		/// Makes a chunk's ground again, and waits for it. A held bake leaves the other worker free for that.
		void remakeGround(world::ChunkCoordinate chunk) {
			const std::uint64_t			 before = keeper().version(chunk);
			const geometry::globe::Place middle = world::WorldPoint::fromMiddle(chunk).place();
			keeper().remake({&middle, 1});
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(1);
			while (keeper().version(chunk) == before && std::chrono::steady_clock::now() < deadline) {
				keeper().update();
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			ASSERT_NE(keeper().version(chunk), before) << "the ground was never made again";
			ASSERT_FALSE(keeper().isPlaced(chunk, GroundScope::View));
		}

		/// Places a chunk as the placement processor does: its entities handed to the executor, then marked placed.
		/// Each has kBushes bushes, a tuft of grass, and a tree.
		void place(world::ChunkCoordinate chunk, int bushes = kBushes) {
			assets::AsyncChunkPlacementResult result{};
			result.coord = chunk;
			for (int bush = 0; bush < bushes; ++bush) {
				result.spatialIndex.insert(entity("TestBush", bushIn(chunk, bush), 1));
			}
			result.spatialIndex.insert(entity("TestGrass", inChunk(chunk, {50.0, 50.0}), 0));
			assets::PlacedEntity tree = entity("TestTree", inChunk(chunk, {-50.0, -50.0}), 0);
			tree.isTallOccluder = true;
			result.spatialIndex.insert(tree);
			executor->storeChunkResult(std::move(result));
			EXPECT_TRUE(keeper().markPlaced(chunk, keeper().version(chunk)));
		}

		static assets::PlacedEntity entity(const std::string& defName, world::WorldPoint at, uint32_t templateId) {
			assets::PlacedEntity placed;
			placed.defName = defName;
			placed.offset = assets::ChunkOffset::of(at);
			placed.templateId = templateId;
			return placed;
		}

		void placeView() {
			for (const world::ChunkCoordinate& chunk : viewChunks()) {
				if (!keeper().isPlaced(chunk, GroundScope::View)) {
					place(chunk);
				}
			}
		}

		void frame() {
			const assets::RenderFrame renderFrame(camera, 800, 600, 16.0F);
			// The ground of every chunk in view is drawn here.
			renderer->render(viewChunks(), noSprites, home, assets::DrawBound::everywhere(), renderFrame);
		}

		/// Frames until every placed chunk in view is baked and uploaded, waiting on each frame's bakes.
		void settle() {
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(1);
			while (std::chrono::steady_clock::now() < deadline) {
				frame();
				if (renderer->viewBakes().jobCount() == 0 && renderer->viewBakes().viewBaked(viewChunks())) {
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
			return ::testing::AssertionFailure() << "chunk " << world::chunkText(chunk) << " holds baked " << bytes.bakedGpu
												 << " (pending " << bytes.bakedPending << "), grass " << bytes.groundcover << ", statics "
												 << bytes.depthStatics << (renderer->viewBakes().drawn(chunk) ? ", drawn" : "");
		}

		/// Holds and places the ground round a building 8 km off.
		std::vector<world::ChunkCoordinate> holdFarChunks() {
			const world::ChunkCoordinate middle = world::test::chunkAt(0, 16);
			land->stand(world::WorldPoint::fromMiddle(middle).place(), kHeldMeters, world::HoldKind::Building);
			const std::vector<world::ChunkCoordinate> held = keeper().names(GroundScope::Simulation);
			for (const world::ChunkCoordinate& chunk : held) {
				place(chunk);
			}
			return held;
		}

		/// A building's hold on the home chunk, so its ground and things stay when the view leaves.
		void holdHome() { land->stand(world::WorldPoint::fromMiddle(home).place(), 10.0, world::HoldKind::Building); }

		const world::ChunkCoordinate home = world::test::chunkAt(0, 0);
		const world::ChunkCoordinate away = world::test::chunkAt(6, 0);
		const world::ChunkCoordinate trail = world::test::chunkAt(2, 0); // from where the view still keeps home

		GlFixture								   gl;
		cedar::TessellatedMesh					   triangle;
		std::unique_ptr<world::globe::test_support::MadeUpGround> land;
		world::globe::GroundKeeper::HoldId		   view = 0;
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
	const size_t inView = viewChunks().size();
	ASSERT_EQ(renderer->viewBakes().bakesQueued(), inView);
	const worldview::EntityRenderer::ChunkBytes homeBytes = renderer->chunkBytes(home);
	EXPECT_EQ(homeBytes.bakedGpu, kBushes * kBushBytes);
	EXPECT_GT(homeBytes.groundcover, 0U);
	EXPECT_GT(homeBytes.depthStatics, 0U);
	const uint32_t walked = renderer->lastChunksWalked();
	EXPECT_GT(walked, 0U);

	const std::vector<world::ChunkCoordinate> held = holdFarChunks();
	ASSERT_GE(held.size(), 15U);
	frame();
	settle();
	EXPECT_EQ(renderer->viewBakes().bakesQueued(), inView) << "a held chunk out of view was baked";
	for (const world::ChunkCoordinate& chunk : held) {
		EXPECT_TRUE(holdsNothing(chunk));
	}
	EXPECT_EQ(renderer->lastChunksWalked(), walked) << "the frame walked chunks the view does not have";
}

// A chunk the camera leaves past what the view keeps, still held and placed, drops what its drawing held, and a bake still queued
// for it never arrives.
TEST_F(EntityRendererTest, LeavingTheViewDropsWhatTheChunkHeld) {
	holdHome();
	moveCamera(away);
	frame();
	EXPECT_TRUE(keeper().isPlaced(home, GroundScope::Simulation));
	EXPECT_TRUE(holdsNothing(home));

	// Back, and away again while its bake runs: the bake finishes into a handle nobody holds.
	BakeGate& held = newGate();
	holdHomeBake(held);
	pointCamera(away);
	frame();
	EXPECT_EQ(renderer->viewBakes().jobCount(), 0U);
	releaseBake(held);
	keeper().finish();
	frame();
	EXPECT_TRUE(holdsNothing(home));
}

// A bush removed while its chunk is out of view is drawn removed when the chunk comes back: from past what the view keeps
// (baked afresh), from within it (its sub-region baked again), and while its bake is on its way (baked again after the upload).
TEST_F(EntityRendererTest, AStaticRemovedOutOfViewDrawsRemovedOnReturn) {
	holdHome();
	const auto removeBush = [&](int bush) {
		ASSERT_TRUE(executor->removeEntity(home, bushAt(bush), "TestBush"));
	};

	moveCamera(away);
	frame();
	ASSERT_FALSE(renderer->viewBakes().drawn(home)) << "past what the view keeps";
	removeBush(0);
	moveCamera(home);
	settle();
	EXPECT_EQ(renderer->chunkBytes(home).bakedGpu, (kBushes - 1) * kBushBytes) << "baked afresh";

	moveCamera(trail);
	frame();
	ASSERT_TRUE(renderer->viewBakes().drawn(home)) << "still kept";
	removeBush(1);
	moveCamera(home);
	settle();
	EXPECT_EQ(renderer->chunkBytes(home).bakedGpu, (kBushes - 2) * kBushBytes) << "its sub-region baked again";

	BakeGate& held = newGate();
	holdHomeBake(held);
	removeBush(2);
	releaseBake(held);
	settle();
	EXPECT_EQ(renderer->chunkBytes(home).bakedGpu, (kBushes - 3) * kBushBytes) << "removed while its bake was on its way";
}

// A chunk whose ground is made again while its bake runs draws nothing of the old placement, and is baked afresh when it is
// placed again; placed again while the bake runs, it draws the new placement, not the old.
TEST_F(EntityRendererTest, AChunkRebuiltOrPlacedAgainWhileItsBakeRunsDrawsTheNewPlacement) {
	{
		BakeGate& held = newGate();
		holdHomeBake(held);
		remakeGround(home);
		frame();
		releaseBake(held);
		settle();
		EXPECT_EQ(renderer->chunkBytes(home).bakedGpu, 0U) << "made again while its bake ran";
		EXPECT_EQ(renderer->chunkBytes(home).groundcover, 0U);
		place(home);
		settle();
		EXPECT_EQ(renderer->chunkBytes(home).bakedGpu, kBushes * kBushBytes) << "placed again after";
	}
	{
		BakeGate& held = newGate();
		holdHomeBake(held);
		remakeGround(home);
		place(home, 2);
		frame();
		releaseBake(held);
		settle();
		EXPECT_EQ(renderer->chunkBytes(home).bakedGpu, 2 * kBushBytes) << "placed again while its bake ran";
	}
}

// A bake that throws is tried again and arrives; one that always throws is given up on, and the view counts as baked so
// the loading scene's hand-over goes ahead.
TEST_F(EntityRendererTest, AFailedBakeIsTriedAgainThenGivenUp) {
	moveCamera(away);
	frame();
	throwsLeft = 1;
	moveCamera(home);
	placeView();
	settle();
	EXPECT_EQ(throwsLeft.load(), 0);
	for (const world::ChunkCoordinate& chunk : viewChunks()) {
		EXPECT_EQ(renderer->chunkBytes(chunk).bakedGpu, kBushes * kBushBytes) << world::chunkText(chunk);
	}

	moveCamera(away);
	frame();
	throwsLeft = 1'000'000;
	moveCamera(home);
	placeView();
	bool	   viewBaked = false;
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(1);
	while (!viewBaked && std::chrono::steady_clock::now() < deadline) {
		viewBaked = renderer->bakeView(viewChunks());
		renderer->viewBakes().waitAll();
	}
	throwsLeft = 0;
	EXPECT_TRUE(viewBaked) << "the loading gate waits for ever on a bake that always throws";
	EXPECT_EQ(renderer->chunkBytes(home).bakedGpu, 0U);
	EXPECT_EQ(renderer->viewBakes().jobCount(), 0U);
}

// A pan that swaps a chunk at one side for one at the other, at the same count, bakes the new one, and the old one drops
// what it held once the view keeps it no more.
TEST_F(EntityRendererTest, APanThatSwapsChunksBakesTheNewAndDropsTheOld) {
	const world::ChunkCoordinate east = world::test::chunkAt(3, 0);
	EXPECT_EQ(renderer->chunkBytes(home).bakedGpu, kBushes * kBushBytes);
	EXPECT_EQ(renderer->chunkBytes(east).bakedGpu, 0U);

	moveCamera(east);
	placeView();
	settle();
	EXPECT_EQ(renderer->chunkBytes(east).bakedGpu, kBushes * kBushBytes) << "the chunk the pan brought in was not baked";

	moveCamera(away);
	frame();
	EXPECT_FALSE(keeper().loader().isHeldBy(home, world::HoldKind::View));
	EXPECT_TRUE(holdsNothing(home));
}
