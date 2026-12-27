#include "world/rendering/WallViews.h"
#include <construction/ConstructionPoints.test.h>

#include "BaseShader.h"
#include "world/rendering/Buildings.h"
#include "world/rendering/RenderBudgets.h"
#include "world/rendering/TurnedView.test.h"

#include <assets/ConstructionRegistry.h>
#include <assets/FaceTone.h>
#include <assets/ViewConfig.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/graphics/Rect.h>
#include <cedar/primitives/Primitives.h>
#include <construction/ConstructionWorld.h>
#include <core/Vec2i64.h>
#include <ecs/EntityID.h>
#include <ecs/PlaceRounding.test.h>
#include <ecs/World.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/systems/DoorSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/DrawBound.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/RenderContext.h>
#include <assets/placement/WorldDepthSort.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace {

	// Places in these tests are metres from the landing.
	const world::WorldPoint kLanding = ecs::test::kLanding;

	using geometry::Vec2i64;

	/// Whether `done` comes true within a time no working machine needs, asked every millisecond.
	template <typename Done>
	bool waitFor(Done done) {
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(1);
		while (!done()) {
			if (std::chrono::steady_clock::now() > deadline) {
				return false;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return true;
	}

	std::filesystem::path shippedConfig() {
		return test_support::repoRoot() / "assets" / "config";
	}

	class WallViewsTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((shippedConfig() / "construction").string()));
			const assets::ViewConfigRead read = assets::readViewConfig(shippedConfig(), "rendering/view.xml");
			ASSERT_TRUE(read.config.has_value());
			config = *read.config;
		}
		void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

		/// A built room with a built window in its south wall, and a built wall standing alone east of it.
		void buildBase() {
			const Vec2i64 corners[] = {{0, 0}, {4000, 0}, {4000, 3000}, {0, 3000}};
			std::vector<construction::SegmentId> room;
			for (std::size_t corner = 0; corner < 4; ++corner) {
				room.push_back(wall(corners[corner], corners[(corner + 1) % 4]));
			}
			const construction::OpeningId window = world.addOpening(room[2], 0.5F, "Window", "Wood", "Regular");
			ASSERT_NE(window, construction::kInvalidOpening);
			world.setOpeningState(window, construction::FoundationState::Built);
			wall({8000, 0}, {8000, 4000});
		}

		construction::SegmentId wall(Vec2i64 from, Vec2i64 to, construction::FoundationState state = construction::FoundationState::Built) {
			return wall(construction::test::landingFrame(), from, to, state);
		}
		construction::SegmentId
		wall(const world::Frame& frame, Vec2i64 from, Vec2i64 to, construction::FoundationState state = construction::FoundationState::Built) {
			const construction::SegmentCommitResult result =
				world.commitSegment(frame, from, to, "Wood", "Standard", construction::kInvalidFoundation, world.version());
			EXPECT_TRUE(result.ok());
			world.setSegmentState(result.id, state);
			return result.id;
		}

		void sync(const assets::RenderFrame* frame = nullptr) {
			views->sync({
				.world = world,
				.entities = worked,
				.config = config,
				.viewRevision = viewRevision,
				.renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
				.look = look,
				.frame = frame,
			});
		}

		/// Syncs until every graph's reference view has caught up with its walls' steps. A step's view is built off this
		/// thread, and the builder starts what a frame's end has kept.
		void settle() {
			const bool arrived = waitFor([&] {
				sync();
				if (views->report().stepsBehind == 0) {
					return true;
				}
				views->endFrame();
				return false;
			});
			EXPECT_TRUE(arrived) << "a step's view never arrived";
		}

		/// Whether a view draws a vertex in `color`'s red, green, and blue.
		static bool drawsColor(const worldview::WallView& view, const cedar::Color& color) {
			for (const worldview::WallViewChunk& chunk : view.chunks) {
				for (const cedar::Color& drawn : chunk.mesh.colors) {
					if (std::abs(drawn.r - color.r) < 1e-4F && std::abs(drawn.g - color.g) < 1e-4F && std::abs(drawn.b - color.b) < 1e-4F) {
						return true;
					}
				}
			}
			return false;
		}

		/// Whether any view draws a vertex in `color`'s red, green, and blue.
		bool drawsColor(const cedar::Color& color) const {
			const std::vector<const worldview::WallView*> held = views->views();
			return std::any_of(held.begin(), held.end(), [&](const worldview::WallView* view) { return drawsColor(*view, color); });
		}

		/// The x extent of the lone north-south wall's east face, the last view, drawn in its face tone.
		float eastStripWidth() const {
			const float				 tone = assets::faceTone({1.0F, 0.0F}, config);
			const worldview::WallView* lone = views->views().back();
			float					 minX = std::numeric_limits<float>::max();
			float					 maxX = std::numeric_limits<float>::lowest();
			for (const worldview::WallViewChunk& chunk : lone->chunks) {
				for (std::size_t index = 0; index < chunk.mesh.vertices.size(); ++index) {
					const cedar::Color& color = chunk.mesh.colors[index];
					if (std::abs(color.r - kWallRed * tone) < 1e-4F) {
						minX = std::min(minX, chunk.mesh.vertices[index].x);
						maxX = std::max(maxX, chunk.mesh.vertices[index].x);
					}
				}
			}
			return maxX - minX;
		}

		static constexpr float kWallRed = 200.0F / 255.0F; // the front of Wood's palette, #C8915A

		/// Each graph's vertices in a view built at `density` under `with`, uncut, in shape order.
		std::vector<std::uint32_t> vertexCountsAt(float density, assets::ViewConfig with) const {
			with.walls.detailLevels = {density};
			worldview::WallViews measured(kUncut, worldview::kWallChunkVertexLimit);
			measured.sync({
				.world = world,
				.config = with,
				.viewRevision = viewRevision,
				.renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
			});
			std::vector<std::uint32_t> counts;
			for (const worldview::WallView* view : measured.views()) {
				counts.push_back(view->vertexCount);
			}
			return counts;
		}

		static constexpr std::uint32_t kUncut = std::numeric_limits<std::uint32_t>::max();

		construction::ConstructionWorld		  world;
		/// The entities the walls' work and their doors are read from, where a test has any.
		ecs::World*							  worked = nullptr;
		assets::ViewConfig					  config;
		std::uint64_t						  viewRevision = 1;
		worldview::WallLook					  look = worldview::WallLook::ShortWalls;
		std::unique_ptr<worldview::WallViews> views = std::make_unique<worldview::WallViews>();
	};

	/// Draws on a null backend, so the level builds, the upload budget, and the release run as they do in the game with
	/// no GL context. The viewport holds the whole base at every density.
	class WallLevelsTest : public WallViewsTest {
	  protected:
		void SetUp() override {
			WallViewsTest::SetUp();
			auto null = std::make_unique<cedar::backend::NullBackend>();
			backend = null.get();
			cedar::Primitives::init(std::move(null), base_shader::source());
			camera.setCenter(kLanding + glm::vec2(4.0F, 2.0F));
		}
		void TearDown() override {
			views.reset(); // its meshes go before the backend does
			cedar::Primitives::shutdown();
			WallViewsTest::TearDown();
		}

		/// One frame with the camera at `density` px a metre. `spent` is a frame in which another renderer took the
		/// whole upload budget first.
		worldview::WallViewsReport frame(float density, bool spent = false) {
			camera.setZoom(density / kBasePixelsPerMeter);
			const assets::RenderFrame renderFrame(camera, viewportPixels, viewportPixels, kBasePixelsPerMeter);
			sync(&renderFrame);
			worldview::UploadBudget uploads;
			if (spent) {
				EXPECT_TRUE(uploads.take(worldview::kUploadVertexBudget));
			}
			const std::span<const assets::WallStretch>				stretches = views->beginFrame({
				.frame = renderFrame,
				.uploads = uploads,
			});
			graphsInView = stretches.size();
			gathered.clear();
			// Kept in metres from the landing, where the tests' walls and camera are: each stretch is measured from its graph's chunk.
			for (const assets::WallStretch& stretch : stretches) {
				const glm::vec2 toLanding = stretch.origin - renderFrame.meters(kLanding);
				for (assets::Upright upright : stretch.uprights) {
					upright.position += toLanding;
					upright.anchorY += toLanding.y;
					gathered.push_back(upright);
				}
			}
			// Every strip that draws something, one draw each, as the depth-sorted pass draws them.
			const cedar::Primitives::WorldCamera drawCamera = renderFrame.camera();
			for (const assets::WallStretch& stretch : stretches) {
				for (const assets::Upright& upright : stretch.uprights) {
					if (views->strip(upright.wallGraph, upright.strip) != nullptr) {
						views->drawStrips(upright.wallGraph, upright.strip, 1, drawCamera, stretch.origin + upright.position);
					}
				}
			}
			views->endFrame();
			return views->report();
		}

		/// Frames at `density` until `done` says so of a frame's report, each graph drawing one view in every frame on
		/// the way: the reference level's or the camera's.
		template <typename Done>
		worldview::WallViewsReport framesUntil(float density, bool spent, Done done) {
			worldview::WallViewsReport report;
			const bool arrived = waitFor([&] {
				report = frame(density, spent);
				EXPECT_EQ(report.chunksDrawn, report.graphs.size());
				for (const worldview::WallGraphReport& graph : report.graphs) {
					EXPECT_TRUE(graph.level == referenceDensity || graph.level == report.level) << graph.level;
				}
				return done(report);
			});
			EXPECT_TRUE(arrived) << "the level never arrived";
			return report;
		}

		static std::size_t residentAt(const worldview::WallViewsReport& report, float density) {
			for (const worldview::WallLevelReport& level : report.levels) {
				if (level.pixelsPerMeter == density) {
					return level.viewsResident;
				}
			}
			return 0;
		}

		static constexpr float kBasePixelsPerMeter = 8.0F;

		/// What the camera shows, in metres from the landing, where the walls are held.
		[[nodiscard]] cedar::Rect visibleRect() const {
			const world::GroundBox box = camera.visibleGround(viewportPixels, viewportPixels, kBasePixelsPerMeter).boxFrom(kLanding);
			const glm::vec2		   low(box.low);
			const glm::vec2		   size(box.size);
			return {low.x, low.y, size.x, size.y};
		}

		cedar::backend::NullBackend* backend = nullptr;
		world::WorldCamera			 camera;
		/// The density of the reference level of the list in use.
		float referenceDensity = 24.0F;
		int	  viewportPixels = 4000;
		/// Graphs the last frame's camera saw a strip of, and the strips the frame put in the stream.
		std::size_t					 graphsInView = 0;
		std::vector<assets::Upright> gathered;
	};

	TEST_F(WallViewsTest, UnchangedBaseRebuildsNothing) {
		buildBase();
		sync();
		const worldview::WallViewsReport first = views->report();
		ASSERT_EQ(first.graphs.size(), 2U);
		EXPECT_EQ(first.viewBuilds, 2U);
		EXPECT_EQ(first.viewKeys, 2U);
		for (int frame = 0; frame < 3; ++frame) {
			sync();
		}
		// At rest a frame computes nothing: no key, no build (section 9).
		EXPECT_EQ(views->report().viewBuilds, 2U);
		EXPECT_EQ(views->report().viewKeys, 2U);
	}

	TEST_F(WallViewsTest, UnchangedGraphKeepsItsViewWhenAnotherChanges) {
		buildBase();
		sync();
		wall({12000, 0}, {12000, 4000});
		sync();
		EXPECT_EQ(views->report().graphs.size(), 3U);
		EXPECT_EQ(views->report().viewBuilds, 3U);
	}

	// Section 5.6: a wall stands as far as its blueprint's work has gone, in steps of the height step. Work within a
	// step keys and builds nothing; a step rebuilds its own graph's view and no other, off this thread (section 9),
	// the view that stands drawing until it arrives. A blueprint taken down again loses its wireframe.
	TEST_F(WallViewsTest, ProgressStepRebuildsOneGraph) {
		buildBase();
		const construction::SegmentId planned = wall({12000, 0}, {12000, 4000}, construction::FoundationState::Blueprint);
		ecs::World					  entities;
		const ecs::EntityID			  entity = entities.createEntity();
		ecs::StructureBlueprint&	  work = entities.addComponent<ecs::StructureBlueprint>(entity);
		work.phase = ecs::StructureBlueprint::BuildPhase::UnderConstruction;
		work.workTotal = 100.0F;
		ASSERT_TRUE(world.setSegmentEntity(planned, entity));
		worked = &entities;
		sync();
		ASSERT_EQ(views->report().graphs.size(), 3U);
		EXPECT_EQ(views->report().viewBuilds, 3U);
		EXPECT_EQ(views->report().fullHeightSteps, 50U);
		EXPECT_EQ(views->report().graphs.back().heightSteps, std::vector<std::uint16_t>{0});
		const cedar::Color cap{kWallRed, 145.0F / 255.0F, 90.0F / 255.0F, 1.0F};
		EXPECT_FALSE(drawsColor(*views->views().back(), cap)) << "a blueprint with no work done is its wireframe alone";

		work.workDone = 0.9F; // under half of a step's 2
		sync();
		EXPECT_EQ(views->report().viewBuilds, 3U);
		EXPECT_EQ(views->report().viewKeys, 3U);

		// The step's view is the builder's to build: this thread keys the graph and goes on drawing the view that stands.
		work.workDone = 50.0F;
		sync();
		EXPECT_EQ(views->report().viewBuilds, 3U);
		EXPECT_EQ(views->report().stepsBehind, 1U);
		EXPECT_FALSE(drawsColor(*views->views().back(), cap));
		settle();
		EXPECT_EQ(views->report().viewBuilds, 4U);
		EXPECT_EQ(views->report().viewKeys, 4U);
		EXPECT_EQ(views->report().graphs.back().heightSteps, std::vector<std::uint16_t>{25});
		EXPECT_EQ(views->report().graphs.front().heightSteps, std::vector<std::uint16_t>(4, 50));
		EXPECT_TRUE(drawsColor(*views->views().back(), cap));
		for (int frame = 0; frame < 3; ++frame) {
			sync();
		}
		EXPECT_EQ(views->report().viewBuilds, 4U);
		EXPECT_EQ(views->report().viewKeys, 4U);

		// Section 7.8: the blueprint ordered taken down again stands as it stood, with no wireframe, and runs down.
		const assets::StyleColor& line = assets::ConstructionRegistry::Get().rendering().blueprint.lineColor;
		const cedar::Color		  wireframe{line.r, line.g, line.b, 1.0F};
		EXPECT_TRUE(drawsColor(*views->views().back(), wireframe));
		work.demolishing = true;
		settle();
		EXPECT_EQ(views->report().viewBuilds, 5U);
		EXPECT_EQ(views->report().graphs.back().heightSteps, std::vector<std::uint16_t>{25});
		EXPECT_TRUE(drawsColor(*views->views().back(), cap));
		EXPECT_FALSE(drawsColor(*views->views().back(), wireframe));
		work.workDone = 20.0F;
		settle();
		EXPECT_EQ(views->report().graphs.back().heightSteps, std::vector<std::uint16_t>{10});
		EXPECT_FALSE(drawsColor(*views->views().back(), wireframe));
	}

	// Section 5.6: a built wall stands whole under a demolition order until the work on it begins, then runs down as
	// the work in it does, with no wireframe, to nothing.
	TEST_F(WallViewsTest, TeardownRunsDown) {
		const construction::SegmentId standing = wall({0, 0}, {4000, 0});
		ecs::World					  entities;
		const ecs::EntityID			  entity = entities.createEntity();
		ecs::StructureBlueprint&	  work = entities.addComponent<ecs::StructureBlueprint>(entity);
		work.phase = ecs::StructureBlueprint::BuildPhase::Complete;
		work.workTotal = 100.0F;
		work.workDone = 100.0F;
		ASSERT_TRUE(world.setSegmentEntity(standing, entity));
		worked = &entities;
		sync();
		EXPECT_EQ(views->report().graphs.front().heightSteps, std::vector<std::uint16_t>{50});
		// The highest thing a view draws, as far up the screen as it reaches.
		const auto topOf = [](const worldview::WallView& view) {
			float top = std::numeric_limits<float>::max();
			for (const worldview::WallViewChunk& chunk : view.chunks) {
				for (const cedar::Vec2& vertex : chunk.mesh.vertices) {
					top = std::min(top, vertex.y);
				}
			}
			return top;
		};
		const float wholeTop = topOf(*views->views().front());
		const assets::StyleColor& line = assets::ConstructionRegistry::Get().rendering().blueprint.lineColor;
		const cedar::Color		  wireframe{line.r, line.g, line.b, 1.0F};

		work.demolishing = true;
		work.workDone = 40.0F; // the order's own count, before any work on the wall
		sync();
		EXPECT_EQ(views->report().graphs.front().heightSteps, std::vector<std::uint16_t>{50});
		EXPECT_EQ(views->report().viewBuilds, 1U);

		work.teardownBegun = true;
		settle();
		EXPECT_EQ(views->report().graphs.front().heightSteps, std::vector<std::uint16_t>{20});
		EXPECT_EQ(views->report().viewBuilds, 2U);
		// A whole Standard wall's cap reaches 0.16 m up the screen from its north edge, and at 20 steps of 50, 0.064 m.
		EXPECT_NEAR(topOf(*views->views().front()) - wholeTop, 0.096F, 0.01F);
		EXPECT_FALSE(drawsColor(*views->views().front(), wireframe));

		work.workDone = 0.0F;
		settle();
		EXPECT_EQ(views->report().graphs.front().heightSteps, std::vector<std::uint16_t>{0});
		EXPECT_EQ(views->views().front()->vertexCount, 0U);
	}

	// A taper change and a glass colour change each reach the views through one reload: every view is replaced, and none
	// is left at the old revisions.
	TEST_F(WallViewsTest, ConfigReloadRebuildsWithoutStaleViews) {
		buildBase();
		sync();
		const float stripBefore = eastStripWidth();

		config.walls.taperFraction = 0.35F;
		++viewRevision;
		test_support::TempFolder temporary{"wall-views-reload"};
		std::ifstream			 shipped(shippedConfig() / "construction" / "rendering.xml");
		std::string				 text{std::istreambuf_iterator<char>(shipped), std::istreambuf_iterator<char>()};
		const std::string		 glass = "<glassColor>#8FCCF2B8</glassColor>";
		const std::size_t		 at = text.find(glass);
		ASSERT_NE(at, std::string::npos);
		text.replace(at, glass.size(), "<glassColor>#FF0000FF</glassColor>");
		std::ofstream(temporary.path() / "rendering.xml") << text;
		ASSERT_TRUE(assets::ConstructionRegistry::Get().loadRendering((temporary.path() / "rendering.xml").string()).applied());

		EXPECT_FALSE(drawsColor({1.0F, 0.0F, 0.0F, 1.0F}));
		sync();
		EXPECT_EQ(views->report().viewBuilds, 4U);
		for (const auto& [view, rendering] : views->viewRevisions()) {
			EXPECT_EQ(view, viewRevision);
			EXPECT_EQ(rendering, assets::ConstructionRegistry::Get().renderingRevision());
		}
		EXPECT_TRUE(drawsColor({1.0F, 0.0F, 0.0F, 1.0F}));
		// The lone wall's east face, held at a pixel before, is its taper wide now: 0.35 of 0.2 m.
		EXPECT_NEAR(stripBefore, 1.0F / 24.0F, 0.0005F);
		EXPECT_NEAR(eastStripWidth(), 0.07F, 0.0005F);
		EXPECT_FALSE(drawsColor({0x8F / 255.0F, 0xCC / 255.0F, 0xF2 / 255.0F, 1.0F}));
	}


	// Section 9: the reference level builds on this thread in the frame a wall appears; another level is built off it
	// the first time the camera's density picks it, and until it is uploaded each graph draws its reference view, once.
	TEST_F(WallLevelsTest, FinerLevelBuildsOffThread) {
		buildBase();
		const worldview::WallViewsReport first = frame(24.0F);
		ASSERT_EQ(first.graphs.size(), 2U);
		EXPECT_EQ(first.viewBuilds, 2U);
		EXPECT_EQ(first.level, 24.0F);
		EXPECT_EQ(first.chunksDrawn, 2U);
		EXPECT_EQ(first.pending, 0U);
		EXPECT_EQ(residentAt(first, 24.0F), 2U);

		// The frame that asks builds nothing here: both graphs are queued, and both draw their reference view.
		const worldview::WallViewsReport asking = frame(160.0F);
		EXPECT_EQ(asking.level, 160.0F);
		EXPECT_EQ(asking.viewBuilds, 2U);
		EXPECT_EQ(asking.pending, 2U);
		EXPECT_EQ(asking.chunksDrawn, 2U);
		for (const worldview::WallGraphReport& graph : asking.graphs) {
			EXPECT_EQ(graph.level, 24.0F);
			EXPECT_EQ(graph.viewsResident, 1U);
		}

		// Built views wait while the frame's budget is spent, and the reference level goes on drawing.
		const worldview::WallViewsReport held =
			framesUntil(160.0F, true, [](const worldview::WallViewsReport& report) { return report.levelBuilds == 2; });
		EXPECT_EQ(residentAt(held, 160.0F), 0U);
		EXPECT_EQ(held.pending, 2U);
		for (int frames = 0; frames < 3; ++frames) {
			EXPECT_EQ(residentAt(frame(160.0F, true), 160.0F), 0U);
		}

		// With room in the budget they upload, and each graph draws the camera's level from that frame.
		const worldview::WallViewsReport arrived = frame(160.0F);
		EXPECT_EQ(residentAt(arrived, 160.0F), 2U);
		EXPECT_EQ(arrived.pending, 0U);
		EXPECT_EQ(arrived.chunksDrawn, 2U);
		for (const worldview::WallGraphReport& graph : arrived.graphs) {
			EXPECT_EQ(graph.level, 160.0F);
			EXPECT_EQ(graph.viewsResident, 2U);
		}

		// At rest at that level a frame builds nothing, keys nothing, and asks for nothing.
		for (int frames = 0; frames < 3; ++frames) {
			const worldview::WallViewsReport rest = frame(160.0F);
			EXPECT_EQ(rest.viewBuilds, 2U);
			EXPECT_EQ(rest.levelBuilds, 2U);
			EXPECT_EQ(rest.viewKeys, arrived.viewKeys);
			EXPECT_EQ(rest.pending, 0U);
		}

		// A level nothing draws for kEvictAfterFrames is released; the reference level stays. Wanted again, it is built
		// again.
		worldview::WallViewsReport away;
		for (std::uint64_t frames = 0; frames <= worldview::kEvictAfterFrames; ++frames) {
			EXPECT_EQ(residentAt(away, 160.0F), frames == 0 ? 0U : 2U) << frames;
			away = frame(24.0F);
		}
		EXPECT_EQ(residentAt(away, 160.0F), 0U);
		EXPECT_EQ(residentAt(away, 24.0F), 2U);
		EXPECT_EQ(away.viewBuilds, 2U);
		const worldview::WallViewsReport back =
			framesUntil(160.0F, false, [](const worldview::WallViewsReport& report) { return report.levelBuilds == 4 && report.pending == 0; });
		EXPECT_EQ(residentAt(back, 160.0F), 2U);
	}

	// Section 7.10: a door that opens or shuts changes the ranges drawn and nothing else. No view is keyed, built, or put on
	// the GPU, at the reference level or another, and shut again it is drawn as it was before. It is drawn as the player last
	// saw it: a door open where nobody has seen it is drawn shut.
	TEST_F(WallLevelsTest, ADoorOpensWithNothingRebuilt) {
		buildBase();
		const construction::OpeningId door = world.addOpening(wall({0, 6000}, {4000, 6000}), 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_TRUE(world.setOpeningState(door, construction::FoundationState::Built));
		ecs::World		 entities;
		ecs::DoorSystem& doors = entities.registerSystem<ecs::DoorSystem>();
		doors.setConstructionWorld(&world);
		worked = &entities;
		const auto set = [&](construction::DoorSetting setting, bool isOpen) {
			ASSERT_TRUE(world.setDoorSetting(door, setting));
			entities.update(1.0F / 60.0F);
			ASSERT_TRUE(doors.stateOf(door).has_value());
			ASSERT_EQ(doors.stateOf(door)->isOpen, isOpen);
		};
		// The mesh and the index range of every draw of a frame.
		using Draws = std::vector<std::tuple<cedar::backend::GeometryHandle, std::uint32_t, std::uint32_t>>;
		const auto drawnAt = [&](float density) {
			backend->clearRecord();
			frame(density);
			Draws drawn;
			for (const cedar::backend::NullBackend::RecordedDraw& draw : backend->draws()) {
				drawn.emplace_back(draw.call.geometry, draw.call.indexOffset, draw.call.indexCount);
			}
			return drawn;
		};

		set(construction::DoorSetting::LockedClosed, false);
		frame(24.0F);
		framesUntil(160.0F, false, [](const worldview::WallViewsReport& report) { return report.pending == 0; });
		for (const float density : {24.0F, 160.0F}) {
			SCOPED_TRACE(density);
			set(construction::DoorSetting::LockedClosed, false);
			const Draws							shut = drawnAt(density);
			const worldview::WallViewsReport	before = views->report();
			const std::uint64_t					worldVersion = world.version();
			const auto							unmoved = [&] {
				   const worldview::WallViewsReport now = views->report();
				   EXPECT_EQ(now.viewKeys, before.viewKeys);
				   EXPECT_EQ(now.viewBuilds, before.viewBuilds);
				   EXPECT_EQ(now.levelBuilds, before.levelBuilds);
				   EXPECT_EQ(now.pending, 0U);
				   EXPECT_EQ(world.version(), worldVersion);
			};
			ASSERT_FALSE(shut.empty());

			set(construction::DoorSetting::AlwaysOpen, true);
			const Draws open = drawnAt(density);
			EXPECT_GT(open.size(), shut.size());
			unmoved();
			set(construction::DoorSetting::LockedClosed, false);
			EXPECT_TRUE(drawnAt(density) == shut); // the same meshes: one put on the GPU again has another handle
			unmoved();
			set(construction::DoorSetting::AlwaysOpen, true);
			EXPECT_TRUE(drawnAt(density) == open);
			unmoved();
			set(construction::DoorSetting::LockedClosed, false);
			set(construction::DoorSetting::Ordinary, false);
			EXPECT_TRUE(drawnAt(density) == shut) << "a shut door is drawn the same locked or not";
			unmoved();
			set(construction::DoorSetting::AlwaysOpen, true);
		}

		const Draws					 open = drawnAt(24.0F);
		ecs::PlayerVisibilitySystem& seen = entities.registerSystem<ecs::PlayerVisibilitySystem>();
		const Draws					 unseen = drawnAt(24.0F);
		EXPECT_LT(unseen.size(), open.size());
		seen.setRevealed(true);
		EXPECT_TRUE(drawnAt(24.0F) == open);
	}

	// A level's view follows its graph's keys. A config change keeps the old view drawing until its replacement is
	// uploaded, the reference view rebuilt on this thread in the frame of the change. A change of lift makes the old
	// view another wall's: it goes at once and the reference view, built that frame at the new lift, draws.
	TEST_F(WallLevelsTest, LevelFollowsItsGraphsKeys) {
		buildBase();
		frame(48.0F);
		const auto arrived = [](std::uint64_t builds) {
			return [builds](const worldview::WallViewsReport& report) { return report.levelBuilds == builds && report.pending == 0; };
		};
		framesUntil(48.0F, false, arrived(2));

		config.walls.highlightLighten += 0.05F;
		++viewRevision;
		const worldview::WallViewsReport retuned = frame(48.0F);
		EXPECT_EQ(retuned.viewBuilds, 4U);
		EXPECT_EQ(retuned.pending, 2U);
		EXPECT_EQ(residentAt(retuned, 48.0F), 2U);
		for (const worldview::WallGraphReport& graph : retuned.graphs) {
			EXPECT_EQ(graph.level, 48.0F);
		}
		framesUntil(48.0F, false, arrived(4));

		look = worldview::WallLook::FullHeight;
		const worldview::WallViewsReport lifted = frame(48.0F);
		EXPECT_EQ(lifted.viewBuilds, 6U);
		EXPECT_EQ(residentAt(lifted, 48.0F), 0U);
		EXPECT_EQ(lifted.chunksDrawn, 2U);
		for (const worldview::WallGraphReport& graph : lifted.graphs) {
			EXPECT_EQ(graph.level, 24.0F);
		}
		const worldview::WallViewsReport settled = framesUntil(48.0F, false, arrived(6));
		EXPECT_EQ(residentAt(settled, 48.0F), 2U);
	}

	// Section 9: a wall that comes to another step in every frame keys its graph anew faster than a level builds. The
	// level still lands while the wall goes on rising, a build behind, and shows the last height once the wall rests.
	TEST_F(WallLevelsTest, ALevelLandsWhileItsWallKeepsRising) {
		const construction::SegmentId planned = wall({0, 0}, {4000, 0}, construction::FoundationState::Blueprint);
		ecs::World					  entities;
		const ecs::EntityID			  entity = entities.createEntity();
		ecs::StructureBlueprint&	  work = entities.addComponent<ecs::StructureBlueprint>(entity);
		work.phase = ecs::StructureBlueprint::BuildPhase::UnderConstruction;
		work.workTotal = 100.0F;
		ASSERT_TRUE(world.setSegmentEntity(planned, entity));
		worked = &entities;
		bool landed = false;
		for (int count = 1; count <= 400 && !landed; ++count) {
			work.workDone = static_cast<float>(1 + count % 47) * 2.0F; // another step in every frame
			landed = residentAt(frame(48.0F), 48.0F) == 1;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		EXPECT_TRUE(landed) << "the level was held back for as long as the wall rose";
		work.workDone = 90.0F;
		const worldview::WallViewsReport rested =
			framesUntil(48.0F, false, [](const worldview::WallViewsReport& report) { return report.pending == 0 && report.stepsBehind == 0; });
		EXPECT_EQ(rested.graphs.front().heightSteps, std::vector<std::uint16_t>{45});
		EXPECT_EQ(rested.graphs.front().level, 48.0F);
		EXPECT_EQ(residentAt(rested, 48.0F), 1U);
	}

	// Section 9: several graphs under work at once, each coming to another step in every frame: six blocks of four by
	// four rooms that share their walls, 40 walls a block and 240 in all, one wall of each block a blueprint. Every
	// graph asks for two views a frame, the reference level's and the camera's, and a block's view takes longer to
	// build than a frame here. Each graph's view at the camera's level lands while the work goes on, on a builder
	// that builds fewer at once than are asked for too: a graph late in the list is not passed over for as long as
	// the ones before it keep asking.
	TEST_F(WallLevelsTest, EveryGraphsLevelLandsWhileAllKeepRising) {
		if (construction::tooCloseToPole(ecs::test::kLanding)) {
			GTEST_SKIP() << "nobody builds this near a pole";
		}
		constexpr std::size_t	   kBlocks = 6;
		ecs::World				   entities;
		std::vector<ecs::EntityID> blueprints;
		for (std::size_t block = 0; block < kBlocks; ++block) {
			const auto					west = static_cast<std::int64_t>(block % 3) * 20000;
			const auto					north = static_cast<std::int64_t>(block / 3) * 20000;
			construction::SegmentId planned = construction::kInvalidSegment;
			for (std::int64_t row = 0; row <= 4; ++row) {
				for (std::int64_t column = 0; column < 4; ++column) {
					planned = wall({west + column * 4000, north + row * 4000}, {west + (column + 1) * 4000, north + row * 4000});
				}
			}
			for (std::int64_t column = 0; column <= 4; ++column) {
				for (std::int64_t row = 0; row < 4; ++row) {
					wall({west + column * 4000, north + row * 4000}, {west + column * 4000, north + (row + 1) * 4000});
				}
			}
			world.setSegmentState(planned, construction::FoundationState::Blueprint);
			const ecs::EntityID			  entity = entities.createEntity();
			ecs::StructureBlueprint&	  work = entities.addComponent<ecs::StructureBlueprint>(entity);
			work.phase = ecs::StructureBlueprint::BuildPhase::UnderConstruction;
			work.workTotal = 100.0F;
			ASSERT_TRUE(world.setSegmentEntity(planned, entity));
			blueprints.push_back(entity);
		}
		worked = &entities;
		camera.setCenter(kLanding + glm::vec2(28.0F, 18.0F));
		const auto workAt = [&](float done) {
			for (const ecs::EntityID entity : blueprints) {
				entities.getComponent<ecs::StructureBlueprint>(entity)->workDone = done;
			}
		};
		std::size_t landed = 0;
		for (int count = 1; count <= 3000 && landed < kBlocks; ++count) {
			workAt(static_cast<float>(1 + count % 47) * 2.0F); // another step of every graph in every frame
			const worldview::WallViewsReport report = frame(48.0F);
			ASSERT_EQ(graphsInView, kBlocks);
			landed = residentAt(report, 48.0F);
		}
		EXPECT_EQ(landed, kBlocks) << "graphs late in the list were passed over for as long as the rest rose";
		workAt(90.0F);
		const worldview::WallViewsReport rested =
			framesUntil(48.0F, false, [](const worldview::WallViewsReport& report) { return report.pending == 0 && report.stepsBehind == 0; });
		ASSERT_EQ(rested.graphs.size(), kBlocks);
		for (const worldview::WallGraphReport& graph : rested.graphs) {
			EXPECT_EQ(std::count(graph.heightSteps.begin(), graph.heightSteps.end(), std::uint16_t{45}), 1);
			EXPECT_EQ(graph.segments, 40U);
			EXPECT_EQ(graph.level, 48.0F);
		}
		EXPECT_EQ(residentAt(rested, 48.0F), kBlocks);
	}

	// Section 10: a view switch builds each graph's reference view again at the other lift on this thread in the frame
	// of the switch, and that frame draws it, so no frame draws nothing or the lift before. What the lift does not
	// change is kept: every strip, its anchor, and its place in the stream. Another level's view is the other lift's
	// too once it arrives, a line wall's with the faces it stands on (section 7.5), and until then the reference view
	// draws. At rest after a switch nothing is built or keyed. The lone wall runs north to south from y 0 to y 4: its
	// cap's free end is 0.875 m north of its ground at full height and 0.2 m as a short wall, the outline past that,
	// and with either edge of the view a pixel inside what it draws it is in the stream.
	TEST_F(WallLevelsTest, ViewSwitchBuildsTheOtherLift) {
		if (construction::tooCloseToPole(ecs::test::kLanding)) {
			GTEST_SKIP() << "nobody builds this near a pole";
		}
		buildBase();
		worldview::Buildings buildings;
		buildings.sync(world);
		camera.setBuildings(&buildings);
		const float wallHeight = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		const float shortRise = config.walls.shortLift * wallHeight;
		const float fullRise = config.heightRatio * wallHeight;
		constexpr std::uint32_t kLone = 1;
		struct Rows {
			float north = std::numeric_limits<float>::max();
			float south = std::numeric_limits<float>::lowest();
		};
		// The rows the lone wall's strips in the stream draw in.
		const auto drawnRows = [&] {
			Rows rows;
			for (const assets::Upright& upright : gathered) {
				const worldview::WallViewStrip* held = upright.wallGraph == kLone ? views->strip(kLone, upright.strip) : nullptr;
				if (held != nullptr) {
					rows.north = std::min(rows.north, upright.position.y + held->range.minY);
					rows.south = std::max(rows.south, upright.position.y + held->range.maxY);
				}
			}
			return rows;
		};
		struct InStream {
			std::uint32_t graph = 0;
			std::uint32_t strip = 0;
			float		  anchorY = 0.0F;
			bool		  operator==(const InStream&) const = default;
		};
		const auto stream = [&] {
			std::vector<InStream> strips;
			for (const assets::Upright& upright : gathered) {
				strips.push_back({upright.wallGraph, upright.strip, upright.anchorY});
			}
			return strips;
		};
		const auto drawsEachGraphAt = [](const worldview::WallViewsReport& report, float level) {
			EXPECT_EQ(report.chunksDrawn, 2U);
			EXPECT_EQ(report.pending, level == report.level ? 0U : 2U);
			for (const worldview::WallGraphReport& graph : report.graphs) {
				EXPECT_EQ(graph.level, level);
			}
		};

		const worldview::WallViewsReport asShort = frame(24.0F);
		EXPECT_EQ(asShort.look, worldview::WallLook::ShortWalls);
		EXPECT_EQ(asShort.lift, config.walls.shortLift);
		EXPECT_EQ(asShort.viewBuilds, 2U);
		drawsEachGraphAt(asShort, 24.0F);
		const std::vector<InStream> shortStream = stream();
		const float					reach = worldview::wallStrokeReachMeters(config, 24.0F);
		EXPECT_LT(drawnRows().north, -shortRise);
		EXPECT_GT(drawnRows().north, -shortRise - reach);

		look = worldview::WallLook::FullHeight;
		const worldview::WallViewsReport asFull = frame(24.0F);
		EXPECT_EQ(asFull.look, worldview::WallLook::FullHeight);
		EXPECT_EQ(asFull.lift, config.heightRatio);
		EXPECT_EQ(asFull.viewBuilds, 4U);
		EXPECT_EQ(asFull.viewKeys, 4U);
		drawsEachGraphAt(asFull, 24.0F);
		EXPECT_EQ(stream(), shortStream);
		EXPECT_LT(drawnRows().north, -fullRise);
		EXPECT_GT(drawnRows().north, -fullRise - reach);

		// At 8 px a metre every wall is a line: the lone wall's band is cut square 0.875 m north of its north end, and
		// its south end's face stands on the ground at y 4, feathered half a pixel past it.
		const auto arrived = [](std::uint64_t builds) {
			return [builds](const worldview::WallViewsReport& report) { return report.levelBuilds == builds && report.pending == 0; };
		};
		framesUntil(8.0F, false, arrived(2));
		EXPECT_EQ(stream(), shortStream);
		EXPECT_NEAR(drawnRows().north, -fullRise, 0.001F);
		EXPECT_NEAR(drawnRows().south, 4.0F + 0.5F / 8.0F, 0.001F);

		// Each edge of the view a pixel inside what the lone wall draws at full height, then 0.1 m clear of it, with
		// 10 m of the world each way and the room's box (its footprint and the coarsest level's stroke reach, 2 m) out
		// of it to the west.
		for (const float density : {8.0F, 24.0F}) {
			SCOPED_TRACE(density);
			viewportPixels = 4000;
			camera.setCenter(kLanding + glm::vec2(4.0F, 2.0F));
			drawsEachGraphAt(frame(density), density);
			const Rows	rows = drawnRows();
			const float pixel = 1.0F / density;
			viewportPixels = static_cast<int>(10.0F * density);
			const auto loneInView = [&](float cameraY) {
				camera.setCenter(kLanding + glm::vec2(12.0F, cameraY));
				const worldview::WallViewsReport report = frame(density);
				EXPECT_EQ(report.stripsDrawn > 0U, graphsInView == 1U);
				return graphsInView;
			};
			EXPECT_EQ(loneInView(rows.north + pixel - 5.0F), 1U);
			EXPECT_EQ(loneInView(rows.north - 0.1F - 5.0F), 0U);
			EXPECT_EQ(loneInView(rows.south - pixel + 5.0F), 1U);
			EXPECT_EQ(loneInView(rows.south + 0.1F + 5.0F), 0U);
		}
		viewportPixels = 4000;
		camera.setCenter(kLanding + glm::vec2(4.0F, 2.0F));

		// Back: the 8 level's views were the full height's and go, and the reference view at the short lift draws.
		look = worldview::WallLook::ShortWalls;
		const worldview::WallViewsReport back = frame(8.0F);
		EXPECT_EQ(back.lift, config.walls.shortLift);
		EXPECT_EQ(back.viewBuilds, 6U);
		EXPECT_EQ(residentAt(back, 8.0F), 0U);
		drawsEachGraphAt(back, 24.0F);
		EXPECT_EQ(stream(), shortStream);
		EXPECT_LT(drawnRows().north, -shortRise);
		EXPECT_GT(drawnRows().north, -shortRise - reach);
		const worldview::WallViewsReport settled = framesUntil(8.0F, false, arrived(4));
		EXPECT_NEAR(drawnRows().north, -shortRise, 0.001F);
		for (int rest = 0; rest < 3; ++rest) {
			const worldview::WallViewsReport still = frame(8.0F);
			EXPECT_EQ(still.viewBuilds, settled.viewBuilds);
			EXPECT_EQ(still.levelBuilds, settled.levelBuilds);
			EXPECT_EQ(still.viewKeys, settled.viewKeys);
		}
	}

	// The camera's density picks the highest level at or under it, and the lowest when it is under them all: between
	// the 48 and 96 levels a graph draws its 48 view, far below the list its 2 view, far above it its 160 view.
	TEST_F(WallLevelsTest, CameraDensityPicksTheLevelAtOrBelowIt) {
		buildBase();
		// Frames until the camera's level is up. On the way a graph draws the nearest level it has, which after the
		// first of these is not always its reference view.
		const auto arrivedAt = [&](float density) {
			worldview::WallViewsReport report;
			for (int waited = 0; waited < 5000; ++waited) {
				report = frame(density);
				EXPECT_EQ(report.chunksDrawn, report.graphs.size());
				if (report.pending == 0) {
					break;
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			return report;
		};
		const auto expectDrawnAt = [](const worldview::WallViewsReport& report, float level) {
			EXPECT_EQ(report.level, level);
			EXPECT_EQ(residentAt(report, level), 2U);
			for (const worldview::WallGraphReport& graph : report.graphs) {
				EXPECT_EQ(graph.level, level);
			}
		};
		expectDrawnAt(arrivedAt(64.0F), 48.0F);
		expectDrawnAt(arrivedAt(1.0F), 2.0F);
		expectDrawnAt(arrivedAt(400.0F), 160.0F);
	}

	// A reload that changes `walls detailLevels` moves every level. The reference level is the new list's: its view is
	// built on this thread in the frame of the change and draws in it, the views of the old list's levels go, and the
	// camera's level in the new list arrives as any level does.
	TEST_F(WallLevelsTest, LevelListChangeRebuildsAtTheNewLevels) {
		buildBase();
		frame(48.0F);
		framesUntil(48.0F, false, [](const worldview::WallViewsReport& report) { return report.levelBuilds == 2 && report.pending == 0; });

		config.walls.detailLevels = {8.0F, 32.0F, 64.0F};
		++viewRevision;
		referenceDensity = 8.0F;
		const worldview::WallViewsReport changed = frame(48.0F);
		ASSERT_EQ(changed.levels.size(), 3U);
		EXPECT_EQ(changed.level, 32.0F);
		EXPECT_EQ(changed.viewBuilds, 4U);
		EXPECT_EQ(changed.chunksDrawn, 2U);
		EXPECT_EQ(changed.pending, 2U);
		EXPECT_EQ(residentAt(changed, 8.0F), 2U);
		for (const worldview::WallGraphReport& graph : changed.graphs) {
			EXPECT_EQ(graph.level, 8.0F);
			EXPECT_EQ(graph.viewsResident, 1U);
		}
		const worldview::WallViewsReport settled = framesUntil(48.0F, false, [](const worldview::WallViewsReport& report) {
			return report.levelBuilds == 4 && report.pending == 0;
		});
		EXPECT_EQ(residentAt(settled, 32.0F), 2U);
		EXPECT_EQ(residentAt(settled, 8.0F), 2U);
		for (const worldview::WallGraphReport& graph : settled.graphs) {
			EXPECT_EQ(graph.level, 32.0F);
		}
	}

	// A level whose build gives no view is not asked for again while its key stands, and the nearest level draws in its
	// place. Here a config change makes the walls prisms at the 48 level alone, lines as they were at the 24, and the
	// chunk limit is set so the room's prism is past it: the room's 48 view from before the change, which drew on while its replacement was
	// built, goes when that build fails, so the room draws its new reference view beside the lone wall's new 48 view
	// and never the older config's.
	TEST_F(WallLevelsTest, FailedLevelDrawsTheNearestAndKeepsNoOlderView) {
		buildBase();
		// A least face of 5 px: a Standard wall, 4.8 px at the 24 level and 9.6 at the 48, is a line at both.
		config.walls.faceMinimumPixels = 5.0F;
		// A least face of 3.5 px: a prism from 8 px wide, so at the 48 level and not at the 24.
		assets::ViewConfig retuned = config;
		retuned.walls.faceMinimumPixels = 3.5F;
		const std::vector<std::uint32_t> prisms = vertexCountsAt(48.0F, retuned);
		ASSERT_EQ(prisms.size(), 2U);
		// The limit holds every view but the room's prism: each graph's lines, and the lone wall's prism.
		std::uint32_t limit = prisms[1];
		for (const std::vector<std::uint32_t>& counts :
			 {vertexCountsAt(24.0F, config), vertexCountsAt(48.0F, config), vertexCountsAt(24.0F, retuned)}) {
			limit = std::max({limit, counts[0], counts[1]});
		}
		ASSERT_GT(prisms[0], limit) << "the room's prism holds the most";
		views = std::make_unique<worldview::WallViews>(kUncut, limit);

		frame(48.0F);
		const worldview::WallViewsReport before = framesUntil(48.0F, false, [](const worldview::WallViewsReport& report) {
			return report.levelBuilds == 2 && report.pending == 0;
		});
		EXPECT_EQ(residentAt(before, 48.0F), 2U);

		config = retuned;
		++viewRevision;
		const worldview::WallViewsReport changed = frame(48.0F);
		EXPECT_EQ(changed.viewBuilds, 4U);
		EXPECT_EQ(residentAt(changed, 48.0F), 2U);
		const worldview::WallViewsReport failed = framesUntil(48.0F, false, [](const worldview::WallViewsReport& report) {
			return report.levelBuilds == 3 && residentAt(report, 48.0F) == 1;
		});
		for (int frames = 0; frames < 3; ++frames) {
			const worldview::WallViewsReport rest = frame(48.0F);
			EXPECT_EQ(rest.viewBuilds, 4U);
			EXPECT_EQ(rest.levelBuilds, 3U);
			EXPECT_EQ(rest.viewKeys, failed.viewKeys);
			EXPECT_EQ(rest.pending, 0U);
			EXPECT_EQ(rest.chunksDrawn, 2U);
			ASSERT_EQ(rest.graphs.size(), 2U);
			// The room, four walls, then the lone wall.
			EXPECT_EQ(rest.graphs[0].segments, 4U);
			EXPECT_EQ(rest.graphs[0].level, 24.0F);
			EXPECT_EQ(rest.graphs[0].viewsResident, 1U);
			EXPECT_EQ(rest.graphs[1].level, 48.0F);
			EXPECT_EQ(rest.graphs[1].viewsResident, 2U);
		}
	}

	// A frame's first upload goes whatever its size, so a view larger than the budget still arrives; after it, one goes
	// only while the frame's total stays within the budget.
	TEST(UploadBudgetTest, FirstGoesAndTheRestWithinTheBudget) {
		worldview::UploadBudget oversized;
		EXPECT_TRUE(oversized.take(std::size_t{3} * worldview::kUploadVertexBudget));
		EXPECT_FALSE(oversized.take(1));

		worldview::UploadBudget frame;
		EXPECT_TRUE(frame.take(worldview::kUploadVertexBudget - 10));
		EXPECT_FALSE(frame.take(11));
		EXPECT_TRUE(frame.take(10));
		EXPECT_FALSE(frame.take(1));
		EXPECT_EQ(frame.spentVertices(), worldview::kUploadVertexBudget);
	}

	// A graph whose view cannot be built (here one chunk past the limit, with nothing cut) lists every segment it holds for
	// the flat pass; a graph beside it keeps its view. The limit is set under the staircase and over the others.
	// A wall is drawn up the screen by its lift, so its graph is in view from as far south of the camera's view as its
	// cap is drawn: 0.875 m north of its ground at full height, 0.2 m as a short wall, and its outline past that.
	TEST_F(WallLevelsTest, AWallIsInTheStreamAsFarUpAsItsLiftReaches) {
		wall({0, 0}, {4000, 0});
		look = worldview::WallLook::FullHeight;
		// 10 m of the world each way at 24 px a metre.
		viewportPixels = 240;
		const float reach = worldview::wallStrokeReachMeters(config, 24.0F);
		const float wallHeight = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		// The northmost y the wall's one strip draws at, read with the wall in the middle of the view.
		const auto drawnTop = [&] {
			camera.setCenter(kLanding + glm::vec2(2.0F, 0.0F));
			frame(24.0F);
			const worldview::WallViewStrip* held = views->strip(0, 0);
			EXPECT_NE(held, nullptr);
			return held != nullptr && !gathered.empty() ? gathered.front().position.y + held->range.minY : 0.0F;
		};
		const float tall = drawnTop();
		EXPECT_LT(tall, -0.1F - config.heightRatio * wallHeight);
		EXPECT_GT(tall, -0.1F - config.heightRatio * wallHeight - reach);

		// The view's southern edge just inside the full-height wall's drawing, north of the wall's ground, then 0.1 m
		// clear of it.
		camera.setCenter(kLanding + glm::vec2(2.0F, tall + 0.02F - 5.0F));
		const worldview::WallViewsReport inside = frame(24.0F);
		EXPECT_EQ(graphsInView, 1U);
		EXPECT_GT(inside.stripsDrawn, 0U);
		camera.setCenter(kLanding + glm::vec2(2.0F, tall - 0.1F - 5.0F));
		frame(24.0F);
		EXPECT_EQ(graphsInView, 0U);

		// As a short wall the same graph reaches less far up.
		look = worldview::WallLook::ShortWalls;
		const float shortWall = drawnTop();
		EXPECT_LT(shortWall, -0.1F - config.walls.shortLift * wallHeight);
		ASSERT_GT(shortWall, tall + 0.2F);
		camera.setCenter(kLanding + glm::vec2(2.0F, tall + 0.02F - 5.0F));
		frame(24.0F);
		EXPECT_EQ(graphsInView, 0U);
		camera.setCenter(kLanding + glm::vec2(2.0F, shortWall + 0.02F - 5.0F));
		frame(24.0F);
		EXPECT_EQ(graphsInView, 1U);
	}

	// Section 8.3: of a graph in view the stream takes the strips whose anchors are within the rows of the view by what
	// the drawn level's strips draw, not the graph's every strip, and every strip with something to draw in the view is
	// among them. What the strips draw is within its parts: south of an anchor the level's stroke reach, north of it
	// that, a strip's depth, and the lift. The stretch is those and the anchor slack, and no more, in the short-wall
	// view and in the full-height view, whose lift is 0.875 m. The stretch is also what the graph numbers its planner
	// meshes over, so streamedStrips names exactly the strips gathered, and none for a graph out of view.
	TEST_F(WallLevelsTest, AGraphPartlyInViewGathersTheStripsInItsRows) {
		if (construction::tooCloseToPole(ecs::test::kLanding)) {
			GTEST_SKIP() << "nobody builds this near a pole";
		}
		wall({0, 0}, {20000, 40000});
		// 10 m of the world each way at 24 px a metre.
		viewportPixels = 240;
		// A strip's depth, from its anchor up to the north of its interval: the wall runs two south for one east, so
		// across a band its width is the square root of five times as deep, and a band's southern edge rises by the
		// strip rise at most. Nothing of a wall's strip lies south of its anchor.
		const assets::ThicknessPreset* thickness = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
		ASSERT_NE(thickness, nullptr);
		const float depth = thickness->thicknessMeters * std::sqrt(5.0F) + config.depthStripRiseMeters;
		static constexpr float kAnchorSlack = 0.05F;
		static constexpr float kRounding = 0.002F;
		struct Case {
			worldview::WallLook look;
			float				cameraY;
		};
		std::vector<Case> cases;
		for (const worldview::WallLook each : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			for (const float cameraY : {-5.1F, 0.0F, 20.0F, 40.0F, 45.0F}) {
				cases.push_back({each, cameraY});
			}
		}
		for (const auto [each, cameraY] : cases) {
			SCOPED_TRACE(each == worldview::WallLook::ShortWalls ? "short walls" : "full height");
			look = each;
			const float lift = worldview::wallLiftFor(look, config) * assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
			camera.setCenter(kLanding + glm::vec2(cameraY * 0.5F, cameraY));
			const worldview::WallViewsReport report = frame(24.0F);
			const cedar::Rect  visible = visibleRect();
			// The wall stands along the axes at its own north end, which are turned from the view's where that is east of it.
			const auto turn = static_cast<float>(std::abs(world::Frame::at(kLanding).turnTo(world::Frame::at(camera.center()))));
			const float allowed = kRounding + turn * visible.width * 0.5F;
			ASSERT_EQ(report.graphs.size(), 1U);
			const auto strips = static_cast<std::uint32_t>(report.graphs.front().strips);
			ASSERT_GT(strips, 150U);
			ASSERT_FALSE(gathered.empty()) << cameraY;
			EXPECT_LT(gathered.size(), strips / 2U) << cameraY;
			const worldview::WallStripStretch streamed = views->streamedStrips(0);
			ASSERT_EQ(streamed.count, gathered.size()) << cameraY;
			for (std::uint32_t index = 0; index < streamed.count; ++index) {
				ASSERT_EQ(gathered[index].strip, streamed.first + index) << cameraY;
			}
			float drawnNorth = 0.0F;
			float drawnSouth = 0.0F;
			for (std::uint32_t strip = 0; strip < strips; ++strip) {
				const worldview::WallViewStrip* held = views->strip(0, strip);
				ASSERT_NE(held, nullptr) << strip;
				drawnNorth = std::max(drawnNorth, held->range.anchorLocalY - held->range.minY);
				drawnSouth = std::max(drawnSouth, held->range.maxY - held->range.anchorLocalY);
			}
			const float reach = worldview::wallStrokeReachMeters(config, report.graphs.front().level);
			EXPECT_LE(drawnSouth, reach);
			EXPECT_LE(drawnNorth, depth + lift + reach);
			const float		  northmost = visible.y - drawnSouth - kAnchorSlack;
			const float		  southmost = visible.y + visible.height + drawnNorth + kAnchorSlack;
			std::vector<bool> inStream(strips, false);
			for (const assets::Upright& upright : gathered) {
				ASSERT_EQ(upright.wallGraph, 0U);
				inStream[upright.strip] = true;
				EXPECT_GE(upright.anchorY, northmost - allowed) << cameraY;
				EXPECT_LE(upright.anchorY, southmost + allowed) << cameraY;
			}
			// Where the wall goes on past a bound the stretch comes up to it, to the step from one anchor to the next.
			if (northmost > 1.0F) {
				EXPECT_LT(gathered.front().anchorY - northmost, 2.0F * config.depthStripRiseMeters) << cameraY;
			}
			if (southmost < 39.0F) {
				EXPECT_LT(southmost - gathered.back().anchorY, 2.0F * config.depthStripRiseMeters) << cameraY;
			}
			const glm::vec2 origin = gathered.front().position;
			std::size_t		drawing = 0;
			for (std::uint32_t strip = 0; strip < strips; ++strip) {
				const worldview::WallViewStrip* held = views->strip(0, strip);
				ASSERT_NE(held, nullptr) << strip;
				if (origin.y + held->range.maxY >= visible.y && origin.y + held->range.minY <= visible.y + visible.height) {
					++drawing;
					EXPECT_TRUE(inStream[strip]) << "strip " << strip << " at camera y " << cameraY;
				}
			}
			EXPECT_GT(drawing, 0U) << cameraY;
		}
		// A sync that cuts the graphs again leaves none a stretch of the cut it replaced.
		wall({60000, 0}, {70000, 0});
		sync();
		EXPECT_EQ(views->streamedStrips(0).count + views->streamedStrips(1).count, 0U);
		camera.setCenter(kLanding + glm::vec2(-30.0F, -60.0F));
		frame(24.0F);
		EXPECT_EQ(graphsInView, 0U);
		EXPECT_EQ(views->streamedStrips(0).count, 0U) << "the stretch of an earlier frame is not kept";
	}

	// Section 8.3: whatever of a wall is in the view is in the stream. A line wall's band is drawn about its centreline,
	// feathered, and mitred where two meet, and a stroke along a wall a degree off north to south is cut into pieces a
	// band wide and metres tall, each drawn whole in one strip, so a strip draws well past its own ground. Two walls at
	// a 32 degree corner, the corner turned to five headings (the four that put one wall a degree off north to south,
	// and one that puts neither near an axis), at the levels where the walls are lines and where they stand: with any
	// edge of the view a pixel inside the drawing, the graph is in view and every strip that draws in the view is in
	// the stream.
	TEST_F(WallLevelsTest, AWallAtAnEdgeOfTheViewIsInTheStream) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody builds this near a pole";
		}
		static constexpr double kArmMillimetres = 4000.0;
		static constexpr double kHalfCorner = 16.0 * 3.14159265358979323846 / 180.0;
		for (const char* thickness : {"Light", "Heavy"}) {
			for (const int turn : {3, 5, 7, 17, 19}) {
				world = construction::ConstructionWorld();
				views = std::make_unique<worldview::WallViews>();
				// The corner points along the turn; its walls run back from it, 16 degrees either side.
				const double away = static_cast<double>(turn) * 15.0 * 3.14159265358979323846 / 180.0 + 3.14159265358979323846;
				for (const double side : {-kHalfCorner, kHalfCorner}) {
					const Vec2i64 end{std::llround(kArmMillimetres * std::cos(away + side)), std::llround(kArmMillimetres * std::sin(away + side))};
					const construction::SegmentCommitResult result =
						world.commitSegment(construction::test::landingFrame(), {0, 0}, end, "Wood", thickness, construction::kInvalidFoundation, world.version());
					ASSERT_TRUE(result.ok()) << thickness << " turn " << turn;
					world.setSegmentState(result.id, construction::FoundationState::Built);
				}
				for (const float density : {4.0F, 8.0F, 16.0F, 24.0F, 160.0F}) {
					// The whole graph in view, until its view at this level is the one drawn.
					viewportPixels = 4000;
					camera.setCenter(kLanding + glm::vec2(0.0F, 0.0F));
					bool arrived = false;
					for (int waited = 0; waited < 5000 && !arrived; ++waited) {
						const worldview::WallViewsReport report = frame(density);
						arrived = report.graphs.size() == 1 && report.graphs.front().level == density;
						if (!arrived) {
							std::this_thread::sleep_for(std::chrono::milliseconds(1));
						}
					}
					ASSERT_TRUE(arrived) << thickness << " turn " << turn << " at " << density;
					ASSERT_EQ(graphsInView, 1U);
					const auto strips = static_cast<std::uint32_t>(views->report().graphs.front().strips);
					ASSERT_EQ(gathered.size(), strips);
					const glm::vec2	   origin = gathered.front().position;
					std::vector<float> anchors(strips, 0.0F);
					for (const assets::Upright& upright : gathered) {
						anchors[upright.strip] = upright.anchorY;
					}
					cedar::Rect			 drawn{0.0F, 0.0F, 0.0F, 0.0F};
					bool				 any = false;
					for (std::uint32_t strip = 0; strip < strips; ++strip) {
						const worldview::WallViewStrip* held = views->strip(0, strip);
						if (held == nullptr) {
							continue;
						}
						const float minX = any ? std::min(drawn.x, origin.x + held->range.minX) : origin.x + held->range.minX;
						const float minY = any ? std::min(drawn.y, origin.y + held->range.minY) : origin.y + held->range.minY;
						const float maxX = any ? std::max(drawn.x + drawn.width, origin.x + held->range.maxX) : origin.x + held->range.maxX;
						const float maxY = any ? std::max(drawn.y + drawn.height, origin.y + held->range.maxY) : origin.y + held->range.maxY;
						drawn = {minX, minY, maxX - minX, maxY - minY};
						any = true;
					}
					ASSERT_TRUE(any);

					// The view holds the walls' whole length the other way, 12 m.
					viewportPixels = std::max(240, static_cast<int>(12.0F * density));
					const float		span = static_cast<float>(viewportPixels) / density;
					const float		inside = 1.0F / density;
					const glm::vec2 edges[] = {
						{0.0F, drawn.y + inside - span * 0.5F},				   // the view's southern edge in the drawing's north
						{0.0F, drawn.y + drawn.height - inside + span * 0.5F}, // its northern edge in the south
						{drawn.x + inside - span * 0.5F, 0.0F},				   // its eastern edge in the west
						{drawn.x + drawn.width - inside + span * 0.5F, 0.0F},  // its western edge in the east
					};
					for (const glm::vec2& at : edges) {
						const auto where = [&] {
							return std::string(thickness) + " turn " + std::to_string(turn) + " at " + std::to_string(density) + " px, camera " +
								   std::to_string(at.x) + "," + std::to_string(at.y);
						};
						camera.setCenter(kLanding + glm::vec2(at.x, at.y));
						const worldview::WallViewsReport report = frame(density);
						ASSERT_EQ(graphsInView, 1U) << where();
						ASSERT_EQ(report.graphs.front().level, density) << where();
						const cedar::Rect visible = visibleRect();
						std::vector<bool> inStream(strips, false);
						for (const assets::Upright& upright : gathered) {
							inStream[upright.strip] = true;
						}
						std::size_t drawing = 0;
						for (std::uint32_t strip = 0; strip < strips; ++strip) {
							const worldview::WallViewStrip* held = views->strip(0, strip);
							if (held == nullptr) {
								continue;
							}
							if (origin.y + held->range.maxY >= visible.y && origin.y + held->range.minY <= visible.y + visible.height &&
								origin.x + held->range.maxX >= visible.x && origin.x + held->range.minX <= visible.x + visible.width) {
								++drawing;
								EXPECT_TRUE(inStream[strip])
									<< "strip " << strip << " anchored at " << anchors[strip] << " draws from " << origin.y + held->range.minY << " to "
									<< origin.y + held->range.maxY << ", the view's rows " << visible.y << " to " << visible.y + visible.height << ", "
									<< where();
							}
						}
						EXPECT_GT(drawing, 0U) << where();
					}
				}
			}
		}
	}

	// Section 8.1: the cut follows the strip keys. A wall at an angle is a strip a band, the bands as narrow as the
	// rise allows: a narrower band or a lower rise is more strips, and a merge distance past a band's rise fewer.
	TEST_F(WallViewsTest, AStripKeyChangeRecutsTheGraph) {
		wall({0, 0}, {4000, 2000});
		sync();
		const std::size_t shipped = views->report().graphs.front().strips;
		ASSERT_GT(shipped, 10U);
		const assets::ViewConfig before = config;
		const auto				 stripsWith = [&](float assets::ViewConfig::* key, float value) {
			  config = before;
			  config.*key = value;
			  ++viewRevision;
			  sync();
			  return views->report().graphs.front().strips;
		};
		EXPECT_GT(stripsWith(&assets::ViewConfig::depthStripWidthMeters, before.depthStripWidthMeters * 0.5F), shipped);
		EXPECT_GT(stripsWith(&assets::ViewConfig::depthStripRiseMeters, before.depthStripRiseMeters * 0.5F), shipped);
		EXPECT_LT(stripsWith(&assets::ViewConfig::depthStripMergeMeters, before.depthStripRiseMeters * 3.0F), shipped);
		EXPECT_EQ(stripsWith(&assets::ViewConfig::depthStripMergeMeters, before.depthStripMergeMeters), shipped);
	}

	TEST_F(WallViewsTest, GraphWithoutAViewListsItsSegments) {
		buildBase();
		std::vector<construction::SegmentId> staircase;
		Vec2i64								 at{20000, 0};
		for (int step = 0; step < 40; ++step) {
			const Vec2i64 next = (step % 2 == 0) ? Vec2i64{at.x + 1500, at.y} : Vec2i64{at.x, at.y + 1500};
			staircase.push_back(wall(at, next));
			at = next;
		}
		std::vector<std::uint32_t> vertexCounts = vertexCountsAt(24.0F, config);
		std::sort(vertexCounts.rbegin(), vertexCounts.rend());
		ASSERT_EQ(vertexCounts.size(), 3U);
		ASSERT_GT(vertexCounts[0], vertexCounts[1] + 1) << "the staircase holds the most";
		worldview::WallViews uncut(kUncut, vertexCounts[0] - 1);
		uncut.sync({
			.world = world,
			.config = config,
			.viewRevision = viewRevision,
			.renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
		});
		std::sort(staircase.begin(), staircase.end());
		EXPECT_EQ(uncut.undrawableSegments(), staircase);
		std::size_t drawn = 0;
		for (const worldview::WallView* view : uncut.views()) {
			drawn += view->chunks.empty() ? 0 : 1;
		}
		EXPECT_EQ(drawn, 2U) << "the room and the lone wall keep their views";
	}

	using worldview::test::kDegree;
	using worldview::test::kTurningPlace;
	using worldview::test::middleTurning;

	// The same walls and camera stream the same strips at the same places and keys in the render frame wherever on the
	// planet they are, but for the millimetre each corner is rounded to.
	TEST_F(WallLevelsTest, TheSameWallsStreamTheSameEverywhere) {
		struct Streamed {
			glm::vec2	  position{0.0F, 0.0F};
			float		  anchorY = 0.0F;
			std::uint32_t strip = 0;
		};
		const auto streamedAt = [&](const world::test::TestPlace& place) {
			views = std::make_unique<worldview::WallViews>();
			world = construction::ConstructionWorld{};
			const world::Frame			 frame = world::Frame::at(world::test::pointAt(place));
			const std::array<Vec2i64, 4> corners{{{0, 0}, {4000, 0}, {4000, 3000}, {0, 3000}}};
			for (std::size_t corner = 0; corner < corners.size(); ++corner) {
				wall(frame, corners[corner], corners[(corner + 1) % corners.size()]);
			}
			settle();
			worldview::Buildings buildings;
			buildings.sync(world);
			camera.setBuildings(&buildings);
			camera.setCenter(frame.point(Vec2i64{0, 1375})); // due south of where the walls' frame stands, so nothing is turned
			camera.setZoom(24.0F / kBasePixelsPerMeter);
			worldview::UploadBudget	  uploads;
			const assets::RenderFrame renderFrame(camera, 1600, 1200, kBasePixelsPerMeter);
			std::vector<Streamed>	  streamed;
			for (const assets::WallStretch& stretch : views->beginFrame({.frame = renderFrame, .uploads = uploads})) {
				for (const assets::Upright& upright : stretch.uprights) {
					const glm::vec2 fromCamera = stretch.origin - renderFrame.meters(camera.center());
					streamed.push_back({upright.position + fromCamera, upright.anchorY + fromCamera.y, upright.strip});
				}
			}
			views->endFrame();
			camera.setBuildings(nullptr);
			return streamed;
		};

		const std::vector<Streamed> near = streamedAt(world::test::kLandingPlace);
		ASSERT_FALSE(near.empty());
		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			SCOPED_TRACE(place.name);
			const std::vector<Streamed> there = streamedAt(place);
			ASSERT_EQ(there.size(), near.size());
			for (std::size_t index = 0; index < near.size(); ++index) {
				EXPECT_EQ(there[index].strip, near[index].strip);
				EXPECT_LT(glm::distance(there[index].position, near[index].position), ecs::test::kPlaceRoundingMeters);
				EXPECT_NEAR(there[index].anchorY, near[index].anchorY, ecs::test::kPlaceRoundingMeters);
			}
		}
	}

	/// Walls that stand turned, each as its place has it.
	class WallTurnsTest : public WallLevelsTest {
	  protected:
		/// A square of built walls, `side` millimetres, from its north-west corner. Its frame, which stands there.
		world::Frame square(const world::WorldPoint& corner, std::int64_t side) {
			const world::Frame			 frame = world::Frame::at(corner);
			const std::array<Vec2i64, 4> corners{{{0, 0}, {side, 0}, {side, side}, {0, side}}};
			for (std::size_t from = 0; from < corners.size(); ++from) {
				wall(frame, corners[from], corners[(from + 1) % corners.size()]);
			}
			return frame;
		}

		/// One frame of a view of the game's shape, by the views alone.
		void look3072(float zoom) {
			camera.setZoom(zoom);
			buildings.sync(world);
			camera.setBuildings(&buildings);
			const assets::RenderFrame renderFrame(camera, kWidth, kHeight, kBasePixelsPerMeter);
			sync(&renderFrame);
			worldview::UploadBudget uploads;
			graphsInView = views->beginFrame({.frame = renderFrame, .uploads = uploads}).size();
			views->endFrame();
		}

		/// So many metres east of longitude 23.1 along a circle of latitude.
		static world::WorldPoint alongLatitude(double latitude, double east) {
			return world::test::pointAt({"", latitude, 23.1 + east / (worldgen::kEarthRadiusMeters * std::cos(latitude * kDegree) * kDegree)});
		}

		static constexpr int kWidth = 3072;
		static constexpr int kHeight = 1728;
		worldview::Buildings buildings;
	};

	// Two houses half a degree apart, 8.6 km from the pole. The one whose turn passes half a degree as the view pans is
	// drawn turned until then, and is then laid again, alone; the level it draws at stays until its replacement lands. A
	// change of the other house lays nothing again.
	TEST_F(WallTurnsTest, OnlyTheHouseThatTurnsIsLaidAgain) {
		const world::WorldPoint turning = world::test::pointAt({"", 89.92271, 77.0});
		const world::Frame		other = square(turning + glm::dvec2(75.0, 0.0), 4000); // too far to be one structure with it
		square(turning, 4000);
		const auto lookFrom = [&](double turned) { camera.setCenter(middleTurning(turning, turned)); };
		viewportPixels = 12000;
		lookFrom(0.1);
		constexpr float kFine = 48.0F;
		const auto		allFine = [&](const worldview::WallViewsReport& report) {
			 return report.stepsBehind == 0 && std::ranges::all_of(report.graphs, [&](const worldview::WallGraphReport& graph) { return graph.level == kFine; });
		};
		framesUntil(kFine, false, allFine);
		const std::uint64_t builds = views->report().viewBuilds;

		lookFrom(0.3);
		frame(kFine);
		EXPECT_EQ(views->laidAgain(), 0U);
		EXPECT_EQ(views->report().viewBuilds, builds);
		EXPECT_NEAR(views->drawnTurn(0), -0.2 * kDegree, 1e-5);
		EXPECT_NEAR(views->drawnTurn(1), 0.3 * kDegree, 1e-6);

		lookFrom(0.7);
		framesUntil(kFine, false, [&](const worldview::WallViewsReport& report) {
			EXPECT_TRUE(std::ranges::all_of(report.graphs, [&](const worldview::WallGraphReport& graph) { return graph.level == kFine; }))
				<< "a wall drew blurred while its new view was built";
			return std::abs(views->drawnTurn(1) - 0.2 * kDegree) < 1e-6;
		});
		EXPECT_EQ(views->laidAgain(), 1U);
		EXPECT_NEAR(views->drawnTurn(0), 0.2 * kDegree, 1e-5);
		framesUntil(kFine, false, allFine);

		const std::uint64_t before = views->report().viewBuilds;
		wall(other, {-7000, -8000}, {-2000, -8000});
		framesUntil(kFine, false, allFine);
		EXPECT_EQ(views->laidAgain(), 1U);
		EXPECT_EQ(views->report().viewBuilds, before + 1) << "the new wall's alone";
	}

	// Over a border between chunks, with two houses turned four degrees apart, the trees, the walls, and the people of both
	// sides draw in the order they stand down the screen.
	TEST_F(WallTurnsTest, TreesWallsAndPeopleSortOverABorderOfTwoTurns) {
		const world::WorldPoint start = world::test::origin(world::test::pointAt(kTurningPlace).chunk());
		double					border = 0.0;
		while ((start + glm::dvec2(border, 0.0)).chunk() == start.chunk()) {
			border += 0.5;
		}
		const std::array<world::Frame, 2> houses{
			square(start + glm::dvec2(border - 8.0, -2.0), 4000), square(start + glm::dvec2(border + 62.0, 1.0), 4000)
		};
		buildings.sync(world);
		camera.setBuildings(&buildings);
		assets::PlacementExecutor				 executor(assets::AssetRegistry::Get());
		std::vector<world::ChunkCoordinate>		 chunks;
		std::vector<assets::SpatialIndex>		 grown;
		std::vector<world::WorldPoint>			 treePlaces;
		for (int number = 0; number < 80; ++number) {
			const double			east = number % 2 == 0 ? -0.4 - number * 0.35 : 0.4 + number * 0.75;
			const world::WorldPoint place = start + glm::dvec2(border + east, -10.0 + ((number * 7) % 40) * 0.5);
			assets::PlacedEntity	tree;
			tree.defName = "Tree";
			tree.isTallOccluder = true;
			tree.offset = assets::ChunkOffset::of(place);
			tree.templateId = static_cast<std::uint32_t>(1000 + treePlaces.size());
			treePlaces.push_back(place);
			auto of = std::ranges::find(chunks, place.chunk());
			if (of == chunks.end()) {
				chunks.push_back(place.chunk());
				grown.emplace_back();
				of = chunks.end() - 1;
			}
			grown[static_cast<std::size_t>(of - chunks.begin())].insert(tree);
		}
		ASSERT_GE(chunks.size(), 2U);
		for (std::size_t chunk = 0; chunk < chunks.size(); ++chunk) {
			assets::AsyncChunkPlacementResult result{};
			result.coord = chunks[chunk];
			result.spatialIndex = std::move(grown[chunk]);
			executor.storeChunkResult(std::move(result));
		}
		const world::WorldPoint middle = start + glm::dvec2(border + 29.0, 0.0);
		camera.setZoom(1.0F);
		const assets::DrawBound				everywhere = assets::DrawBound::everywhere();
		assets::WorldDepthGather			gather;
		std::vector<assets::DepthSortItem>	items;
		for (const double turned : {0.0, 0.4, 4.0, -4.0, 8.0}) {
			SCOPED_TRACE(turned);
			camera.setCenter(middleTurning(middle, turned));
			const assets::RenderFrame view(camera, kWidth, kHeight, kBasePixelsPerMeter);
			// Someone half a metre before and behind the middle of each house's walls that face down and up the ground.
			std::vector<assets::EntitySprite> people;
			struct Beside {
				std::size_t house;
				float		wallNorth;
				float		off;
			};
			std::vector<Beside> beside;
			for (std::size_t house = 0; house < houses.size(); ++house) {
				for (const float wallNorth : {-2.0F, 2.0F}) {
					for (const float off : {-0.5F, 0.5F}) {
						const glm::vec2		 there = view.meters(houses[house].point(glm::dvec2(2.0, 2.0 + wallNorth + off)));
						assets::EntitySprite person;
						person.position = there;
						person.anchorY = there.y;
						person.templateId = static_cast<std::uint32_t>(2000 + people.size());
						people.push_back(person);
						beside.push_back({house, wallNorth, off});
					}
				}
			}
			views = std::make_unique<worldview::WallViews>();
			sync(&view);
			worldview::UploadBudget					   uploads;
			const std::span<const assets::WallStretch> stretches = views->beginFrame({.frame = view, .uploads = uploads});
			ASSERT_EQ(stretches.size(), 2U);
			gather.gather({.executor = executor, .viewChunks = chunks, .dynamicEntities = &people, .frame = view, .drawBound = everywhere, .dynamicOrigin = {0.0F, 0.0F}}, stretches, items);

			float		last = -1e9F;
			std::size_t trees = 0;
			std::size_t walls = 0;
			for (std::size_t place = 0; place < items.size(); ++place) {
				const assets::DepthSortItem& item = items[place];
				float						 down = item.anchorY;
				if (item.upright->templateId >= 1000 && item.upright->templateId < 2000) {
					const world::WorldPoint& grows = treePlaces[item.upright->templateId - 1000];
					down = view.meters(camera.ground().footing(grows.chunk()), grows).y;
					EXPECT_NEAR(item.position.y, down, ecs::test::kPlaceRoundingMeters);
					++trees;
				}
				EXPECT_GE(down, last - ecs::test::kPlaceRoundingMeters) << "item " << place << " stands higher on the screen than the one before it";
				last = std::max(last, down);
			}
			const assets::VisibleBounds shown = view.visible(0.0F);
			const auto					isShown = [&](const world::WorldPoint& grows) {
				 const glm::vec2 at = view.meters(camera.ground().footing(grows.chunk()), grows);
				 return at.x >= shown.minX && at.x <= shown.maxX && at.y >= shown.minY && at.y <= shown.maxY;
			};
			EXPECT_GE(trees, static_cast<std::size_t>(std::ranges::count_if(treePlaces, isShown)));
			EXPECT_GE(trees, 70U);
			for (std::size_t who = 0; who < people.size(); ++who) {
				const auto		me = std::ranges::find_if(items, [&](const assets::DepthSortItem& item) { return item.upright->templateId == 2000 + who; });
				ASSERT_NE(me, items.end());
				// The strip of the wall he stands at: the one whose anchor is nearest the wall's middle.
				const glm::vec2 at = view.meters(houses[beside[who].house].point(glm::dvec2(2.0, 2.0 + beside[who].wallNorth)));
				const float		wallDown = at.y;
				const float		across = at.x;
				for (auto strip = items.begin(); strip != items.end(); ++strip) {
					if (strip->upright->wallGraph != beside[who].house) {
						continue;
					}
					const auto* const drawn = views->strip(strip->upright->wallGraph, strip->upright->strip);
					if (drawn == nullptr || std::abs(strip->anchorY - wallDown) > 0.25F || strip->position.x + drawn->range.minX > across ||
						strip->position.x + drawn->range.maxX < across) {
						continue;
					}
					++walls;
					EXPECT_EQ(beside[who].off > 0.0F, strip < me) << "house " << beside[who].house << ", " << beside[who].off << " m from its wall";
				}
			}
			EXPECT_GE(walls, people.size());
			views->endFrame();
		}
	}

	// A square building panned from the middle of the screen to either edge is drawn at no turn at all, so its level and
	// upright edges stay on whole pixels, and nothing is laid again.
	TEST_F(WallTurnsTest, ASquareBuildingPannedAcrossTheScreenStaysSquare) {
		const auto pannedOver = [&](double latitude, std::int64_t side, auto check) {
			world = construction::ConstructionWorld{};
			buildings = worldview::Buildings{};
			views = std::make_unique<worldview::WallViews>();
			const world::Frame house = square(world::test::pointAt({"", latitude, 23.1}), side);
			const double	   half = static_cast<double>(side) * 0.0005;
			for (const float zoom : world::kZoomLevels) {
				const double halfScreen = 0.5 * kWidth / (kBasePixelsPerMeter * zoom);
				for (int step = -8; step <= 8; ++step) {
					camera.setCenter(house.point(glm::dvec2(half - halfScreen * step / 8.0, half)));
					look3072(zoom);
					ASSERT_EQ(graphsInView, 1U);
					check(zoom);
				}
			}
		};
		for (const std::int64_t side : {10'000, 50'000}) {
			for (const double latitude : {0.0, 28.7, 45.0, 60.0, 70.0, 80.0}) {
				SCOPED_TRACE(::testing::Message() << side << " mm at " << latitude << " degrees");
				pannedOver(latitude, side, [&](float zoom) { ASSERT_EQ(views->drawnTurn(0), 0.0F) << "zoom " << zoom; });
				EXPECT_EQ(views->laidAgain(), 0U);
				EXPECT_EQ(views->report().viewBuilds, 1U);
			}
			// Nearer the pole, where houses do turn, no corner moves a whole pixel yet.
			pannedOver(88.0, side, [&](float zoom) {
				const double corner = static_cast<double>(side) * 0.001 * std::numbers::sqrt2;
				EXPECT_LT(std::abs(views->drawnTurn(0)) * corner * kBasePixelsPerMeter * zoom, 1.0) << side << " mm, zoom " << zoom;
			});
		}
	}

	// A town the view turns at once is laid again within the frame's time, a few houses at a time from where the last frame
	// stopped, so every one has its go.
	TEST_F(WallTurnsTest, ATownIsLaidAgainAFewHousesAFrame) {
		constexpr std::uint64_t kHouses = 48;
		const world::WorldPoint start = world::test::pointAt(kTurningPlace);
		for (std::uint64_t house = 0; house < kHouses; ++house) {
			square(start + glm::dvec2(static_cast<double>(house % 12) * 8.0, static_cast<double>(house / 12) * 8.0), 4000);
		}
		camera.setCenter(start);
		look3072(world::kZoomLevels.front());
		const double before = views->report().graphs.back().turn;
		camera.setCenter(middleTurning(start, 20.0));
		look3072(world::kZoomLevels.front());
		const std::uint64_t first = views->laidAgain();
		EXPECT_GE(first, 1U);
		EXPECT_LT(first, kHouses) << "one frame laid the whole town";
		// A view that swings to and fro has the first houses due again every frame, and a slow machine lays one a frame.
		const auto lastIsLaid = [&] { return views->report().graphs.back().turn != before; };
		for (std::uint64_t frames = 0; frames < kHouses && !lastIsLaid(); ++frames) {
			camera.setCenter(middleTurning(start, frames % 2 == 0 ? 25.0 : 20.0));
			look3072(world::kZoomLevels.front());
		}
		EXPECT_TRUE(lastIsLaid());
	}

	// A pan of 100 km past a house every two, zoomed all the way out, lays no wall again. Past a town 51 km from a pole
	// each house is laid again a step or two at that zoom, and at the game's own zoom none is.
	TEST_F(WallTurnsTest, APanOfAHundredKilometresLaysNoWallAgain) {
		for (const double latitude : {28.7, 45.0, 60.0, 80.0}) {
			world = construction::ConstructionWorld{};
			buildings = worldview::Buildings{};
			for (int house = 0; house < 50; ++house) {
				square(alongLatitude(latitude, house * 2000.0 + 45.0), 10'000);
			}
			views = std::make_unique<worldview::WallViews>();
			for (double east = 0.0; east <= 100'000.0; east += 100.0) {
				camera.setCenter(alongLatitude(latitude, east));
				look3072(world::kZoomLevels.front());
			}
			EXPECT_EQ(views->laidAgain(), 0U) << latitude;
			EXPECT_EQ(views->report().viewBuilds, 50U) << latitude;
		}

		world = construction::ConstructionWorld{};
		buildings = worldview::Buildings{};
		const world::WorldPoint start = world::test::pointAt({"", 89.5413, 77.0});
		for (int house = 0; house < 64; ++house) {
			square(start + glm::dvec2((house % 8) * 16.0, (house / 8) * 16.0), 10'000);
		}
		for (const float zoom : {world::kZoomLevels.front(), 3.0F}) {
			views = std::make_unique<worldview::WallViews>();
			for (double east = -1500.0; east <= 1500.0; east += 5.0) {
				camera.setCenter(start + glm::dvec2(east, 55.0));
				look3072(zoom);
			}
			EXPECT_LE(views->laidAgain(), zoom == 3.0F ? 0U : 64U * 4U);
		}
	}

} // namespace
