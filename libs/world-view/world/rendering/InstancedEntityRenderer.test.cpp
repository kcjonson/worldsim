// The parts item draw path on the null backend (rotatable-placed-items 10): the renderer's first frame builds every
// view it draws before it draws, so nothing waits on the builder; the placement ghost and the installed item share one
// view cache; a view config change swaps each view once its replacement is up; and a stream record made before a
// registry clear is never read. And the whole upright pass over walls partly in view (walls-with-height 8.3): the
// strips' planner meshes stay within the count the stream gives.

#include "world/rendering/InstancedEntityRenderer.h"
#include <construction/ConstructionPoints.test.h>

#include "BaseShader.h"
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>

#include <assets/AssetBootstrap.h>
#include <assets/AssetRegistry.test.h>
#include <assets/ConstructionRegistry.h>
#include <assets/ItemView.h>
#include <assets/PartsAsset.test.h>
#include <assets/ViewConfig.h>
#include <assets/figure/FigureMesh.h>
#include <assets/placement/DrawBound.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/RenderContext.h>
#include <assets/placement/WorldDepthSort.h>
#include <cedar/utils/Log.h>
#include <construction/ConstructionWorld.h>
#include <core/Vec2i64.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

	// Places in these tests are metres from the landing.
	const world::WorldPoint kLanding = world::test::earthOrigin();

	using namespace assets::parts_fixtures;

	constexpr int	kViewportWidth = 800;
	constexpr int	kViewportHeight = 600;
	constexpr float kPixelsPerMeter = 8.0F;

	class ItemFirstFrameTest : public PartsTest {
	  protected:
		void SetUp() override {
			PartsTest::SetUp();
			cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
			cedar::Primitives::setViewport(kViewportWidth, kViewportHeight);
			writeDef(
				"Box", "<detailLevels>8, 24, 80</detailLevels><parts>" + block("box", -0.6F, -0.3F, 0.6F, 0.3F, 0.0F, 0.8F) + "</parts><placements>" +
						   place("box") + "</placements>"
			);
			ASSERT_NE(load("Box"), nullptr);
			box = assets::AssetRegistry::Get().templateId("Box", {});
			ASSERT_NE(box, 0U);
		}

		void TearDown() override {
			renderer.reset(); // its meshes go while the backend is there
			cedar::Primitives::shutdown();
			PartsTest::TearDown();
		}

		// One record a strip of a box at each turn, 3 m apart along a row, as DynamicEntityRenderSystem makes them.
		void placeBoxes(const std::vector<double>& degrees) {
			records.clear();
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			for (size_t i = 0; i < degrees.size(); ++i) {
				const assets::ItemLayout* layout = registry.stripLayout(box, assets::turnQuantaFromDegrees(degrees[i]));
				const glm::vec2			  position{static_cast<float>(i) * 3.0F, 0.0F};
				for (uint32_t strip = 0; strip < layout->layout.strips.size(); ++strip) {
					assets::EntitySprite record;
					record.templateId = box;
					record.position = position;
					record.anchorY = position.y + layout->layout.strips[strip].anchorLocalY;
					record.itemLayout = layout;
					record.strip = strip;
					record.layoutGeneration = registry.generation();
					records.push_back(record);
				}
			}
		}

		// One frame over the records with the camera at `zoom` over the row.
		worldview::RenderStats frame(float zoom) {
			uprights.clear();
			for (const assets::EntitySprite& record : records) {
				uprights.push_back(assets::uprightOf(record));
			}
			std::vector<assets::DepthSortItem> items;
			for (const assets::Upright& upright : uprights) {
				items.push_back({upright.anchorY, &upright});
			}
			std::stable_sort(items.begin(), items.end(), [](const assets::DepthSortItem& left, const assets::DepthSortItem& right) {
				return left.anchorY < right.anchorY;
			});
			world::WorldCamera camera;
			camera.setCenter(kLanding + glm::vec2(6.0F, 0.0F));
			camera.setZoom(zoom);
			const assets::PlacementExecutor				executor(assets::AssetRegistry::Get());
			const assets::DrawBound						bound = assets::DrawBound::everywhere();
			const assets::RenderFrame					frame(camera, kViewportWidth, kViewportHeight, kPixelsPerMeter);
			const assets::RenderContext					context{
								.executor = executor,
								.viewChunks = {},
								.dynamicEntities = &records,
								.frame = frame,
								.drawBound = bound,
								.dynamicOrigin = frame.meters(kLanding),
			};
			worldview::RenderStats	stats;
			worldview::UploadBudget uploads;
			renderer->emitSorted(items, static_cast<uint32_t>(items.size()), context, stats, uploads, walls);
			return stats;
		}

		uint32_t							   box = 0;
		std::unique_ptr<worldview::InstancedEntityRenderer> renderer;
		worldview::WallViews				   walls; // none built: the stream here holds no wall
		std::vector<assets::EntitySprite>	   records;
		std::vector<assets::Upright>		   uprights;
	};

	// Lets a test's log sink go however the test ends: declared after what the sink's context points at, so it goes first.
	struct SinkReset {
		SinkReset() = default;
		SinkReset(const SinkReset&) = delete;
		SinkReset& operator=(const SinkReset&) = delete;
		~SinkReset() { cedar::Logger::setSink(nullptr, nullptr); }
	};

	// Puts the tests' view config back however a test that changes it ends.
	struct ViewConfigReset {
		ViewConfigReset() = default;
		ViewConfigReset(const ViewConfigReset&) = delete;
		ViewConfigReset& operator=(const ViewConfigReset&) = delete;
		~ViewConfigReset() { (void)assets::loadTestViewConfig(); }
	};

} // namespace

