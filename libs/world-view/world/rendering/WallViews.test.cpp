#include "world/rendering/WallViews.h"

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <core/Vec2i64.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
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
		for (int frame = 0; frame < 3; ++frame) {
			sync();
		}
		EXPECT_EQ(views.report().viewBuilds, 2U);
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
		EXPECT_FALSE(drawsColor({0x8F / 255.0F, 0xCC / 255.0F, 0xF2 / 255.0F, 1.0F}));
	}

} // namespace
