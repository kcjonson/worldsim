#include "world/rendering/FloorViews.h"

#include "BaseShader.h"
#include "world/rendering/RenderBudgets.h"
#include "world/rendering/WallViews.h"

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>
#include <construction/ConstructionWorld.h>
#include <core/Vec2i64.h>
#include <world/camera/WorldCamera.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

	using construction::FoundationId;
	using construction::FoundationState;
	using geometry::Vec2i64;

	std::filesystem::path shippedConfig() {
		return test_support::repoRoot() / "assets" / "config";
	}

	/// Draws on a null backend, so the level builds, the upload budget, and the draws run as they do in the game with no
	/// GL context. The viewport holds the whole base at every density.
	class FloorViewsTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((shippedConfig() / "construction").string()));
			const assets::ViewConfigRead read = assets::readViewConfig(shippedConfig(), "rendering/view.xml");
			ASSERT_TRUE(read.config.has_value());
			config = *read.config;
			auto null = std::make_unique<cedar::backend::NullBackend>();
			backend = null.get();
			cedar::Primitives::init(std::move(null), base_shader::source());
			camera.setPosition({8.0F, 4.0F});
		}
		void TearDown() override {
			views.reset(); // its meshes go before the backend does
			cedar::Primitives::shutdown();
			assets::ConstructionRegistry::Get().clear();
		}

		FoundationId foundation(Vec2i64 least, Vec2i64 most, FoundationState state = FoundationState::Built) {
			const construction::CommitResult result =
				world.commitFoundation(geometry::Ring{least, {most.x, least.y}, most, {least.x, most.y}}, "Wood");
			EXPECT_TRUE(result.ok());
			world.setState(result.id, state);
			return result.id;
		}

		/// A 6 by 4 m floor, and two snapped into one 3 m east of it.
		void buildBase() {
			foundation({0, 0}, {6000, 4000});
			foundation({9000, 0}, {13000, 4000});
			foundation({13000, 0}, {16000, 4000});
		}

		void sync() {
			views->sync({
				.world = world,
				.config = config,
				.viewRevision = viewRevision,
				.renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
			});
		}

		/// One frame with the camera at `density` px a metre.
		worldview::FloorViewsReport frame(float density) {
			sync();
			camera.setZoom(density / kBasePixelsPerMeter);
			worldview::UploadBudget uploads;
			views->draw({
				.camera = camera,
				.viewportWidth = 4000,
				.viewportHeight = 4000,
				.pixelsPerMeter = kBasePixelsPerMeter,
				.uploads = uploads,
			});
			return views->report();
		}

		/// Whether any group's reference view draws a vertex in `color`'s red, green, and blue.
		bool drawsColor(const cedar::Color& color) const {
			for (const worldview::FloorView* view : views->views()) {
				for (const cedar::TessellatedMesh& chunk : view->chunks) {
					for (const cedar::Color& drawn : chunk.colors) {
						if (std::abs(drawn.r - color.r) < 1e-4F && std::abs(drawn.g - color.g) < 1e-4F && std::abs(drawn.b - color.b) < 1e-4F) {
							return true;
						}
					}
				}
			}
			return false;
		}

		static constexpr float		  kBasePixelsPerMeter = 8.0F;
		static constexpr cedar::Color kFloor{0xA8 / 255.0F, 0x76 / 255.0F, 0x4B / 255.0F, 1.0F};

		construction::ConstructionWorld		   world;
		assets::ViewConfig					   config;
		std::uint64_t						   viewRevision = 1;
		world::WorldCamera					   camera;
		cedar::backend::NullBackend*		   backend = nullptr;
		std::unique_ptr<worldview::FloorViews> views = std::make_unique<worldview::FloorViews>();
	};

	TEST_F(FloorViewsTest, UnchangedBaseRebuildsNothing) {
		buildBase();
		sync();
		const worldview::FloorViewsReport first = views->report();
		ASSERT_EQ(first.groups.size(), 2U);
		EXPECT_EQ(first.viewBuilds, 2U);
		EXPECT_FLOAT_EQ(first.lift, 0.0525F);
		EXPECT_EQ(first.groups[0].foundations, 1U);
		EXPECT_EQ(first.groups[0].level, 24.0F);
		EXPECT_EQ(first.groups[0].faceEdges, 1U);
		EXPECT_EQ(first.groups[0].seams, 0U);
		EXPECT_GT(first.groups[0].joints, 15U);
		EXPECT_EQ(first.groups[1].foundations, 2U);
		EXPECT_EQ(first.groups[1].seams, 1U);
		EXPECT_EQ(first.groups[1].faceEdges, 1U) << "the two south edges are one line";
		for (int frames = 0; frames < 3; ++frames) {
			frame(24.0F);
		}
		EXPECT_EQ(views->report().viewBuilds, 2U);
		EXPECT_EQ(views->report().chunksDrawn, 2U);
		EXPECT_EQ(views->report().groups[0].viewsResident, 1U);
	}

	TEST_F(FloorViewsTest, OnlyTheChangedGroupRebuilds) {
		buildBase();
		// A blueprint 3 m south of the first floor is no floor until it is built, and then it is a group of its own.
		const FoundationId blueprint = foundation({0, 7000}, {6000, 11000}, FoundationState::Blueprint);
		sync();
		EXPECT_EQ(views->report().groups.size(), 2U);
		EXPECT_EQ(views->report().viewBuilds, 2U);
		world.setState(blueprint, FoundationState::Built);
		sync();
		EXPECT_EQ(views->report().groups.size(), 3U);
		EXPECT_EQ(views->report().viewBuilds, 3U);

		// One built against a group changes that group alone.
		foundation({16000, 0}, {19000, 4000});
		sync();
		ASSERT_EQ(views->report().groups.size(), 3U);
		EXPECT_EQ(views->report().viewBuilds, 4U);
		EXPECT_EQ(views->report().groups[1].foundations, 3U);
	}

	TEST_F(FloorViewsTest, WallViewSwitchRebuildsNoFloor) {
		buildBase();
		const construction::SegmentCommitResult wall =
			world.commitSegment({0, 0}, {6000, 0}, "Wood", "Standard", construction::kInvalidFoundation, world.version());
		ASSERT_TRUE(wall.ok());
		world.setSegmentState(wall.id, FoundationState::Built);
		worldview::WallViews walls;
		const auto			 syncWalls = [&](worldview::WallLook look) {
			  walls.sync({
				  .world = world,
				  .config = config,
				  .viewRevision = viewRevision,
				  .renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
				  .look = look,
			  });
		};
		syncWalls(worldview::WallLook::ShortWalls);
		frame(24.0F);
		const std::uint64_t wallBuilds = walls.report().viewBuilds;
		syncWalls(worldview::WallLook::FullHeight);
		const worldview::FloorViewsReport after = frame(24.0F);
		EXPECT_GT(walls.report().viewBuilds, wallBuilds) << "the wall's view is another at full height";
		EXPECT_EQ(after.viewBuilds, 2U);
		EXPECT_EQ(after.chunksDrawn, 2U);
	}

	TEST_F(FloorViewsTest, PatternReloadRebuildsEveryGroup) {
		buildBase();
		frame(24.0F);
		ASSERT_TRUE(drawsColor(kFloor));

		test_support::TempFolder temporary{"floor-views-reload"};
		std::ifstream			 shipped(shippedConfig() / "construction" / "materials.xml");
		std::string				 text{std::istreambuf_iterator<char>(shipped), std::istreambuf_iterator<char>()};
		const std::string		 floor = "#A8764BFF";
		const std::size_t		 at = text.find(floor);
		ASSERT_NE(at, std::string::npos);
		text.replace(at, floor.size(), "#3060C0FF");
		std::ofstream(temporary.path() / "materials.xml") << text;
		const assets::PatternsLoad load = assets::ConstructionRegistry::Get().loadPatterns((temporary.path() / "materials.xml").string());
		ASSERT_TRUE(load.applied());
		EXPECT_EQ(load.changed, std::vector<std::string>{"Wood floor palette"});

		const worldview::FloorViewsReport reloaded = frame(24.0F);
		EXPECT_EQ(reloaded.viewBuilds, 4U);
		EXPECT_EQ(reloaded.chunksDrawn, 2U);
		EXPECT_TRUE(drawsColor({0x30 / 255.0F, 0x60 / 255.0F, 0xC0 / 255.0F, 1.0F}));
		EXPECT_FALSE(drawsColor(kFloor));
		// A foundation keeps its board direction through a reload.
		EXPECT_EQ(world.foundations().front().floorDirection.y, 0);
	}

	// The floors draw at once, so whatever the committed pass queues after them lands over them at its flush.
	TEST_F(FloorViewsTest, DrawsBeforeTheCommittedPass) {
		buildBase();
		const std::size_t before = backend->draws().size();
		const worldview::FloorViewsReport drawn = frame(24.0F);
		const std::size_t floorsDrawn = backend->draws().size();
		EXPECT_EQ(drawn.chunksDrawn, 2U);
		EXPECT_EQ(floorsDrawn - before, 2U) << "one draw a chunk, with no flush";

		const cedar::Vec2	corners[3] = {{0.0F, 0.0F}, {10.0F, 0.0F}, {0.0F, 10.0F}};
		const std::uint16_t indices[3] = {0, 1, 2};
		cedar::Primitives::drawTriangles({
			.vertices = corners,
			.indices = indices,
			.vertexCount = 3,
			.indexCount = 3,
			.color = {1.0F, 1.0F, 1.0F, 1.0F},
			.id = "committed_pass",
			.key = 50,
		});
		EXPECT_EQ(backend->draws().size(), floorsDrawn) << "a batched primitive waits for the flush";
		cedar::Primitives::flush();
		EXPECT_GT(backend->draws().size(), floorsDrawn);
	}

	// The reference level is built on this thread in the frame a floor appears and draws in it; the camera's level is
	// built off it and draws from the frame it is uploaded, and goes when nothing has drawn it for kEvictAfterFrames.
	TEST_F(FloorViewsTest, CameraLevelArrivesAndIsReleased) {
		buildBase();
		const worldview::FloorViewsReport asking = frame(160.0F);
		EXPECT_EQ(asking.viewBuilds, 2U);
		EXPECT_EQ(asking.chunksDrawn, 2U);
		for (const worldview::FloorGroupReport& group : asking.groups) {
			EXPECT_EQ(group.level, 24.0F);
		}
		worldview::FloorViewsReport arrived;
		for (int waited = 0; waited < 5000; ++waited) {
			arrived = frame(160.0F);
			EXPECT_EQ(arrived.chunksDrawn, 2U);
			if (arrived.levelBuilds == 2 && arrived.groups[0].level == 160.0F && arrived.groups[1].level == 160.0F) {
				break;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		ASSERT_EQ(arrived.levelBuilds, 2U);
		for (const worldview::FloorGroupReport& group : arrived.groups) {
			EXPECT_EQ(group.level, 160.0F);
			EXPECT_EQ(group.viewsResident, 2U);
			EXPECT_GT(group.joints, 15U);
		}
		EXPECT_EQ(arrived.viewBuilds, 2U);

		worldview::FloorViewsReport away;
		for (std::uint64_t frames = 0; frames <= worldview::kEvictAfterFrames; ++frames) {
			away = frame(24.0F);
		}
		for (const worldview::FloorGroupReport& group : away.groups) {
			EXPECT_EQ(group.level, 24.0F);
			EXPECT_EQ(group.viewsResident, 1U);
		}
		EXPECT_EQ(away.viewBuilds, 2U);
	}

} // namespace