// At the reference density (24 px/m) and zoomed in (80 px/m) alike, the first frame draws every item at the level it
// wants, with nothing left for the builder.
TEST_F(ItemFirstFrameTest, TheFirstFrameDrawsEveryItemAtItsLevelWithNothingPending) {
	for (const float density : {24.0F, 80.0F}) {
		renderer = std::make_unique<worldview::InstancedEntityRenderer>();
		placeBoxes({0.0, 35.0, 90.0, 271.0});
		const worldview::RenderStats stats = frame(density / kPixelsPerMeter);
		const auto&					 levels = renderer->levelStats();
		EXPECT_EQ(levels.pendingRequests, 0U) << density << " px/m";
		ASSERT_EQ(levels.viewUses.size(), 1U) << density << " px/m";
		EXPECT_EQ(levels.viewUses.front().pixelsPerMeter, density);
		EXPECT_EQ(levels.viewUses.front().instances, 4U) << "every box";
		EXPECT_GE(stats.itemDrawCalls, 1U);
		EXPECT_EQ(levels.residentViews, density == 24.0F ? 4U : 8U) << "each turn's reference view, and its finer one when zoomed in";
	}
}

// A figure's mesh is uploaded the frame it is first drawn, whichever of its slices are, drawn from there while it is the
// one he has, and let go the frame it is not. Another build where the last one's memory was is another mesh.
TEST_F(ItemFirstFrameTest, AFiguresMeshIsUploadedOnceAndLetGoWhenItIsNotDrawn) {
	renderer = std::make_unique<worldview::InstancedEntityRenderer>();
	assets::FigureMesh mesh;
	mesh.mesh.vertices = {{0.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}, {1.0F, 1.0F}};
	mesh.mesh.colors.resize(4);
	mesh.mesh.indices = {0, 1, 2, 1, 2, 3};
	mesh.slices.resize(2);
	mesh.slices[0].indexCount = 3;
	mesh.slices[1].firstIndex = 3;
	mesh.slices[1].indexCount = 3;
	mesh.number = 1;
	for (uint32_t slice = 0; slice < 2; ++slice) {
		assets::EntitySprite& record = records.emplace_back();
		record.anchorY = static_cast<float>(slice);
		record.figureMesh = &mesh;
		record.figureSlice = slice;
	}
	frame(3.0F);
	EXPECT_EQ(renderer->levelStats().figureUploads, 1U);
	const size_t bytes = renderer->levelStats().figureBytes;
	EXPECT_GT(bytes, 0U);
	frame(3.0F);
	EXPECT_EQ(renderer->levelStats().figureUploads, 0U);
	EXPECT_EQ(renderer->levelStats().figureBytes, bytes);

	mesh.number = 2;
	frame(3.0F);
	EXPECT_EQ(renderer->levelStats().figureUploads, 1U);
	EXPECT_EQ(renderer->levelStats().figureBytes, bytes) << "the last one's is let go";
	records.clear();
	frame(3.0F);
	EXPECT_EQ(renderer->levelStats().figureBytes, 0U);
}

