// The parts item draw path on the null backend (rotatable-placed-items 10): the renderer's first frame builds every
// view it draws before it draws, so nothing waits on the builder; the placement ghost and the installed item share one
// view cache; a view config change swaps each view once its replacement is up; and a stream record made before a
// registry clear is never read.

#include "world/rendering/InstancedEntityRenderer.h"

#include "BaseShader.h"
#include "backend/NullBackend.h"
#include "primitives/Primitives.h"

#include <assets/AssetBootstrap.h>
#include <assets/AssetRegistry.test.h>
#include <assets/ItemView.h>
#include <assets/PartsAsset.test.h>
#include <assets/placement/DrawBound.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/RenderContext.h>
#include <assets/placement/WorldDepthSort.h>
#include <utils/Log.h>
#include <world/camera/WorldCamera.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <vector>

namespace {

	using namespace assets::parts_fixtures;

	constexpr int	kViewportWidth = 800;
	constexpr int	kViewportHeight = 600;
	constexpr float kPixelsPerMeter = 8.0F;

	class ItemFirstFrameTest : public PartsTest {
	  protected:
		void SetUp() override {
			PartsTest::SetUp();
			Renderer::Primitives::init(std::make_unique<Renderer::backend::NullBackend>(), base_shader::source());
			Renderer::Primitives::setViewport(kViewportWidth, kViewportHeight);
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
			Renderer::Primitives::shutdown();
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
					assets::PlacedEntity record;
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
			for (const assets::PlacedEntity& record : records) {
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
			camera.setPosition({6.0F, 0.0F});
			camera.setZoom(zoom);
			const assets::PlacementExecutor				executor(assets::AssetRegistry::Get());
			const std::unordered_set<world::ChunkCoordinate> processed;
			const assets::DrawBound						bound = assets::DrawBound::everywhere();
			const assets::RenderContext					context{
								.executor = executor,
								.processedChunks = processed,
								.dynamicEntities = &records,
								.camera = camera,
								.viewportWidth = kViewportWidth,
								.viewportHeight = kViewportHeight,
								.pixelsPerMeter = kPixelsPerMeter,
								.frameCounter = 0,
								.drawBound = bound,
			};
			worldview::RenderStats stats;
			renderer->emitSorted(items, static_cast<uint32_t>(items.size()), context, stats);
			return stats;
		}

		uint32_t							   box = 0;
		std::unique_ptr<worldview::InstancedEntityRenderer> renderer;
		std::vector<assets::PlacedEntity>	   records;
		std::vector<assets::Upright>		   uprights;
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
	foundation::Logger::setSink(
		[](void* context, const foundation::LogRecord& record) {
			auto* counted = static_cast<Lines*>(context);
			if (std::string_view(record.message).find(counted->containing) != std::string_view::npos) {
				++counted->count;
			}
		},
		&lines
	);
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
	foundation::Logger::setSink(nullptr, nullptr);
}

// One item view cache (rotatable-placed-items 10, 14.4): the placement ghost's view is built into the renderer's cache,
// a pending install's ask for its layout keeps that reference view resident past the release window, and the item a
// colonist installs there draws on its first frame from it. The view is built once in all.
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

	// The crate waits for a colonist: its target asks for the layout every frame, as DynamicEntityRenderSystem does, and
	// draws no ghost while it is carried.
	for (int index = 0; index < kPastTheReleaseWindow; ++index) {
		registry.releaseUnaskedLayouts();
		ASSERT_NE(registry.stripLayout(box, turn), nullptr);
		frame(kReferenceZoom);
	}
	const std::optional<worldview::InstancedEntityRenderer::CachedView> pending = renderer->cachedView(box, turn, 1);
	ASSERT_TRUE(pending.has_value()) << "the reference view stays while the install is pending";
	EXPECT_EQ(pending->state, worldview::ViewState::Ready);

	// Installed: drawn on its first frame from the cached view, nothing built, nothing left for the builder.
	placeBoxes({35.0});
	const worldview::RenderStats installed = frame(kReferenceZoom);
	EXPECT_GE(installed.itemDrawCalls, 1U);
	EXPECT_EQ(renderer->levelStats().pendingRequests, 0U);
	EXPECT_EQ(renderer->viewBuilds(), 1U) << "the ghost's build is the installed item's view";

	// A ghost's view at a turn nothing stands at goes once the ghost stops drawing it.
	ASSERT_NE(renderer->ghostView(box, assets::turnQuantaFromDegrees(50.0), kReferenceDensity), nullptr);
	for (int index = 0; index < 3; ++index) {
		frame(kReferenceZoom);
	}
	EXPECT_FALSE(renderer->cachedView(box, assets::turnQuantaFromDegrees(50.0), 1).has_value());
	EXPECT_EQ(renderer->levelStats().residentViews, 1U);
}

// A change of the view config's shading and height ratio (rotatable-placed-items 10): every item keeps drawing its old
// view on every frame until its replacement is built and uploaded, then draws the new one, built under the new config;
// the registry's kept layouts follow the new height ratio, with the same strips and anchors.
TEST_F(ItemFirstFrameTest, AViewConfigChangeSwapsEachViewWhenItsReplacementIsUp) {
	constexpr float kZoom = 3.0F;
	const std::vector<double> degrees{0.0, 35.0, 90.0, 271.0};
	renderer = std::make_unique<worldview::InstancedEntityRenderer>();
	placeBoxes(degrees);
	frame(kZoom);
	const uint64_t before = assets::GameViewConfig::Get().revision();
	const auto	   drawnBoxes = [&] {
		uint32_t drawn = 0;
		for (const auto& use : renderer->levelStats().viewUses) {
			drawn += use.instances;
		}
		return drawn;
	};

	const assets::TempAssetFolder config;
	std::string					  text = assets::kTestViewXml;
	text.replace(text.find("ambient=\"0.66\""), 14, "ambient=\"0.40\"");
	text.replace(text.find("<heightRatio>0.35</heightRatio>"), 31, "<heightRatio>0.50</heightRatio>");
	config.write(assets::kViewConfigFile, text);
	const assets::ViewConfigReload reload = assets::reloadViewConfig(config.root);
	ASSERT_TRUE(reload.refusals.empty());
	EXPECT_EQ(reload.changed, (std::vector<std::string>{"heightRatio", "sideShading ambient"}));
	const uint64_t after = assets::GameViewConfig::Get().revision();
	ASSERT_NE(after, before);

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

	bool allSwapped = false;
	int	 framesDrawingOld = 0;
	for (int index = 0; index < 10000 && !allSwapped; ++index) {
		frame(kZoom);
		EXPECT_EQ(drawnBoxes(), degrees.size()) << "every item draws on every frame, frame " << index;
		allSwapped = true;
		for (const double turn : degrees) {
			const auto cached = renderer->cachedView(box, assets::turnQuantaFromDegrees(turn), 1);
			ASSERT_TRUE(cached.has_value());
			ASSERT_EQ(cached->state, worldview::ViewState::Ready) << turn << " degrees, frame " << index;
			ASSERT_NE(cached->mesh, nullptr);
			EXPECT_TRUE(cached->revision == before || cached->revision == after);
			allSwapped = allSwapped && cached->revision == after;
		}
		framesDrawingOld += allSwapped ? 0 : 1;
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	ASSERT_TRUE(allSwapped) << "every view swapped to its replacement";
	EXPECT_GE(framesDrawingOld, 1) << "the replacements are built off this thread while the old views draw";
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
