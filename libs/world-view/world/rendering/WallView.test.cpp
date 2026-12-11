#include "world/rendering/WallView.h"

#include "world/rendering/ColorShades.h"

#include <assets/ConstructionRegistry.h>
#include <assets/FaceTone.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallShape.h>
#include <core/Vec2i64.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace {

	using construction::FoundationState;
	using construction::SegmentId;
	using geometry::Vec2i64;

	constexpr float kMillimetre = 0.001F;

	/// A box in the view's metres, from the graph's origin.
	struct Box {
		float minX = std::numeric_limits<float>::max();
		float minY = std::numeric_limits<float>::max();
		float maxX = std::numeric_limits<float>::lowest();
		float maxY = std::numeric_limits<float>::lowest();
		bool  empty() const { return minX > maxX; }
	};

	bool sameColor(const Foundation::Color& left, const Foundation::Color& right) {
		constexpr float kTolerance = 1e-4F;
		return std::abs(left.r - right.r) < kTolerance && std::abs(left.g - right.g) < kTolerance && std::abs(left.b - right.b) < kTolerance &&
			   std::abs(left.a - right.a) < kTolerance;
	}

	class WallViewTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			const assets::ViewConfigRead read = assets::readViewConfig(test_support::repoRoot() / "assets" / "config", "rendering/view.xml");
			ASSERT_TRUE(read.config.has_value());
			config = *read.config;
		}
		void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

		SegmentId wall(Vec2i64 from, Vec2i64 to, const std::string& thickness = "Standard", FoundationState state = FoundationState::Built) {
			const construction::SegmentCommitResult result =
				world.commitSegment(from, to, "Wood", thickness, construction::kInvalidFoundation, world.version());
			EXPECT_TRUE(result.ok());
			world.setSegmentState(result.id, state);
			return result.id;
		}

		/// The view of the world's first graph, every segment in `wallColor`, every opening in `openingColor`.
		worldview::WallView view() {
			const std::vector<construction::WallGraphShape> shapes = construction::wallGraphShapes(world, config.walls.taperFraction);
			EXPECT_FALSE(shapes.empty());
			worldview::WallBuild build;
			build.shape = shapes.front();
			std::vector<std::uint16_t> steps;
			for (const std::uint8_t built : build.shape.built) {
				steps.push_back(built != 0 ? 1 : 0);
			}
			build.regions = construction::wallRegions(build.shape, steps);
			build.config = config;
			build.wallLift = worldview::wallLiftFor(worldview::WallLook::ShortWalls, config);
			build.pixelsPerMeter = 24.0F;
			build.wallHeightMeters = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
			build.segmentColors.assign(build.shape.segments.size(), wallColor);
			for (const construction::WallNotchSpec& notch : build.shape.notches) {
				build.openings.push_back({.window = !notch.door, .color = openingColor});
			}
			build.openingStyle = assets::ConstructionRegistry::Get().rendering().opening;
			origin = build.shape.origin;
			return worldview::buildWallView(build);
		}

		/// The box of every vertex drawn in `color`, in plan metres (the view's metres plus the origin).
		Box boxOf(const worldview::WallView& wallView, const Foundation::Color& color, float fromX = -1e9F, float toX = 1e9F) const {
			Box box;
			for (const worldview::WallViewChunk& chunk : wallView.chunks) {
				for (std::size_t index = 0; index < chunk.mesh.vertices.size(); ++index) {
					if (!sameColor(chunk.mesh.colors[index], color)) {
						continue;
					}
					const float x = chunk.mesh.vertices[index].x + static_cast<float>(origin.x) * kMillimetre;
					const float y = chunk.mesh.vertices[index].y + static_cast<float>(origin.y) * kMillimetre;
					if (x < fromX || x > toX) {
						continue;
					}
					box.minX = std::min(box.minX, x);
					box.minY = std::min(box.minY, y);
					box.maxX = std::max(box.maxX, x);
					box.maxY = std::max(box.maxY, y);
				}
			}
			return box;
		}

		Foundation::Color faceColor(float normalX, float normalY) const {
			const float tone = assets::faceTone({normalX, normalY}, config);
			return {std::min(wallColor.r * tone, 1.0F), std::min(wallColor.g * tone, 1.0F), std::min(wallColor.b * tone, 1.0F), wallColor.a};
		}

		float lift() const { return worldview::wallLiftFor(worldview::WallLook::ShortWalls, config) * 2.5F; }

		construction::ConstructionWorld world;
		assets::ViewConfig				config;
		Foundation::Color				wallColor{0.6F, 0.45F, 0.3F, 1.0F};
		Foundation::Color				openingColor{0.2F, 0.3F, 0.9F, 1.0F};
		Vec2i64							origin;
	};

	// A Standard wall is 0.2 m thick, its taper 0.2 of that, 0.04 m, and a 2.5 m wall at shortLift 0.08 rises 0.2 m. The
	// south face runs from the base edge at y 0.1 up to the cap's edge, 0.06 in plan and raised 0.2: 0.24 m on screen.
	TEST_F(WallViewTest, FaceWidths) {
		wall({0, 0}, {4000, 0});
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		const Box south = boxOf(wallView, faceColor(0.0F, 1.0F));
		ASSERT_FALSE(south.empty());
		EXPECT_NEAR(south.maxY, 0.1F, 0.002F);
		EXPECT_NEAR(south.maxY - south.minY, 0.04F + lift(), 0.002F);
		EXPECT_NEAR(lift(), 0.2F, 1e-6F);

		// The north face faces away from the viewer and is not drawn: the cap's north edge is its own, raised.
		const Box cap = boxOf(wallView, wallColor);
		ASSERT_FALSE(cap.empty());
		EXPECT_NEAR(cap.minY, -0.06F - lift(), 0.002F);
		EXPECT_NEAR(cap.maxY, 0.06F - lift(), 0.002F);
	}

	// A wall running north-south shows its east face 0.04 m wide by its taper, under one pixel at 24 px a metre
	// (0.0417 m), so the hold raises it to 1/24 m and the cap is what is left: 0.2 - 2/24 = 0.1167 m, 2.8 px.
	TEST_F(WallViewTest, StandardStripsHeldAtOnePixel) {
		wall({0, 0}, {0, 4000});
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		const Box east = boxOf(wallView, faceColor(1.0F, 0.0F));
		ASSERT_FALSE(east.empty());
		EXPECT_NEAR(east.maxX, 0.1F, 0.002F);
		EXPECT_NEAR(east.maxX - east.minX, 1.0F / 24.0F, 0.002F);
		const Box cap = boxOf(wallView, wallColor);
		ASSERT_FALSE(cap.empty());
		EXPECT_NEAR(cap.maxX - cap.minX, 0.2F - 2.0F / 24.0F, 0.002F);
	}

	// The light is at 315 degrees, so a lone east-west wall's lit cap edge is its north one: the highlight runs in the
	// north half of the cap, and the south half has none.
	TEST_F(WallViewTest, HighlightOnLitEdgesOnly) {
		wall({0, 0}, {4000, 0});
		const worldview::WallView wallView = view();
		// The east half, away from the lit west end and its own band.
		const Box				  cap = boxOf(wallView, wallColor);
		const Box				  highlight = boxOf(wallView, worldview::lighten(wallColor, config.walls.highlightLighten), 2.0F, 5.0F);
		ASSERT_FALSE(cap.empty());
		ASSERT_FALSE(highlight.empty());
		const float capMiddle = (cap.minY + cap.maxY) * 0.5F;
		EXPECT_LT(highlight.maxY, capMiddle);
		// The band's centre sits insetFraction of the cap's width in from the lit edge.
		const float capWidth = cap.maxY - cap.minY;
		EXPECT_NEAR((highlight.minY + highlight.maxY) * 0.5F, cap.minY + config.walls.highlightInsetFraction * capWidth, 0.003F);
	}

	// In a closed room the north wall's inner side faces south, toward the viewer, so the inner ring draws its face.
	TEST_F(WallViewTest, InnerRingShowsItsSouthFace) {
		wall({0, 0}, {4000, 0});
		wall({4000, 0}, {4000, 3000});
		wall({4000, 3000}, {0, 3000});
		wall({0, 3000}, {0, 0});
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		bool innerFace = false;
		for (const worldview::WallViewChunk& chunk : wallView.chunks) {
			for (std::size_t index = 0; index < chunk.mesh.vertices.size(); ++index) {
				const float y = chunk.mesh.vertices[index].y + static_cast<float>(origin.y) * kMillimetre;
				innerFace = innerFace || (sameColor(chunk.mesh.colors[index], faceColor(0.0F, 1.0F)) && std::abs(y - 0.1F) < 0.002F);
			}
		}
		EXPECT_TRUE(innerFace);
	}

	// An unbuilt door on a built wall draws over the cap as a ghost, see-through at the opening style's ghostAlpha;
	// everything else a built wall draws is opaque.
	TEST_F(WallViewTest, UnbuiltOpeningOnBuiltWall) {
		const SegmentId segment = wall({0, 0}, {4000, 0});
		ASSERT_NE(world.addOpening(segment, 0.5F, "Door", "Wood"), construction::kInvalidOpening);
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		bool ghost = false;
		for (const worldview::WallViewChunk& chunk : wallView.chunks) {
			for (std::size_t index = 0; index < chunk.mesh.vertices.size(); ++index) {
				const Foundation::Color& color = chunk.mesh.colors[index];
				const float				 x = chunk.mesh.vertices[index].x + static_cast<float>(origin.x) * kMillimetre;
				ghost = ghost || (color.a < 0.99F && x > 1.0F && x < 3.0F);
			}
		}
		EXPECT_TRUE(ghost);
	}

	// A wall graph too big for one 16-bit chunk is cut into several, each under the budget, none empty.
	TEST_F(WallViewTest, LongGraphIsCutIntoChunks) {
		Vec2i64 at{0, 0};
		for (int step = 0; step < 1400; ++step) {
			const Vec2i64 next = (step % 2 == 0) ? Vec2i64{at.x + 1500, at.y} : Vec2i64{at.x, at.y + 1500};
			wall(at, next);
			at = next;
		}
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		ASSERT_GT(wallView.vertexCount, worldview::kWallChunkVertexBudget);
		ASSERT_GT(wallView.chunks.size(), 1U);
		std::size_t vertices = 0;
		for (const worldview::WallViewChunk& chunk : wallView.chunks) {
			EXPECT_FALSE(chunk.mesh.vertices.empty());
			EXPECT_LE(chunk.mesh.vertices.size(), 65536U);
			EXPECT_LT(chunk.minX, chunk.maxX);
			vertices += chunk.mesh.vertices.size();
		}
		EXPECT_GE(vertices, wallView.vertexCount);
	}

} // namespace