// A def that breaks rule 12, loaded as the game loads (no rule 12): at a turn past the view vertex limit its view fails
// on every build path (the first frame's on the task pool, a later item's reference view on this thread, a finer level
// from the builder), is built and logged once however many frames follow, and the item draws nothing there, while the
// same def at 0 degrees draws every frame.
TEST_F(ItemFirstFrameTest, AViewPastTheLimitFailsOnceOnEveryBuildPathAndOtherTurnsDraw) {
	writeOverflowingBox("Overflowing");
	ASSERT_NE(load("Overflowing", assets::AssetChecks::Game), nullptr);
	box = assets::AssetRegistry::Get().templateId("Overflowing", {});
	ASSERT_NE(box, 0U);
	const auto drawnBoxes = [&] {
		uint32_t drawn = 0;
		for (const auto& use : renderer->levelStats().viewUses) {
			drawn += use.instances;
		}
		return drawn;
	};
	struct Lines {
		std::atomic<int> count{0};
		std::string		 containing;
	};
	Lines lines;
	cedar::Logger::setSink(
		[](void* context, const cedar::LogRecord& record) {
			auto* counted = static_cast<Lines*>(context);
			if (std::string_view(record.message).find(counted->containing) != std::string_view::npos) {
				++counted->count;
			}
		},
		&lines
	);
	const SinkReset sinkReset;
	const auto framesOf = [&](int frames, float zoom) {
		for (int index = 0; index < frames; ++index) {
			frame(zoom);
			EXPECT_EQ(drawnBoxes(), 1U) << "the box at 0 degrees, not the one at 135, frame " << index;
		}
	};

	// The first frame builds both reference views on the task pool.
	lines.containing = "Overflowing: view at 135 degrees, 24 px/m";
	renderer = std::make_unique<worldview::InstancedEntityRenderer>();
	placeBoxes({0.0, 135.0});
	framesOf(30, 3.0F);
	EXPECT_EQ(lines.count.load(), 1);

	// An item that appears later builds its reference view on this thread, as it first wants it.
	lines.count = 0;
	renderer = std::make_unique<worldview::InstancedEntityRenderer>();
	placeBoxes({0.0});
	frame(3.0F);
	placeBoxes({0.0, 135.0});
	framesOf(30, 3.0F);
	EXPECT_EQ(lines.count.load(), 1);

	// A finer level comes from the builder pool, once the camera wants it.
	lines.count = 0;
	lines.containing = "Overflowing: view at 135 degrees, 80 px/m";
	renderer = std::make_unique<worldview::InstancedEntityRenderer>();
	placeBoxes({0.0, 135.0});
	frame(3.0F);
	for (int frames = 0; frames < 10000 && (frames == 0 || renderer->levelStats().pendingRequests > 0); ++frames) {
		frame(10.0F);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	EXPECT_EQ(renderer->levelStats().pendingRequests, 0U);
	framesOf(30, 10.0F);
	EXPECT_EQ(lines.count.load(), 1);
}

namespace {

	uint32_t drawnBoxesOf(const worldview::InstancedEntityRenderer& renderer) {
		uint32_t drawn = 0;
		for (const auto& use : renderer.levelStats().viewUses) {
			drawn += use.instances;
		}
		return drawn;
	}

	// Runs `text` as the view config, as the dev verb does.
	assets::ViewConfigReload reloadWith(const std::string& text) {
		const assets::TempAssetFolder config;
		config.write(assets::kViewConfigFile, text);
		return assets::reloadViewConfig("restart the game to take it", config.root);
	}

	// kTestViewXml with each `from` replaced by its `to`.
	std::string testViewXmlWith(std::initializer_list<std::pair<std::string, std::string>> changes) {
		std::string text = assets::kTestViewXml;
		for (const auto& [from, to] : changes) {
			const size_t at = text.find(from);
			EXPECT_NE(at, std::string::npos) << from;
			text.replace(at, from.size(), to);
		}
		return text;
	}

} // namespace

// One item view cache (rotatable-placed-items 10, 14.4): the placement ghost's view is built into the renderer's cache,
// on the CPU alone, a pending install's ask for its layout keeps that reference view past the release window, and the
// item a colonist installs there uploads it and draws on its first frame. The view is built once in all.
TEST_F(ItemFirstFrameTest, PlacingAnItemAndHavingItInstalledBuildsItsViewOnce) {
	constexpr float		   kReferenceDensity = 24.0F;
	constexpr float		   kReferenceZoom = kReferenceDensity / kPixelsPerMeter;
	constexpr int		   kPastTheReleaseWindow = 1900;
	const uint32_t		   turn = assets::turnQuantaFromDegrees(35.0);
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	renderer = std::make_unique<worldview::InstancedEntityRenderer>();

	// The ghost, dragged to 35 degrees and placed there.
	for (int index = 0; index < 5; ++index) {
		frame(kReferenceZoom);
		ASSERT_NE(renderer->ghostView(box, turn, kReferenceDensity), nullptr) << "drawn from the frame it is first wanted";
	}
	EXPECT_EQ(renderer->viewBuilds(), 1U);
	EXPECT_EQ(renderer->levelStats().residentViews, 0U) << "the ghost draws on the CPU; nothing is on the GPU for it";

	// The crate waits for a colonist: its target asks for the layout every frame, as DynamicEntityRenderSystem does, and
	// draws no ghost while it is carried.
	for (int index = 0; index < kPastTheReleaseWindow; ++index) {
		registry.releaseUnaskedLayouts();
		ASSERT_NE(registry.stripLayout(box, turn), nullptr);
		frame(kReferenceZoom);
	}
	const std::optional<worldview::InstancedEntityRenderer::CachedView> pending = renderer->cachedView(box, turn, 1);
	ASSERT_TRUE(pending.has_value()) << "the reference view stays while the install is pending";
	EXPECT_EQ(pending->state, worldview::ViewState::Built);

	// Installed: uploaded and drawn on its first frame, nothing built, nothing left for the builder.
	placeBoxes({35.0});
	const worldview::RenderStats installed = frame(kReferenceZoom);
	EXPECT_GE(installed.itemDrawCalls, 1U);
	EXPECT_EQ(renderer->levelStats().pendingRequests, 0U);
	EXPECT_EQ(renderer->cachedView(box, turn, 1)->state, worldview::ViewState::Ready);
	EXPECT_EQ(renderer->viewBuilds(), 1U) << "the ghost's build is the installed item's view";

	// A ghost's view at a turn nothing stands at goes once the ghost stops drawing it.
	ASSERT_NE(renderer->ghostView(box, assets::turnQuantaFromDegrees(50.0), kReferenceDensity), nullptr);
	for (int index = 0; index < 3; ++index) {
		frame(kReferenceZoom);
	}
	EXPECT_FALSE(renderer->cachedView(box, assets::turnQuantaFromDegrees(50.0), 1).has_value());
	EXPECT_EQ(renderer->levelStats().residentViews, 1U);
}

// A ghost held still where the camera's level isn't the reference builds two views, the reference and the camera's
// level, and keeps the reference it no longer draws for as long as it shows; a sweep through turns one frame each
// builds one view a turn, the reference, since a turn passed through in a frame never asks for the camera's level.
TEST_F(ItemFirstFrameTest, AGhostHeldStillBuildsTwoViewsAndASweepOneATurn) {
	constexpr float kFineDensity = 80.0F;
	constexpr float kFineZoom = kFineDensity / kPixelsPerMeter;
	const uint32_t	turn = assets::turnQuantaFromDegrees(35.0);
	renderer = std::make_unique<worldview::InstancedEntityRenderer>();
	for (int index = 0; index < 60; ++index) {
		frame(kFineZoom);
		ASSERT_NE(renderer->ghostView(box, turn, kFineDensity), nullptr) << "frame " << index;
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	for (int index = 0; index < 5000 && renderer->levelStats().pendingRequests > 0; ++index) {
		frame(kFineZoom);
		ASSERT_NE(renderer->ghostView(box, turn, kFineDensity), nullptr);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	EXPECT_EQ(renderer->viewBuilds(), 2U) << "the reference and the camera's level, once each";
	ASSERT_TRUE(renderer->cachedView(box, turn, 1).has_value()) << "the reference stays while the ghost shows";
	ASSERT_TRUE(renderer->cachedView(box, turn, 2).has_value());
	EXPECT_EQ(renderer->cachedView(box, turn, 2)->state, worldview::ViewState::Built);

	const uint64_t before = renderer->viewBuilds();
	for (int step = 1; step <= 20; ++step) {
		frame(kFineZoom);
		ASSERT_NE(renderer->ghostView(box, assets::turnQuantaFromDegrees(35.0 + step), kFineDensity), nullptr);
	}
	EXPECT_EQ(renderer->viewBuilds() - before, 20U);
	EXPECT_EQ(renderer->levelStats().residentViews, 0U) << "nothing the ghost alone wants reaches the GPU";
}

// A change of the view config's face tone and height ratio (rotatable-placed-items 10), and a second change while the
// first one's replacements are under way: every item draws on every frame from a view of one of the three revisions,
// and ends drawing the last one's, built under the last config; the registry's kept layouts follow the new height
// ratio, with the same strips and anchors.
TEST_F(ItemFirstFrameTest, AViewConfigChangeSwapsEachViewWhenItsReplacementIsUp) {
	constexpr float			  kZoom = 3.0F;
	const std::vector<double> degrees{0.0, 35.0, 90.0, 271.0};
	renderer = std::make_unique<worldview::InstancedEntityRenderer>();
	placeBoxes(degrees);
	frame(kZoom);
	const uint64_t before = assets::GameViewConfig::Get().revision();

	const assets::ViewConfigReload reload =
		reloadWith(testViewXmlWith({{"tone=\"0.56\"", "tone=\"0.40\""}, {"<heightRatio>0.35</heightRatio>", "<heightRatio>0.50</heightRatio>"}}));
	ASSERT_TRUE(reload.refusals.empty());
	EXPECT_EQ(reload.changed, (std::vector<std::string>{"heightRatio", "faceTone anchor"}));
	const uint64_t middle = assets::GameViewConfig::Get().revision();
	ASSERT_NE(middle, before);

	assets::AssetRegistry&		   registry = assets::AssetRegistry::Get();
	const assets::AssetDefinition* def = registry.getDefinition("Box");
	for (const double turn : degrees) {
		const assets::ItemLayout* kept = registry.stripLayout(box, assets::turnQuantaFromDegrees(turn));
		const assets::StripLayout fresh = assets::stripLayout(*def, assets::turnQuantaFromDegrees(turn), assets::GameViewConfig::Get().config());
		ASSERT_EQ(kept->layout.strips.size(), fresh.strips.size()) << turn;
		for (size_t strip = 0; strip < fresh.strips.size(); ++strip) {
			EXPECT_EQ(kept->layout.strips[strip].anchorLocalY, fresh.strips[strip].anchorLocalY);
			EXPECT_EQ(kept->layout.strips[strip].minY, fresh.strips[strip].minY) << "the kept layout follows the height ratio";
		}
	}

	uint64_t   last = middle;
	const auto everyItemDraws = [&](int index) {
		bool swapped = true;
		for (const double turn : degrees) {
			const auto cached = renderer->cachedView(box, assets::turnQuantaFromDegrees(turn), 1);
			EXPECT_TRUE(cached.has_value() && cached->state == worldview::ViewState::Ready && cached->mesh != nullptr)
				<< turn << " degrees, frame " << index;
			if (!cached.has_value()) {
				return false;
			}
			EXPECT_TRUE(cached->revision == before || cached->revision == middle || cached->revision == last);
			swapped = swapped && cached->revision == last;
		}
		EXPECT_EQ(drawnBoxesOf(*renderer), degrees.size()) << "every item draws on every frame, frame " << index;
		return swapped;
	};

	// A frame of the first change's replacements under way, then a second change.
	frame(kZoom);
	(void)everyItemDraws(0);
	ASSERT_TRUE(reloadWith(testViewXmlWith({{"tone=\"0.56\"", "tone=\"0.20\""}, {"<heightRatio>0.35</heightRatio>", "<heightRatio>0.50</heightRatio>"}}))
					.refusals.empty());
	last = assets::GameViewConfig::Get().revision();
	ASSERT_NE(last, middle);

	bool allSwapped = false;
	int	 framesDrawingOld = 0;
	for (int index = 1; index < 10000 && !allSwapped; ++index) {
		frame(kZoom);
		allSwapped = everyItemDraws(index);
		framesDrawingOld += allSwapped ? 0 : 1;
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	ASSERT_TRUE(allSwapped) << "every view swapped to the last change's replacement";
	EXPECT_GE(framesDrawingOld, 1) << "at least one frame after the change drew views of an earlier revision";
	for (const double turn : degrees) {
		const auto			   cached = renderer->cachedView(box, assets::turnQuantaFromDegrees(turn), 1);
		const assets::ItemView fresh = assets::buildItemMesh(*def, assets::turnQuantaFromDegrees(turn), 1, assets::GameViewConfig::Get().config());
		ASSERT_EQ(cached->mesh->colors.size(), fresh.mesh.colors.size()) << turn;
		for (size_t vertex = 0; vertex < fresh.mesh.colors.size(); ++vertex) {
			EXPECT_EQ(cached->mesh->colors[vertex].r, fresh.mesh.colors[vertex].r) << turn << " degrees, vertex " << vertex;
			EXPECT_EQ(cached->mesh->vertices[vertex].y, fresh.mesh.vertices[vertex].y) << turn << " degrees, vertex " << vertex;
		}
	}
}

// A config change under which a view the item draws, and its parts template, are refused (faces whose art showed no
// longer plain, past the vertex limit): the template's old mesh stays readable for whoever holds it while the registry
// has none; the slot goes Failed at the new revision with one log line and frees its old view; the item draws nothing
// there; and a crate's template, drawn through the template path, draws nothing either.
TEST_F(ItemFirstFrameTest, AConfigChangeThatRefusesAViewAndItsTemplateDrawsNothingThere) {
	const ViewConfigReset configReset;
	ASSERT_TRUE(reloadWith(testViewXmlWith({{"faceDetailMinWidthMeters=\"0.04\"", "faceDetailMinWidthMeters=\"1\""}})).refusals.empty());
	writeOverflowingBox("Overflowing", false, 135.0F); // its art faces show at the item's turn 0
	ASSERT_NE(load("Overflowing", assets::AssetChecks::Game), nullptr);
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	box = registry.templateId("Overflowing", {});
	const cedar::TessellatedMesh* plainTemplate = registry.getTemplate(box);
	ASSERT_NE(plainTemplate, nullptr) << "every face plain, under the limit";
	const size_t plainVertices = plainTemplate->vertices.size();

	struct Lines {
		std::atomic<int> count{0};
	};
	Lines lines;
	cedar::Logger::setSink(
		[](void* context, const cedar::LogRecord& record) {
			if (std::string_view(record.message).find("Overflowing: view at 0 degrees") != std::string_view::npos) {
				++static_cast<Lines*>(context)->count;
			}
		},
		&lines
	);
	const SinkReset sinkReset;
	renderer = std::make_unique<worldview::InstancedEntityRenderer>();
	placeBoxes({0.0});
	assets::EntitySprite crate;
	crate.templateId = box;
	crate.position = {20.0F, 0.0F};
	crate.anchorY = 0.0F;
	records.push_back(crate);
	frame(3.0F);
	ASSERT_EQ(drawnBoxesOf(*renderer), 1U);
	ASSERT_EQ(renderer->levelStats().residentViews, 1U);

	ASSERT_TRUE(reloadWith(assets::kTestViewXml).refusals.empty()); // faces draw their art again: past the limit
	EXPECT_EQ(registry.getTemplate(box), nullptr) << "the template's rebuild is refused";
	EXPECT_EQ(plainTemplate->vertices.size(), plainVertices) << "the mesh it replaced is still there for a pointer taken before";
	EXPECT_EQ(lines.count.load(), 1) << "the template's refusal";

	const uint64_t revision = assets::GameViewConfig::Get().revision();
	for (int index = 0; index < 10000; ++index) {
		frame(3.0F);
		const auto cached = renderer->cachedView(box, 0, 1);
		ASSERT_TRUE(cached.has_value());
		if (cached->state == worldview::ViewState::Failed) {
			break;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	const auto cached = renderer->cachedView(box, 0, 1);
	EXPECT_EQ(cached->state, worldview::ViewState::Failed);
	EXPECT_EQ(cached->revision, revision);
	for (int index = 0; index < 30; ++index) {
		const worldview::RenderStats stats = frame(3.0F);
		EXPECT_EQ(stats.itemDrawCalls, 0U) << "the item draws nothing at that view";
		EXPECT_EQ(stats.uprightDrawCalls, 0U) << "nor the crate's template";
	}
	EXPECT_EQ(renderer->levelStats().residentViews, 0U) << "the old view's buffers are freed";
	EXPECT_EQ(lines.count.load(), 2) << "and the view's refusal, once";
}

// A record made before a registry clear points at a layout the clear freed: the renderer skips it, and the next
// frame's records, made under the new generation, draw.
TEST_F(ItemFirstFrameTest, ARecordFromBeforeAClearIsNeverRead) {
	renderer = std::make_unique<worldview::InstancedEntityRenderer>();
	placeBoxes({0.0, 45.0});
	EXPECT_GE(frame(3.0F).itemDrawCalls, 1U);

	ASSERT_NE(load("Box"), nullptr); // a clear: the records' layouts are freed
	box = assets::AssetRegistry::Get().templateId("Box", {});
	EXPECT_EQ(frame(3.0F).itemDrawCalls, 0U) << "the stale records are skipped, not read";
	placeBoxes({0.0, 45.0});
	EXPECT_GE(frame(3.0F).itemDrawCalls, 1U);
}

namespace {

	// The upright pass as EntityRenderer::render runs it, on the null backend: the wall views' frame, the gather over
	// their stretches and the records, and the walk, sized by the gather's count of strips.
	class WallStreamTest : public ItemFirstFrameTest {
	  protected:
		void SetUp() override {
			ItemFirstFrameTest::SetUp();
			cedar::Primitives::setViewport(kStreamViewportWidth, kStreamViewportHeight);
			assets::ConstructionRegistry::Get().clear();
			const std::filesystem::path shipped = test_support::repoRoot() / "assets" / "config";
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((shipped / "construction").string()));
			const assets::ViewConfigRead read = assets::readViewConfig(shipped, "rendering/view.xml");
			ASSERT_TRUE(read.config.has_value());
			config = *read.config;
			builtWalls = std::make_unique<worldview::WallViews>();
		}

		void TearDown() override {
			builtWalls.reset(); // its meshes go while the backend is there
			assets::ConstructionRegistry::Get().clear();
			ItemFirstFrameTest::TearDown();
		}

		void buildWall(geometry::Vec2i64 from, geometry::Vec2i64 to) {
			const construction::SegmentCommitResult result =
				world.commitSegment(construction::test::at(from), construction::test::at(to), "Wood", "Standard", construction::kInvalidFoundation, world.version());
			ASSERT_TRUE(result.ok());
			world.setSegmentState(result.id, construction::FoundationState::Built);
		}

		// One frame with the camera over `at`, at the density of the walls' reference level, so every graph draws the
		// view it was built with and nothing waits on a builder.
		worldview::RenderStats frameOver(glm::vec2 at) {
			builtWalls->sync({
				.world = world,
				.config = config,
				.viewRevision = 1,
				.renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
			});
			world::WorldCamera camera;
			camera.setCenter(kLanding + glm::vec2(at.x, at.y));
			camera.setZoom(kReferenceDensity / kPixelsPerMeter);
			const assets::PlacementExecutor					 executor(assets::AssetRegistry::Get());
			const assets::DrawBound							 bound = assets::DrawBound::everywhere();
			const assets::RenderFrame						 frame(camera, kStreamViewportWidth, kStreamViewportHeight, kPixelsPerMeter);
			const assets::RenderContext						 context{
									 .executor = executor,
									 .viewChunks = {},
									 .dynamicEntities = &records,
									 .frame = frame,
									 .drawBound = bound,
									 .dynamicOrigin = frame.meters(kLanding),
			 };
			worldview::RenderStats	stats;
			worldview::UploadBudget uploads;
			const std::span<const assets::WallStretch> stretches = builtWalls->beginFrame({
				.frame = frame,
				.uploads = uploads,
			});
			wallStripsInStream = 0;
			for (const assets::WallStretch& stretch : stretches) {
				wallStripsInStream += stretch.uprights.size();
			}
			gather.gather(context, stretches, sorted);
			renderer->emitSorted(sorted, gather.stripUprightCount(), context, stats, uploads, *builtWalls);
			builtWalls->endFrame();
			return stats;
		}

		// 30 m by 10 m of the world at the reference density.
		static constexpr int   kStreamViewportWidth = 720;
		static constexpr int   kStreamViewportHeight = 240;
		static constexpr float kReferenceDensity = 24.0F;

		construction::ConstructionWorld		  world;
		assets::ViewConfig					  config;
		std::unique_ptr<worldview::WallViews> builtWalls;
		assets::WorldDepthGather			  gather;
		std::vector<assets::DepthSortItem>	  sorted;
		std::size_t							  wallStripsInStream = 0;
	};

} // namespace

// Three walls 45 m long, two south for one east and 10 m apart, with the view's 10 m of rows across them, and a box
// standing in each gap: under a third of each wall's strips are in the stream. The planner is sized by the strips in
// the stream, so a graph numbers its planner meshes over its stretch of them; numbered over its whole cut the ids
// pass that count, and past the planner's table once enough graphs are partly in view, as these are. Each wall's
// strips in view are consecutive strips of a chunk that rank in the stored order, so a chunk drawn is one ranged draw,
// wherever along the walls the camera is, and again after a frame with no wall in it.
TEST_F(WallStreamTest, WallsPartlyInViewNumberOnlyTheirStripsInTheStream) {
	for (const std::int64_t east : {-10000, 0, 10000}) {
		buildWall({east, 0}, {east + 20000, 40000});
	}
	renderer = std::make_unique<worldview::InstancedEntityRenderer>();
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	const auto			   overTheWalls = [](float row) { return glm::vec2{row * 0.5F, row}; };
	for (const float row : {5.0F, 20.0F, 35.0F}) {
		for (const float gap : {-5.0F, 5.0F}) {
			const assets::ItemLayout* layout = registry.stripLayout(box, assets::turnQuantaFromDegrees(gap < 0.0F ? 0.0 : 35.0));
			const glm::vec2			  position = overTheWalls(row) + glm::vec2{gap, 0.0F};
			for (uint32_t strip = 0; strip < layout->layout.strips.size(); ++strip) {
				assets::EntitySprite record;
				record.templateId = box;
				record.position = position;
				record.anchorY = position.y + layout->layout.strips[strip].anchorLocalY;
				record.itemLayout = layout;
				record.strip = strip;
				record.layoutGeneration = registry.generation();
				records.push_back(record);
			}
		}
	}

	for (const float row : {5.0F, 20.0F, 35.0F, -40.0F, 12.0F}) {
		SCOPED_TRACE(row);
		const worldview::RenderStats	 stats = frameOver(overTheWalls(row));
		const worldview::WallViewsReport report = builtWalls->report();
		ASSERT_EQ(report.graphs.size(), 3U);
		if (row < 0.0F) {
			EXPECT_EQ(wallStripsInStream, 0U);
			EXPECT_EQ(stats.uprightDrawCalls, 0U);
			continue;
		}
		std::size_t cut = 0;
		for (const worldview::WallGraphReport& graph : report.graphs) {
			cut += graph.strips;
		}
		ASSERT_GT(wallStripsInStream, 0U);
		ASSERT_LT(wallStripsInStream * 3, cut) << "a stretch of each wall, not the whole of it";
		EXPECT_GT(report.stripsDrawn, 0U);
		EXPECT_GE(report.chunksDrawn, 3U) << "every wall draws";
		EXPECT_EQ(stats.uprightDrawCalls - stats.itemDrawCalls, report.chunksDrawn) << "one ranged draw a chunk";
		if (row != 12.0F) {
			EXPECT_GE(stats.itemDrawCalls, 1U) << "the boxes in this row's gaps";
		}
	}
}
