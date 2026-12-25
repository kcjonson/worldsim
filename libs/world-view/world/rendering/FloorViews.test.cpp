#include "world/rendering/FloorViews.h"
#include <construction/ConstructionPoints.test.h>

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
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {

	// Places in these tests are metres from the landing.
	const world::WorldPoint kLanding = world::test::earthOrigin();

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
			camera.setCenter(kLanding + glm::vec2(8.0F, 4.0F));
		}
		void TearDown() override {
			views.reset(); // its meshes go before the backend does
			cedar::Primitives::shutdown();
			assets::ConstructionRegistry::Get().clear();
		}

		FoundationId foundation(Vec2i64 least, Vec2i64 most, FoundationState state = FoundationState::Built) {
			const construction::CommitResult result =
				world.commitFoundation(construction::test::points(geometry::Ring{least, {most.x, least.y}, most, {least.x, most.y}}), "Wood");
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
				.patternRevision = assets::ConstructionRegistry::Get().floorPatternRevision(),
			});
		}

		/// One frame with the camera at `density` px a metre, as the renderer runs it: the floors draw, the renderers
		/// after them spend `othersSpend` vertices of the frame's uploads, and in a frame the floors do not spend
		/// first they take what is left.
		worldview::FloorViewsReport frame(float density, bool uploadsFirst = true, std::size_t othersSpend = 0) {
			sync();
			camera.setZoom(density / kBasePixelsPerMeter);
			worldview::UploadBudget uploads;
			const assets::RenderFrame renderFrame(camera, 4000, 4000, kBasePixelsPerMeter);
			views->draw({
				.frame = renderFrame,
				.uploads = uploads,
				.uploadsFirst = uploadsFirst,
			});
			if (othersSpend > 0) {
				(void)uploads.take(othersSpend);
			}
			if (!uploadsFirst) {
				views->uploadBuilt(uploads);
			}
			return views->report();
		}

		/// Frames at the reference density until `builds` reference views have been built, each frame drawing
		/// `chunks` chunks meanwhile.
		worldview::FloorViewsReport framesUntilBuilt(std::uint64_t builds, std::uint32_t chunks) {
			worldview::FloorViewsReport report;
			for (int waited = 0; waited < 5000; ++waited) {
				report = frame(24.0F);
				EXPECT_EQ(report.chunksDrawn, chunks);
				if (report.viewBuilds >= builds) {
					break;
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			return report;
		}

		/// Whether every member of every group is built in `color`'s red, green, and blue.
		bool floorsAre(const cedar::Color& color) const {
			for (const std::vector<cedar::Color>& group : views->memberColors()) {
				for (const cedar::Color& member : group) {
					if (std::abs(member.r - color.r) > 1e-4F || std::abs(member.g - color.g) > 1e-4F || std::abs(member.b - color.b) > 1e-4F) {
						return false;
					}
				}
			}
			return true;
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
		EXPECT_EQ(views->report().viewBuilds, 0U) << "a view is built in the frame the camera first sees its floor";
		const worldview::FloorViewsReport first = frame(24.0F);
		ASSERT_EQ(first.groups.size(), 2U);
		EXPECT_EQ(first.viewBuilds, 2U);
		EXPECT_EQ(first.chunksDrawn, 2U);
		EXPECT_EQ(first.groupings, 1U);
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
		EXPECT_EQ(views->report().groupings, 1U);
	}

	TEST_F(FloorViewsTest, OnlyTheChangedGroupRebuilds) {
		buildBase();
		// A blueprint 3 m south of the first floor is no floor until it is built, and then it is a group of its own.
		const FoundationId blueprint = foundation({0, 7000}, {6000, 11000}, FoundationState::Blueprint);
		frame(24.0F);
		EXPECT_EQ(views->report().groups.size(), 2U);
		EXPECT_EQ(views->report().viewBuilds, 2U);
		EXPECT_EQ(views->report().groupings, 1U);

		// A wall, and a blueprint's new shape, move the world's version and no built floor: nothing is grouped again.
		const std::uint64_t					   before = world.version();
		const construction::SegmentCommitResult wall =
			world.commitSegment(construction::test::at({0, 0}), construction::test::at({6000, 0}), "Wood", "Standard", construction::kInvalidFoundation, world.version());
		ASSERT_TRUE(wall.ok());
		ASSERT_EQ(world.reshapeFoundation(blueprint, construction::test::points(geometry::Ring{{0, 7000}, {6000, 7000}, {6000, 12000}, {0, 12000}})), construction::CommitStatus::Ok);
		ASSERT_GT(world.version(), before);
		frame(24.0F);
		EXPECT_EQ(views->report().groupings, 1U);
		EXPECT_EQ(views->report().viewBuilds, 2U);

		world.setState(blueprint, FoundationState::Built);
		frame(24.0F);
		EXPECT_EQ(views->report().groups.size(), 3U);
		EXPECT_EQ(views->report().viewBuilds, 3U);
		EXPECT_EQ(views->report().groupings, 2U);

		// One built against a group changes that group alone, and the floor is whole in the frame after.
		foundation({16000, 0}, {19000, 4000});
		frame(24.0F);
		ASSERT_EQ(views->report().groups.size(), 3U);
		EXPECT_EQ(views->report().viewBuilds, 4U);
		EXPECT_EQ(views->report().chunksDrawn, 3U);
		EXPECT_EQ(views->report().groups[1].foundations, 3U);
	}

	// A base loaded whole has its views built over frames, kFloorBuildVertexBudget vertices in each, and a foundation
	// built meanwhile is in the frame after it whatever that frame has spent.
	TEST_F(FloorViewsTest, ALoadedBaseBuildsOverFrames) {
		const int columns = 12;
		const int rows = 8;
		for (int row = 0; row < rows; ++row) {
			for (int column = 0; column < columns; ++column) {
				foundation({column * 9000, row * 7000}, {column * 9000 + 6000, row * 7000 + 4000});
			}
		}
		camera.setCenter(kLanding + glm::vec2(54.0F, 28.0F));
		const worldview::FloorViewsReport loaded = frame(24.0F);
		ASSERT_EQ(loaded.groups.size(), 96U);
		EXPECT_GT(loaded.viewBuilds, 0U);
		EXPECT_LT(loaded.viewBuilds, 48U) << "a floor here is about 450 vertices, and a frame builds 16,384";
		EXPECT_EQ(loaded.chunksDrawn, loaded.viewBuilds);

		foundation({108000, 0}, {114000, 4000});
		const worldview::FloorViewsReport next = frame(24.0F);
		ASSERT_EQ(next.groups.size(), 97U);
		EXPECT_EQ(next.groups.back().chunks, 1U) << "the one just built";
		EXPECT_EQ(next.groups[95].chunks, 0U) << "the last of the loaded base waits its turn";

		worldview::FloorViewsReport whole;
		for (int frames = 0; frames < 40 && whole.viewBuilds < 97; ++frames) {
			whole = frame(24.0F);
		}
		EXPECT_EQ(whole.viewBuilds, 97U);
		EXPECT_EQ(whole.chunksDrawn, 97U);
	}

	TEST_F(FloorViewsTest, WallViewSwitchRebuildsNoFloor) {
		buildBase();
		const construction::SegmentCommitResult wall =
			world.commitSegment(construction::test::at({0, 0}), construction::test::at({6000, 0}), "Wood", "Standard", construction::kInvalidFoundation, world.version());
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
		EXPECT_EQ(after.groupings, 1U);
	}

	// A floor pattern's reload: every floor's view is built again off this thread while the one it had draws on, and
	// no wall's view is.
	TEST_F(FloorViewsTest, PatternReloadRebuildsEveryGroup) {
		buildBase();
		const construction::SegmentCommitResult wall =
			world.commitSegment(construction::test::at({0, 0}), construction::test::at({6000, 0}), "Wood", "Standard", construction::kInvalidFoundation, world.version());
		ASSERT_TRUE(wall.ok());
		world.setSegmentState(wall.id, FoundationState::Built);
		worldview::WallViews walls;
		const auto			 syncWalls = [&] {
			  walls.sync({
				  .world = world,
				  .config = config,
				  .viewRevision = viewRevision,
				  .renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
				  .look = worldview::WallLook::ShortWalls,
			  });
		};
		syncWalls();
		const std::uint64_t wallBuilds = walls.report().viewBuilds;
		frame(24.0F);
		ASSERT_TRUE(floorsAre(kFloor));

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

		const worldview::FloorViewsReport reloaded = framesUntilBuilt(4, 2);
		EXPECT_EQ(reloaded.viewBuilds, 4U);
		EXPECT_EQ(reloaded.groupings, 1U);
		EXPECT_TRUE(floorsAre({0x30 / 255.0F, 0x60 / 255.0F, 0xC0 / 255.0F, 1.0F}));
		syncWalls();
		EXPECT_EQ(walls.report().viewBuilds, wallBuilds) << "a floor's colour is in no wall's key";
		// A foundation keeps its board direction through a reload.
		EXPECT_EQ(world.foundations().front().floorDirection.y, 0);
	}

	// A rebuild that fails off this thread leaves the floor drawing the view it had, and is not asked for again
	// until the view is keyed anew.
	TEST_F(FloorViewsTest, AFailedRebuildKeepsTheFloor) {
		struct Builds {
			std::atomic<bool> failing{false};
			std::atomic<int>  asked{0};
		};
		const auto builds = std::make_shared<Builds>();
		views = std::make_unique<worldview::FloorViews>([builds](const worldview::FloorViewKey& key) -> std::optional<worldview::FloorView> {
			++builds->asked;
			if (builds->failing) {
				return std::nullopt;
			}
			worldview::FloorBuild build = *key.snapshot;
			build.pixelsPerMeter = key.pixelsPerMeter;
			return worldview::buildFloorView(build);
		});
		buildBase();
		frame(24.0F);
		ASSERT_EQ(views->report().viewBuilds, 2U);

		builds->failing = true;
		++viewRevision; // as a view config's reload keys every view anew
		for (int waited = 0; waited < 5000 && builds->asked < 2; ++waited) {
			EXPECT_EQ(frame(24.0F).chunksDrawn, 2U);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		ASSERT_EQ(builds->asked.load(), 2);
		for (int frames = 0; frames < 50; ++frames) {
			const worldview::FloorViewsReport kept = frame(24.0F);
			EXPECT_EQ(kept.chunksDrawn, 2U) << "each floor draws the view it had";
			EXPECT_EQ(kept.groups[0].viewsResident, 1U);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		EXPECT_EQ(builds->asked.load(), 2) << "a build that failed is not asked for again under its key";
		EXPECT_EQ(views->report().viewBuilds, 2U);

		builds->failing = false;
		++viewRevision;
		EXPECT_EQ(framesUntilBuilt(4, 2).viewBuilds, 4U);
	}

	// A view config's reload that deepens the face reach gives a floor other neighbours and so another shape. Its
	// foundations are as they were, so it is the group it was: the view it had draws until the builder's takes its
	// place, and nothing is built on this thread.
	TEST_F(FloorViewsTest, AReachChangeKeepsEveryFloorDrawn) {
		foundation({0, 0}, {6000, 4000});
		foundation({0, 4100}, {6000, 8100}); // 0.1 m south, past the 63 mm the faces reach
		const worldview::FloorViewsReport first = frame(24.0F);
		ASSERT_EQ(first.groups.size(), 2U);
		ASSERT_EQ(first.viewBuilds, 2U);

		config.heightRatio = 1.0F; // the step shows its whole 0.15 m, and the south floor is within the north one's reach
		++viewRevision;
		const worldview::FloorViewsReport reloaded = frame(24.0F);
		ASSERT_EQ(reloaded.groups.size(), 2U);
		EXPECT_EQ(reloaded.groupings, 2U);
		EXPECT_EQ(reloaded.viewBuilds, 2U) << "nothing is built on this thread";
		EXPECT_EQ(reloaded.chunksDrawn, 2U) << "each floor draws the view it had";
		const worldview::FloorViewsReport rebuilt = framesUntilBuilt(4, 2);
		EXPECT_EQ(rebuilt.viewBuilds, 4U);
		EXPECT_FLOAT_EQ(rebuilt.lift, 0.15F);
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

	// Floors draw before walls. In a frame the walls spend the uploads first, a floor view the builder has finished
	// waits; in a frame the floors do, it is uploaded and drawn.
	TEST_F(FloorViewsTest, UploadsWaitTheirTurn) {
		buildBase();
		frame(24.0F);
		worldview::FloorViewsReport waiting;
		for (int waited = 0; waited < 5000 && waiting.levelBuilds < 2; ++waited) {
			waiting = frame(160.0F, false, worldview::kUploadVertexBudget);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		ASSERT_EQ(waiting.levelBuilds, 2U);
		waiting = frame(160.0F, false, worldview::kUploadVertexBudget);
		for (const worldview::FloorGroupReport& group : waiting.groups) {
			EXPECT_EQ(group.level, 24.0F);
			EXPECT_EQ(group.viewsResident, 1U);
		}
		const worldview::FloorViewsReport turn = frame(160.0F, true, worldview::kUploadVertexBudget);
		for (const worldview::FloorGroupReport& group : turn.groups) {
			EXPECT_EQ(group.level, 160.0F);
			EXPECT_EQ(group.viewsResident, 2U);
		}
	}

} // namespace
