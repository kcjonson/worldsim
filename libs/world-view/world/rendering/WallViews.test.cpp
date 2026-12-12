#include "world/rendering/WallViews.h"

#include <assets/ConstructionRegistry.h>
#include <assets/FaceTone.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <core/Vec2i64.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

namespace {

	using geometry::Vec2i64;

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
			const construction::OpeningId window = world.addOpening(room[2], 0.5F, "Window", "Wood");
			ASSERT_NE(window, construction::kInvalidOpening);
			world.setOpeningState(window, construction::FoundationState::Built);
			wall({8000, 0}, {8000, 4000});
		}

		construction::SegmentId wall(Vec2i64 from, Vec2i64 to) {
			const construction::SegmentCommitResult result =
				world.commitSegment(from, to, "Wood", "Standard", construction::kInvalidFoundation, world.version());
			EXPECT_TRUE(result.ok());
			world.setSegmentState(result.id, construction::FoundationState::Built);
			return result.id;
		}

		void sync() {
			views.sync({
				.world = world,
				.config = config,
				.viewRevision = viewRevision,
				.renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
			});
		}

		/// Whether any view draws a vertex in `color`'s red, green, and blue.
		bool drawsColor(const Foundation::Color& color) const {
			for (const worldview::WallView* view : views.views()) {
				for (const worldview::WallViewChunk& chunk : view->chunks) {
					for (const Foundation::Color& drawn : chunk.mesh.colors) {
						if (std::abs(drawn.r - color.r) < 1e-4F && std::abs(drawn.g - color.g) < 1e-4F && std::abs(drawn.b - color.b) < 1e-4F) {
							return true;
						}
					}
				}
			}
			return false;
		}

		/// The x extent of the lone north-south wall's east face, the last view, drawn in its face tone.
		float eastStripWidth() const {
			const float				 tone = assets::faceTone({1.0F, 0.0F}, config);
			const worldview::WallView* lone = views.views().back();
			float					 minX = std::numeric_limits<float>::max();
			float					 maxX = std::numeric_limits<float>::lowest();
			for (const worldview::WallViewChunk& chunk : lone->chunks) {
				for (std::size_t index = 0; index < chunk.mesh.vertices.size(); ++index) {
					const Foundation::Color& color = chunk.mesh.colors[index];
					if (std::abs(color.r - kWallRed * tone) < 1e-4F) {
						minX = std::min(minX, chunk.mesh.vertices[index].x);
						maxX = std::max(maxX, chunk.mesh.vertices[index].x);
					}
				}
			}
			return maxX - minX;
		}

		static constexpr float kWallRed = 200.0F / 255.0F; // the front of Wood's palette, #C8915A

		construction::ConstructionWorld world;
		assets::ViewConfig				config;
		std::uint64_t					viewRevision = 1;
		worldview::WallViews			views;
	};

	TEST_F(WallViewsTest, UnchangedBaseRebuildsNothing) {
		buildBase();
		sync();
		const worldview::WallViewsReport first = views.report();
		ASSERT_EQ(first.graphs.size(), 2U);
		EXPECT_EQ(first.viewBuilds, 2U);
		EXPECT_EQ(first.viewKeys, 2U);
		for (int frame = 0; frame < 3; ++frame) {
			sync();
		}
		// At rest a frame computes nothing: no key, no build (section 9).
		EXPECT_EQ(views.report().viewBuilds, 2U);
		EXPECT_EQ(views.report().viewKeys, 2U);
	}

	TEST_F(WallViewsTest, UnchangedGraphKeepsItsViewWhenAnotherChanges) {
		buildBase();
		sync();
		wall({12000, 0}, {12000, 4000});
		sync();
		EXPECT_EQ(views.report().graphs.size(), 3U);
		EXPECT_EQ(views.report().viewBuilds, 3U);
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
		EXPECT_EQ(views.report().viewBuilds, 4U);
		for (const auto& [view, rendering] : views.viewRevisions()) {
			EXPECT_EQ(view, viewRevision);
			EXPECT_EQ(rendering, assets::ConstructionRegistry::Get().renderingRevision());
		}
		EXPECT_TRUE(drawsColor({1.0F, 0.0F, 0.0F, 1.0F}));
		// The lone wall's east face, held at a pixel before, is its taper wide now: 0.35 of 0.2 m.
		EXPECT_NEAR(stripBefore, 1.0F / 24.0F, 0.0005F);
		EXPECT_NEAR(eastStripWidth(), 0.07F, 0.0005F);
		EXPECT_FALSE(drawsColor({0x8F / 255.0F, 0xCC / 255.0F, 0xF2 / 255.0F, 1.0F}));
	}


	// A graph whose view cannot be built (here one chunk past the limit, with nothing cut) lists every segment it holds for
	// the flat pass; a graph beside it keeps its view. The limit is set under the staircase and over the others.
	TEST_F(WallViewsTest, GraphWithoutAViewListsItsSegments) {
		buildBase();
		std::vector<construction::SegmentId> staircase;
		Vec2i64								 at{20000, 0};
		for (int step = 0; step < 40; ++step) {
			const Vec2i64 next = (step % 2 == 0) ? Vec2i64{at.x + 1500, at.y} : Vec2i64{at.x, at.y + 1500};
			staircase.push_back(wall(at, next));
			at = next;
		}
		constexpr std::uint32_t kUncut = std::numeric_limits<std::uint32_t>::max();
		const worldview::WallViewsSync inputs{
			.world = world,
			.config = config,
			.viewRevision = viewRevision,
			.renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
		};
		std::vector<std::uint32_t> vertexCounts;
		{
			worldview::WallViews measured(kUncut, worldview::kWallChunkVertexLimit);
			measured.sync(inputs);
			for (const worldview::WallView* view : measured.views()) {
				vertexCounts.push_back(view->vertexCount);
			}
		}
		std::sort(vertexCounts.rbegin(), vertexCounts.rend());
		ASSERT_EQ(vertexCounts.size(), 3U);
		ASSERT_GT(vertexCounts[0], vertexCounts[1] + 1) << "the staircase holds the most";
		worldview::WallViews uncut(kUncut, vertexCounts[0] - 1);
		uncut.sync(inputs);
		std::sort(staircase.begin(), staircase.end());
		EXPECT_EQ(uncut.undrawableSegments(), staircase);
		std::size_t drawn = 0;
		for (const worldview::WallView* view : uncut.views()) {
			drawn += view->chunks.empty() ? 0 : 1;
		}
		EXPECT_EQ(drawn, 2U) << "the room and the lone wall keep their views";
	}

} // namespace
