#include "world/rendering/WallView.h"

#include "world/rendering/ColorShades.h"

#include <assets/ConstructionRegistry.h>
#include <assets/FaceTone.h>
#include <assets/ViewConfig.h>
#include <boolean/RingBoolean.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallShape.h>
#include <core/Vec2i64.h>
#include <offset/WallOffset.h>
#include <offset/WallPrism.h>
#include <polygon/Polygon.h>

#include <glm/vec2.hpp>
#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <string>
#include <utility>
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

	bool sameColor(const Foundation::Color& left, const Foundation::Color& right, float kTolerance = 1e-4F) {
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
		worldview::WallView view(
			float		  lift = -1.0F,
			std::uint32_t chunkVertexBudget = worldview::kWallChunkVertexBudget,
			std::uint32_t chunkVertexLimit = worldview::kWallChunkVertexLimit
		) {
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
			build.wallLift = lift >= 0.0F ? lift : worldview::wallLiftFor(worldview::WallLook::ShortWalls, config);
			build.chunkVertexBudget = chunkVertexBudget;
			build.chunkVertexLimit = chunkVertexLimit;
			build.pixelsPerMeter = pixelsPerMeter;
			build.wallHeightMeters = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
			build.segmentColors.assign(build.shape.segments.size(), wallColor);
			for (const construction::WallNotchSpec& notch : build.shape.notches) {
				build.openings.push_back({.window = !notch.door, .color = openingColor});
			}
			build.openingStyle = assets::ConstructionRegistry::Get().rendering().opening;
			origin = build.shape.origin;
			shape = build.shape;
			return worldview::buildWallView(build);
		}

		/// The box of every vertex drawn in `color`, in plan metres (the view's metres plus the origin).
		Box boxOf(const worldview::WallView& wallView, const Foundation::Color& color, float fromX = -1e9F, float toX = 1e9F, float tolerance = 1e-4F) const {
			Box box;
			for (const worldview::WallViewChunk& chunk : wallView.chunks) {
				for (std::size_t index = 0; index < chunk.mesh.vertices.size(); ++index) {
					if (!sameColor(chunk.mesh.colors[index], color, tolerance)) {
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

		construction::ConstructionWorld world;
		assets::ViewConfig				config;
		Foundation::Color				wallColor{0.6F, 0.45F, 0.3F, 1.0F};
		Foundation::Color				openingColor{0.2F, 0.3F, 0.9F, 1.0F};
		/// The density the view is built at: the reference level's unless a test sets another.
		float							pixelsPerMeter = 24.0F;
		Vec2i64							origin;
		construction::WallGraphShape	shape; // of the last view built
	};

	/// Every vertex of the view, its colour, and its plan position (the view's metres plus the origin).
	struct DrawnVertex {
		Foundation::Color color;
		float			  x = 0.0F;
		float			  y = 0.0F;
	};

	std::vector<DrawnVertex> verticesOf(const worldview::WallView& wallView, Vec2i64 origin) {
		std::vector<DrawnVertex> vertices;
		for (const worldview::WallViewChunk& chunk : wallView.chunks) {
			for (std::size_t index = 0; index < chunk.mesh.vertices.size(); ++index) {
				vertices.push_back({
					chunk.mesh.colors[index],
					chunk.mesh.vertices[index].x + static_cast<float>(origin.x) * kMillimetre,
					chunk.mesh.vertices[index].y + static_cast<float>(origin.y) * kMillimetre,
				});
			}
		}
		return vertices;
	}

	// A Standard wall is 0.2 m thick, its taper 0.2 of that, 0.04 m, and a 2.5 m wall at shortLift 0.08 rises 0.2 m. The
	// south face runs from the base edge at y 0.1 up to the cap's edge, 0.06 in plan and raised 0.2: 0.24 m on screen;
	// at heightRatio 0.35 it rises 0.875 m, and the face is 0.915 m.
	TEST_F(WallViewTest, FaceWidths) {
		wall({0, 0}, {4000, 0});
		const worldview::WallView shortView = view();
		ASSERT_TRUE(shortView.error.empty()) << shortView.error;
		const Box south = boxOf(shortView, faceColor(0.0F, 1.0F));
		ASSERT_FALSE(south.empty());
		EXPECT_NEAR(south.maxY, 0.1F, 0.002F);
		EXPECT_NEAR(south.maxY - south.minY, 0.24F, 0.002F);
		const Box cap = boxOf(shortView, wallColor);
		ASSERT_FALSE(cap.empty());
		EXPECT_NEAR(cap.minY, -0.26F, 0.002F);
		EXPECT_NEAR(cap.maxY, -0.14F, 0.002F);

		const worldview::WallView fullView = view(config.heightRatio);
		const Box				  fullSouth = boxOf(fullView, faceColor(0.0F, 1.0F));
		ASSERT_FALSE(fullSouth.empty());
		EXPECT_NEAR(fullSouth.maxY - fullSouth.minY, 0.915F, 0.002F);
	}

	// With the face minimum under 0.04 m (half a pixel at 24 px a metre) nothing is held, and a north-south wall's east
	// face is its taper wide: its normal has no north or south part, so the lift adds nothing.
	TEST_F(WallViewTest, EastFaceIsItsTaperWide) {
		config.walls.faceMinimumPixels = 0.5F;
		wall({0, 0}, {0, 4000});
		const worldview::WallView wallView = view();
		const Box				  east = boxOf(wallView, faceColor(1.0F, 0.0F));
		ASSERT_FALSE(east.empty());
		EXPECT_NEAR(east.maxX - east.minX, 0.04F, 0.0005F);
	}

	// A side face shows while inset + lift * normal.y > 0: one whose outward normal points `a` degrees north of east
	// shows while sin a < 0.04 / lift, so up to 11.54 degrees at the short lift (0.2 m) and 2.62 at full height
	// (0.875 m). Where it shows it is under a pixel and held at the face minimum.
	TEST_F(WallViewTest, SideFaceShowsUpToItsAngle) {
		const auto eastFace = [&](double degrees, float lift) {
			world = construction::ConstructionWorld();
			const double radians = degrees * std::numbers::pi / 180.0;
			wall({0, 0}, {std::llround(4000.0 * std::sin(radians)), std::llround(4000.0 * std::cos(radians))});
			const worldview::WallView wallView = view(lift);
			EXPECT_TRUE(wallView.error.empty()) << wallView.error;
			return boxOf(wallView, faceColor(static_cast<float>(std::cos(radians)), static_cast<float>(-std::sin(radians))), -1e9F, 1e9F, 2e-3F);
		};
		const float shortLift = config.walls.shortLift;
		EXPECT_FALSE(eastFace(11.0, shortLift).empty()) << "11 degrees, short";
		EXPECT_TRUE(eastFace(12.0, shortLift).empty()) << "12 degrees, short";
		EXPECT_FALSE(eastFace(2.0, config.heightRatio).empty()) << "2 degrees, full";
		EXPECT_TRUE(eastFace(3.0, config.heightRatio).empty()) << "3 degrees, full";
	}

	// A wall running north-south shows its east face 0.04 m wide by its taper, under one pixel at 24 px a metre
	// (0.0417 m), so the hold raises it to 1/24 m and the cap is what is left: 0.2 - 2/24 = 0.1167 m, 2.8 px.
	TEST_F(WallViewTest, StandardStripsHeldAtOnePixel) {
		wall({0, 0}, {0, 4000});
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		const Box east = boxOf(wallView, faceColor(1.0F, 0.0F));
		ASSERT_FALSE(east.empty());
		EXPECT_NEAR(east.maxX, 0.1F, 0.0005F);
		EXPECT_NEAR(east.maxX - east.minX, 1.0F / 24.0F, 0.0005F);
		const Box cap = boxOf(wallView, wallColor);
		ASSERT_FALSE(cap.empty());
		// Each held inset rounds to the millimetre, 42 mm.
		EXPECT_NEAR(cap.maxX - cap.minX, 0.2F - 2.0F / 24.0F, 0.0011F);
	}

	// Section 7.5's three ranges on a Light wall, 0.15 m thick with a 0.03 m taper and a 0.2 m lift. It fits two held
	// faces and the least cap from 3 px wide, 20 px a metre; its lift is a face's least width from 5 px a metre.
	TEST_F(WallViewTest, ThreeRangesByWidth) {
		const auto northSouth = [&](float density) {
			world = construction::ConstructionWorld();
			pixelsPerMeter = density;
			wall({0, 0}, {0, 4000}, "Light");
			return view();
		};
		const auto eastWest = [&](float density) {
			world = construction::ConstructionWorld();
			pixelsPerMeter = density;
			wall({0, 0}, {4000, 0}, "Light");
			return view();
		};
		const Foundation::Color eastColor = faceColor(1.0F, 0.0F);
		const Foundation::Color southColor = faceColor(0.0F, 1.0F);

		// The reference level, 3.6 px: a prism as the thicker walls are. Its side strips are held at a pixel, 42 mm, and
		// the cap is what is left, 1.6 px.
		const worldview::WallView reference = northSouth(24.0F);
		ASSERT_TRUE(reference.error.empty()) << reference.error;
		const Box strip = boxOf(reference, eastColor);
		ASSERT_FALSE(strip.empty());
		EXPECT_NEAR(strip.maxX - strip.minX, 1.0F / 24.0F, 0.0006F);
		const Box narrowCap = boxOf(reference, wallColor);
		EXPECT_NEAR(narrowCap.maxX - narrowCap.minX, 0.15F - 2.0F / 24.0F, 0.0011F);

		// The limit is the prism's: at 20 px a metre the wall is 3 px exactly, with strips of a pixel, 50 mm, and a cap of
		// a pixel. At 2.925 px it has none, and the cap is the footprint's full width.
		const worldview::WallView atTheLimit = northSouth(20.0F);
		const Box				  limitStrip = boxOf(atTheLimit, eastColor);
		ASSERT_FALSE(limitStrip.empty());
		EXPECT_NEAR(limitStrip.maxX - limitStrip.minX, 0.05F, 0.0005F);
		const Box limitCap = boxOf(atTheLimit, wallColor);
		EXPECT_NEAR(limitCap.maxX - limitCap.minX, 0.05F, 0.0005F);
		const worldview::WallView boxSide = northSouth(19.5F);
		EXPECT_TRUE(boxOf(boxSide, eastColor).empty());
		const Box fullCap = boxOf(boxSide, wallColor);
		EXPECT_NEAR(fullCap.maxX - fullCap.minX, 0.15F, 0.0005F);

		// The box keeps its lift: the south face stands on the base edge, the lift tall, under a cap raised by it.
		const worldview::WallView box = eastWest(19.5F);
		const Box				  boxSouth = boxOf(box, southColor);
		ASSERT_FALSE(boxSouth.empty());
		EXPECT_NEAR(boxSouth.maxY, 0.075F, 0.0005F);
		EXPECT_NEAR(boxSouth.maxY - boxSouth.minY, 0.2F, 0.0005F);
		const Box boxCap = boxOf(box, wallColor);
		EXPECT_NEAR(boxCap.maxY, -0.125F, 0.0005F);
		EXPECT_NEAR(boxCap.maxY - boxCap.minY, 0.15F, 0.0005F);

		// The limit is the box's: at 5 px a metre the lift is a pixel exactly and the face shows. At 0.9 px there is
		// none, and the wall is its cap and outline.
		EXPECT_FALSE(boxOf(eastWest(5.0F), southColor).empty());
		const worldview::WallView flat = eastWest(4.5F);
		ASSERT_TRUE(flat.error.empty()) << flat.error;
		EXPECT_TRUE(boxOf(flat, southColor).empty());
		const Box flatCap = boxOf(flat, wallColor);
		EXPECT_NEAR(flatCap.maxY - flatCap.minY, 0.15F, 0.0005F);

		// At full height the lift is 0.875 m, over a pixel at every level of 7.5's table, so no wall there is flat.
		for (const float level : {2.0F, 4.0F, 8.0F, 16.0F, 24.0F, 48.0F, 96.0F, 160.0F}) {
			world = construction::ConstructionWorld();
			pixelsPerMeter = level;
			wall({0, 0}, {4000, 0}, "Light");
			EXPECT_FALSE(boxOf(view(config.heightRatio), southColor).empty()) << level;
		}
	}

	// In one graph each wall takes its own range. At 16 px a metre a Light wall (2.4 px) is a box and a Heavy wall
	// (4.8 px) a prism: running east to west in one line, the Light wall's cap is its footprint's width and the Heavy
	// wall's is narrower by a taper each side (its south face is 0.26 m, far over a pixel, so nothing is held). A door on
	// the box draws across that full-width cap.
	TEST_F(WallViewTest, BoxBesideAPrismAndUnderADoor) {
		pixelsPerMeter = 16.0F;
		const SegmentId light = wall({0, 0}, {2000, 0}, "Light");
		wall({2000, 0}, {4000, 0}, "Heavy");
		ASSERT_NE(world.addOpening(light, 0.5F, "Door", "Wood"), construction::kInvalidOpening);
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		// Each wall's free end: the Light wall's west, the Heavy wall's east.
		const Box lightCap = boxOf(wallView, wallColor, -0.1F, 0.5F);
		const Box heavyCap = boxOf(wallView, wallColor, 3.5F, 4.1F);
		ASSERT_FALSE(lightCap.empty());
		ASSERT_FALSE(heavyCap.empty());
		EXPECT_NEAR(lightCap.minY, -0.275F, 0.0005F);
		EXPECT_NEAR(lightCap.maxY, -0.125F, 0.0005F);
		EXPECT_NEAR(heavyCap.maxY - heavyCap.minY, 0.3F - 2.0F * 0.06F, 0.0005F);

		Box ghost;
		for (const DrawnVertex& vertex : verticesOf(wallView, origin)) {
			if (vertex.color.a < 0.99F) {
				ghost.minX = std::min(ghost.minX, vertex.x);
				ghost.maxX = std::max(ghost.maxX, vertex.x);
				ghost.minY = std::min(ghost.minY, vertex.y);
				ghost.maxY = std::max(ghost.maxY, vertex.y);
			}
		}
		ASSERT_FALSE(ghost.empty());
		EXPECT_LE(ghost.minY, -0.275F + 0.002F);
		EXPECT_GE(ghost.maxY, -0.125F - 0.002F);
	}

	// A box joined to a box or to a prism draws whole at a sharp, a right, and a wide angle, the box to either side, at
	// the shipped config: at 16 px a metre a Light wall (2.4 px) is a box beside a Heavy prism (4.8 px). Three checks on
	// the screen, each in the millimetres the drawn points are rounded to, where a rounding sliver is under 2 mm thick
	// (twice its area over its perimeter; a point moves up to 0.71 mm, so an edge's two sides differ by under 1.5):
	// - the cap and faces cover the footprint on the ground;
	// - none of them reaches outside the footprint swept up by the lift (a straight face run up past the neighbouring
	//   face's slope would);
	// - no two of the cap and the faces of different bearings are drawn over each other.
	// A join under 30 degrees is clipped, and there the first check passes a bare piece under 30 square cm: the squared
	// tip's face is cut in two at the inner corner and leaves up to 25 of ground showing, between prisms as beside a box.
	// The third is made where the walls are 90 degrees or more apart on every side. Closer than that, one wall stands
	// in front of the other's face and its raised cap hides the foot of it, as it should: the stem at 140 degrees is 40
	// from the run's other half, and covers a triangle of the run's south face 0.2 m tall.
	// InsetOutline.LightBoxAtTwentyDegreesToHeavy pins what this cannot see, the straight faces in plan (a stretch given
	// twice draws the same); this pins that the view draws them, at their raise, on either side.
	TEST_F(WallViewTest, BoxJoinsDrawWhole) {
		pixelsPerMeter = 16.0F;
		const Foundation::Color strokeColor{0.0F, 1.0F, 0.0F, 1.0F};
		config.outlineColor = strokeColor;
		config.outlineTopColor = strokeColor;
		const Foundation::Color highlightColor = worldview::lighten(wallColor, config.walls.highlightLighten);
		static constexpr double kClippedBareSquareMm = 3000.0;
		static constexpr double kThickMm = 2.0;
		struct Largest {
			double squareMm = 0.0;
			double thicknessMm = 0.0;
		};
		const auto largestOf = [](const std::vector<geometry::RegionPolygon>& region) {
			Largest largest;
			for (const geometry::RegionPolygon& piece : region) {
				double						doubledArea = geometry::signedAreaDoubled(piece.outer).toDouble();
				double						perimeter = 0.0;
				std::vector<geometry::Ring> rings{piece.outer};
				for (const geometry::Ring& hole : piece.holes) {
					doubledArea += geometry::signedAreaDoubled(hole).toDouble();
					rings.push_back(hole);
				}
				for (const geometry::Ring& ring : rings) {
					for (std::size_t index = 0; index < ring.size(); ++index) {
						const Vec2i64 along = ring[(index + 1) % ring.size()] - ring[index];
						perimeter += std::hypot(static_cast<double>(along.x), static_cast<double>(along.y));
					}
				}
				largest.squareMm = std::max(largest.squareMm, doubledArea * 0.5);
				largest.thicknessMm = std::max(largest.thicknessMm, perimeter > 0.0 ? doubledArea / perimeter : 0.0);
			}
			return largest;
		};
		const auto check = [&](const std::string& label, bool clipped, bool oneInFront) {
			const worldview::WallView wallView = view();
			ASSERT_TRUE(shape.accepted()) << label;
			ASSERT_TRUE(wallView.error.empty()) << label << ": " << wallView.error;
			const auto liftMm = std::llround(static_cast<double>(worldview::wallLiftFor(worldview::WallLook::ShortWalls, config)) *
											 static_cast<double>(assets::ConstructionRegistry::Get().constraints().wallHeightMeters) * 1000.0);
			const std::vector<std::size_t>	   oneRegion(shape.segments.size(), 0);
			const std::vector<std::uint32_t>   oneRank(shape.segments.size(), 1);
			const geometry::WallRegionOutlines outlines = geometry::wallRegionOutlines(shape.geometrySegments, {}, shape.bands, oneRegion, oneRank);
			std::vector<geometry::Ring>		   footprint;
			std::vector<geometry::Ring>		   raisedFootprint;
			std::vector<geometry::Ring>		   sides;
			for (const std::vector<geometry::RegionEdge>& loop : outlines.regions.front()) {
				geometry::Ring ring = geometry::loopPoints(loop);
				geometry::Ring raised = ring;
				for (Vec2i64& point : raised) {
					point.y -= liftMm;
				}
				for (std::size_t index = 0; index < ring.size(); ++index) {
					const std::size_t next = (index + 1) % ring.size();
					geometry::Ring	  side{ring[index], ring[next], raised[next], raised[index]};
					if (geometry::signedAreaDoubled(side).sign() < 0) {
						std::reverse(side.begin(), side.end());
					}
					if (geometry::signedAreaDoubled(side).sign() != 0) {
						sides.push_back(std::move(side));
					}
				}
				raisedFootprint.push_back(std::move(raised));
				footprint.push_back(std::move(ring));
			}
			// The cap and each bearing's faces, by their colour; the highlight lies on the cap and counts with it.
			std::map<std::array<float, 4>, std::vector<geometry::Ring>> drawnByColor;
			std::vector<geometry::Ring>									drawn;
			for (const worldview::WallViewChunk& chunk : wallView.chunks) {
				for (std::size_t corner = 0; corner + 2 < chunk.mesh.indices.size(); corner += 3) {
					const Foundation::Color& color = chunk.mesh.colors[chunk.mesh.indices[corner]];
					if (sameColor(color, strokeColor)) {
						continue;
					}
					geometry::Ring triangle;
					for (std::size_t vertex = 0; vertex < 3; ++vertex) {
						const Foundation::Vec2 point = chunk.mesh.vertices[chunk.mesh.indices[corner + vertex]];
						triangle.push_back({std::llround(static_cast<double>(point.x) * 1000.0) + origin.x, std::llround(static_cast<double>(point.y) * 1000.0) + origin.y});
					}
					const int turn = geometry::signedAreaDoubled(triangle).sign();
					if (turn < 0) {
						std::reverse(triangle.begin(), triangle.end());
					}
					if (turn != 0) {
						const Foundation::Color& group = sameColor(color, highlightColor) ? wallColor : color;
						drawnByColor[{group.r, group.g, group.b, group.a}].push_back(triangle);
						drawn.push_back(std::move(triangle));
					}
				}
			}
			const Largest bare = largestOf(geometry::regionOfFills({footprint}, {drawn}));
			if (clipped) {
				EXPECT_LT(bare.squareMm, kClippedBareSquareMm) << label << ": footprint left bare";
			} else {
				EXPECT_LT(bare.thicknessMm, kThickMm) << label << ": footprint left bare, " << bare.squareMm << " square mm";
			}
			EXPECT_LT(largestOf(geometry::regionOfFills({drawn}, {footprint, raisedFootprint, sides})).thicknessMm, kThickMm)
				<< label << ": drawn outside the swept footprint";
			if (!oneInFront) {
				for (auto first = drawnByColor.begin(); first != drawnByColor.end(); ++first) {
					for (auto second = std::next(first); second != drawnByColor.end(); ++second) {
						const Largest both = largestOf(geometry::regionOfFills({first->second, second->second}, {}));
						EXPECT_LT(both.thicknessMm, kThickMm) << label << ": two colours drawn over each other, " << both.squareMm << " square mm";
					}
				}
			}
		};
		for (const std::string& other : {std::string("Light"), std::string("Heavy")}) {
			for (const int degrees : {20, 90, 140}) {
				const double	  radians = degrees * std::numbers::pi / 180.0;
				const Vec2i64	  south{std::llround(2500.0 * std::cos(radians)), std::llround(2500.0 * std::sin(radians))};
				const Vec2i64	  north{south.x, -south.y};
				const std::string label = other + " at " + std::to_string(degrees);
				const bool		  clipped = degrees < 30;
				world = construction::ConstructionWorld();
				wall({0, 0}, {3000, 0}, other);
				wall({0, 0}, south, "Light");
				check("corner, box to the south, " + label, clipped, degrees < 90);
				world = construction::ConstructionWorld();
				wall({0, 0}, {3000, 0}, other);
				wall({0, 0}, north, "Light");
				check("corner, box to the north, " + label, clipped, degrees < 90);
				world = construction::ConstructionWorld();
				wall({-3000, 0}, {0, 0}, other);
				wall({0, 0}, {3000, 0}, other);
				wall({0, 0}, south, "Light");
				check("stem, " + label, clipped, degrees != 90);
			}
		}
	}

	// The light is at 315 degrees: of a lone east-west wall the north cap edge is lit and the south is not; of a
	// north-south wall the west is lit and the east is not. Each band's centre sits insetFraction of the cap's width in
	// from its lit edge.
	TEST_F(WallViewTest, HighlightOnLitEdgesOnly) {
		const Foundation::Color highlightColor = worldview::lighten(wallColor, config.walls.highlightLighten);
		wall({0, 0}, {4000, 0});
		const worldview::WallView eastWest = view();
		const Box				  cap = boxOf(eastWest, wallColor);
		// The east half, away from the lit west end and its own band.
		const Box northBand = boxOf(eastWest, highlightColor, 2.0F, 5.0F);
		ASSERT_FALSE(cap.empty());
		ASSERT_FALSE(northBand.empty());
		EXPECT_LT(northBand.maxY, (cap.minY + cap.maxY) * 0.5F);
		EXPECT_NEAR((northBand.minY + northBand.maxY) * 0.5F, cap.minY + config.walls.highlightInsetFraction * (cap.maxY - cap.minY), 0.003F);

		world = construction::ConstructionWorld();
		wall({0, 0}, {0, 4000});
		const worldview::WallView northSouth = view();
		const Box				  sideCap = boxOf(northSouth, wallColor);
		// Away from the north end, which is lit too.
		const Box westBand = boxOf(northSouth, highlightColor);
		ASSERT_FALSE(sideCap.empty());
		bool westOnly = true;
		bool anyAlongTheSide = false;
		for (const DrawnVertex& vertex : verticesOf(northSouth, origin)) {
			if (sameColor(vertex.color, highlightColor) && vertex.y > 1.0F) {
				anyAlongTheSide = true;
				westOnly = westOnly && vertex.x < (sideCap.minX + sideCap.maxX) * 0.5F;
			}
		}
		EXPECT_FALSE(westBand.empty());
		EXPECT_TRUE(anyAlongTheSide);
		EXPECT_TRUE(westOnly);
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
		for (const DrawnVertex& vertex : verticesOf(wallView, origin)) {
			innerFace = innerFace || (sameColor(vertex.color, faceColor(0.0F, 1.0F)) && std::abs(vertex.y - 0.1F) < 0.002F);
		}
		EXPECT_TRUE(innerFace);
	}

	// An unbuilt door on a built wall draws over the cap as a ghost, see-through at the opening style's ghostAlpha, across
	// the whole cap as drawn; the cap under it stays whole. Everything else a built wall draws is opaque.
	TEST_F(WallViewTest, UnbuiltOpeningOnBuiltWall) {
		const SegmentId segment = wall({0, 0}, {4000, 0});
		ASSERT_NE(world.addOpening(segment, 0.5F, "Door", "Wood"), construction::kInvalidOpening);
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		Box ghost;
		for (const DrawnVertex& vertex : verticesOf(wallView, origin)) {
			if (vertex.color.a < 0.99F && vertex.x > 1.0F && vertex.x < 3.0F) {
				ghost.minY = std::min(ghost.minY, vertex.y);
				ghost.maxY = std::max(ghost.maxY, vertex.y);
				ghost.minX = std::min(ghost.minX, vertex.x);
				ghost.maxX = std::max(ghost.maxX, vertex.x);
			}
		}
		ASSERT_FALSE(ghost.empty());
		// The cap runs from -0.26 to -0.14 on the screen (FaceWidths); the ghost spans it, its outline reaching a little
		// past.
		EXPECT_LE(ghost.minY, -0.26F + 0.002F);
		EXPECT_GE(ghost.maxY, -0.14F - 0.002F);
		// The cap is one piece from end to end, under the door too.
		const Box cap = boxOf(wallView, wallColor);
		// Its free ends are faces held at a pixel, 42 mm.
		EXPECT_NEAR(cap.minX, 0.042F, 0.002F);
		EXPECT_NEAR(cap.maxX, 3.958F, 0.002F);
		std::size_t capVertices = 0;
		for (const DrawnVertex& vertex : verticesOf(wallView, origin)) {
			capVertices += sameColor(vertex.color, wallColor) ? 1 : 0;
		}
		EXPECT_LE(capVertices, 8U) << "a cap cut at the door would have more corners";
	}

	/// Triangles and their summed area per colour over every chunk of a view, checking each index lies in its chunk.
	struct ChunkTally {
		std::size_t										  triangles = 0;
		std::map<std::array<float, 4>, double> areaByColor;
	};

	ChunkTally tallyOf(const worldview::WallView& wallView) {
		ChunkTally tally;
		for (const worldview::WallViewChunk& chunk : wallView.chunks) {
			for (std::size_t corner = 0; corner + 2 < chunk.mesh.indices.size(); corner += 3) {
				std::array<glm::dvec2, 3> points{};
				const Foundation::Color&  color = chunk.mesh.colors[chunk.mesh.indices[corner]];
				for (std::size_t vertex = 0; vertex < 3; ++vertex) {
					const std::uint16_t index = chunk.mesh.indices[corner + vertex];
					EXPECT_LT(index, chunk.mesh.vertices.size());
					points[vertex] = {chunk.mesh.vertices[index].x, chunk.mesh.vertices[index].y};
				}
				const glm::dvec2 first = points[1] - points[0];
				const glm::dvec2 second = points[2] - points[0];
				tally.areaByColor[{color.r, color.g, color.b, color.a}] += std::abs(first.x * second.y - first.y * second.x) * 0.5;
				++tally.triangles;
			}
		}
		return tally;
	}

	// A wall graph cut into chunks draws what it draws in one: every triangle lands in exactly one chunk, a triangle a
	// cut crosses split between the two, so the area is the same and the count no smaller.
	TEST_F(WallViewTest, ChunksHoldEveryTriangleOnce) {
		Vec2i64 at{0, 0};
		for (int step = 0; step < 30; ++step) {
			const Vec2i64 next = (step % 2 == 0) ? Vec2i64{at.x + 1500, at.y} : Vec2i64{at.x, at.y + 1500};
			wall(at, next);
			at = next;
		}
		const worldview::WallView whole = view();
		ASSERT_TRUE(whole.error.empty()) << whole.error;
		ASSERT_EQ(whole.chunks.size(), 1U);
		const worldview::WallView chunked = view(-1.0F, whole.vertexCount / 4);
		ASSERT_TRUE(chunked.error.empty()) << chunked.error;
		EXPECT_GE(chunked.chunks.size(), 4U);
		for (const worldview::WallViewChunk& chunk : chunked.chunks) {
			EXPECT_FALSE(chunk.mesh.vertices.empty());
			EXPECT_LT(chunk.minX, chunk.maxX);
			// Its indices are 16-bit and its own: none reaches past its vertices, into another chunk's.
			EXPECT_LE(chunk.mesh.vertices.size(), worldview::kWallChunkVertexLimit);
			EXPECT_EQ(chunk.mesh.indices.size() % 3, 0U);
			for (const std::uint16_t index : chunk.mesh.indices) {
				ASSERT_LT(index, chunk.mesh.vertices.size());
			}
		}
		const ChunkTally wholeTally = tallyOf(whole);
		const ChunkTally chunkedTally = tallyOf(chunked);
		EXPECT_GE(chunkedTally.triangles, wholeTally.triangles);
		// A dropped triangle of the thinnest piece, a stroke, is about 0.01 square metres; the cuts' own rounding is far
		// under the tolerance.
		ASSERT_EQ(chunkedTally.areaByColor.size(), wholeTally.areaByColor.size());
		for (const auto& [color, area] : wholeTally.areaByColor) {
			EXPECT_NEAR(chunkedTally.areaByColor.at(color), area, 1e-4) << color[0] << "," << color[1] << "," << color[2] << "," << color[3];
		}
	}

	// The chunk limit is the 16-bit index limit.
	static_assert(worldview::kWallChunkVertexLimit == std::numeric_limits<std::uint16_t>::max());

	// A graph that cannot be held in chunks under the limit has no view at all, so it draws as a rejected graph, its
	// problem named. A staircase cut nowhere holds its vertices in one chunk: with the limit at exactly that many it
	// builds, and with the limit one under them it has no view.
	TEST_F(WallViewTest, GraphPastTheChunkLimitHasNoView) {
		Vec2i64 at{0, 0};
		for (int step = 0; step < 20; ++step) {
			const Vec2i64 next = (step % 2 == 0) ? Vec2i64{at.x + 1500, at.y} : Vec2i64{at.x, at.y + 1500};
			wall(at, next);
			at = next;
		}
		constexpr std::uint32_t kUncut = std::numeric_limits<std::uint32_t>::max();
		const worldview::WallView whole = view(-1.0F, kUncut);
		ASSERT_TRUE(whole.error.empty()) << whole.error;
		ASSERT_EQ(whole.chunks.size(), 1U);
		const worldview::WallView atTheLimit = view(-1.0F, kUncut, whole.vertexCount);
		EXPECT_TRUE(atTheLimit.error.empty()) << atTheLimit.error;
		ASSERT_EQ(atTheLimit.chunks.size(), 1U);
		EXPECT_EQ(atTheLimit.vertexCount, whole.vertexCount);
		const std::uint32_t limit = whole.vertexCount - 1;
		const worldview::WallView wallView = view(-1.0F, kUncut, limit);
		EXPECT_TRUE(wallView.chunks.empty());
		EXPECT_NE(wallView.error.find("drawn as a rejected graph"), std::string::npos) << wallView.error;
		EXPECT_NE(wallView.error.find("past the " + std::to_string(limit) + " limit"), std::string::npos) << wallView.error;
	}

	/// How many separate pieces the triangles drawn in `color` make: triangles sharing a vertex, or a vertex position,
	/// are one piece. Each stroked ring is one closed band.
	std::size_t piecesIn(const worldview::WallView& wallView, const Foundation::Color& color) {
		std::vector<std::size_t>									 parent;
		std::map<std::pair<std::int64_t, std::int64_t>, std::size_t> atPosition;
		const auto root = [&](std::size_t node) {
			while (parent[node] != node) {
				node = parent[node] = parent[parent[node]];
			}
			return node;
		};
		const auto join = [&](std::size_t first, std::size_t second) { parent[root(first)] = root(second); };
		for (const worldview::WallViewChunk& chunk : wallView.chunks) {
			for (std::size_t corner = 0; corner + 2 < chunk.mesh.indices.size(); corner += 3) {
				if (!sameColor(chunk.mesh.colors[chunk.mesh.indices[corner]], color)) {
					continue;
				}
				const std::size_t triangle = parent.size();
				parent.push_back(triangle);
				for (std::size_t vertex = 0; vertex < 3; ++vertex) {
					const Foundation::Vec2 point = chunk.mesh.vertices[chunk.mesh.indices[corner + vertex]];
					const std::pair<std::int64_t, std::int64_t> key{std::llround(point.x * 1e5F), std::llround(point.y * 1e5F)};
					const auto [found, added] = atPosition.try_emplace(key, triangle);
					if (!added) {
						join(triangle, found->second);
					}
				}
			}
		}
		std::size_t pieces = 0;
		for (std::size_t node = 0; node < parent.size(); ++node) {
			pieces += root(node) == node ? 1 : 0;
		}
		return pieces;
	}

	// Two Heavy walls from one vertex at a sharp angle clip into one cap a wall, and nothing else takes the top stroke: the
	// cuts' rounding along the inner edges leaves no sliver of cap to stroke as a line or a dot.
	TEST_F(WallViewTest, ClippedJoinStrokesOnlyItsCaps) {
		const Foundation::Color topColor{0.0F, 1.0F, 0.0F, 1.0F};
		config.outlineTopColor = topColor;
		// Nothing held, so the insets are the tapers themselves.
		config.walls.faceMinimumPixels = 0.5F;
		for (const double degrees : {20.0, 28.0}) {
			world = construction::ConstructionWorld();
			const double radians = degrees * std::numbers::pi / 180.0;
			wall({0, 0}, {3000, 0}, "Heavy");
			wall({0, 0}, {std::llround(3000.0 * std::cos(radians)), std::llround(3000.0 * std::sin(radians))}, "Heavy");
			const worldview::WallView wallView = view();
			ASSERT_TRUE(wallView.error.empty()) << wallView.error;
			EXPECT_EQ(piecesIn(wallView, topColor), 2U) << degrees;
		}
	}

	// Whatever the tuning, an ordinary wall's cap keeps its top stroke: here a Standard wall at the widest taper, whose cap
	// is 0.02 m wide, under a 0.2 m top stroke.
	TEST_F(WallViewTest, CapKeepsItsTopStrokeAtAnyTuning) {
		const Foundation::Color topColor{0.0F, 1.0F, 0.0F, 1.0F};
		config.outlineTopColor = topColor;
		config.walls.taperFraction = 0.45F;
		config.outlineTopWidthMeters = 0.2F;
		wall({0, 0}, {4000, 0});
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		EXPECT_EQ(piecesIn(wallView, topColor), 1U);
	}

} // namespace
#include <boolean/RingBoolean.h>
#include <polygon/Polygon.h>
namespace worldview_old {
	worldview::WallView buildWallView(const worldview::WallBuild& build);
}
namespace {
	// SCRATCH: prints a signature of the highlight's coverage for many joins, to compare two builds.
	TEST_F(WallViewTest, ScratchHighlightSignature) {
		const Foundation::Color highlightColor = worldview::lighten(wallColor, config.walls.highlightLighten);
		const auto				signature = [&](const std::string& name, float density) {
			 const std::vector<construction::WallGraphShape> shapes = construction::wallGraphShapes(world, config.walls.taperFraction);
			 if (shapes.empty() || !shapes.front().accepted()) {
				 std::printf("SIG %s d%g rejected\n", name.c_str(), static_cast<double>(density));
				 return;
			 }
			 worldview::WallBuild build;
			 build.shape = shapes.front();
			 std::vector<std::uint16_t> steps;
			 for (const std::uint8_t built : build.shape.built) {
				 steps.push_back(built != 0 ? 1 : 0);
			 }
			 build.regions = construction::wallRegions(build.shape, steps);
			 build.config = config;
			 build.wallLift = worldview::wallLiftFor(worldview::WallLook::ShortWalls, config);
			 build.pixelsPerMeter = density;
			 build.wallHeightMeters = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
			 build.segmentColors.assign(build.shape.segments.size(), wallColor);
			 build.openingStyle = assets::ConstructionRegistry::Get().rendering().opening;
			 const worldview::WallView wallView = worldview::buildWallView(build);
			 {
				 const worldview::WallView oldView = worldview_old::buildWallView(build);
				 const auto trianglesOf = [&](const worldview::WallView& of) {
					 std::vector<geometry::Ring> rings;
					 for (const worldview::WallViewChunk& chunk : of.chunks) {
						 for (std::size_t corner = 0; corner + 2 < chunk.mesh.indices.size(); corner += 3) {
							 if (!sameColor(chunk.mesh.colors[chunk.mesh.indices[corner]], highlightColor)) {
								 continue;
							 }
							 geometry::Ring ring;
							 for (std::size_t vertex = 0; vertex < 3; ++vertex) {
								 const Foundation::Vec2 point = chunk.mesh.vertices[chunk.mesh.indices[corner + vertex]];
								 ring.push_back({std::llround(static_cast<double>(point.x) * 1e6), std::llround(static_cast<double>(point.y) * 1e6)});
							 }
							 const int turn = geometry::signedAreaDoubled(ring).sign();
							 if (turn == 0) {
								 continue;
							 }
							 if (turn < 0) {
								 std::reverse(ring.begin(), ring.end());
							 }
							 rings.push_back(std::move(ring));
						 }
					 }
					 return rings;
				 };
				 const std::vector<geometry::Ring> oldRings = trianglesOf(oldView);
				 const std::vector<geometry::Ring> newRings = trianglesOf(wallView);
				 double symArea = 0.0;
				 double thickest = 0.0;
				 for (const auto& [within, without] : {std::pair{&oldRings, &newRings}, std::pair{&newRings, &oldRings}}) {
					 if (within->empty()) {
						 continue;
					 }
					 std::vector<std::vector<geometry::Ring>> outside;
					 if (!without->empty()) {
						 outside.push_back(*without);
					 }
					 for (const geometry::RegionPolygon& piece : geometry::regionOfFills({*within}, outside)) {
						 double doubled = geometry::signedAreaDoubled(piece.outer).toDouble();
						 double perimeter = 0.0;
						 std::vector<const geometry::Ring*> all{&piece.outer};
						 for (const geometry::Ring& hole : piece.holes) {
							 doubled += geometry::signedAreaDoubled(hole).toDouble();
							 all.push_back(&hole);
						 }
						 for (const geometry::Ring* ring : all) {
							 for (std::size_t index = 0; index < ring->size(); ++index) {
								 const Vec2i64 along = (*ring)[(index + 1) % ring->size()] - (*ring)[index];
								 perimeter += std::hypot(static_cast<double>(along.x), static_cast<double>(along.y));
							 }
						 }
						 symArea += doubled * 0.5;
						 thickest = std::max(thickest, perimeter > 0.0 ? doubled / perimeter : 0.0);
					 }
				 }
				 std::printf("CMP %s d%g symAreaSquareCm %.4f thickestMm %.4f old %zu new %zu\n", name.c_str(), static_cast<double>(density), symArea * 1e-8,
							 thickest * 1e-3, oldRings.size(), newRings.size());
			 }
			 double					   area = 0.0;
			 double					   centreX = 0.0;
			 double					   centreY = 0.0;
			 Box					   box;
			 for (const worldview::WallViewChunk& chunk : wallView.chunks) {
				 for (std::size_t corner = 0; corner + 2 < chunk.mesh.indices.size(); corner += 3) {
					 if (!sameColor(chunk.mesh.colors[chunk.mesh.indices[corner]], highlightColor)) {
						 continue;
					 }
					 std::array<glm::dvec2, 3> points{};
					 for (std::size_t vertex = 0; vertex < 3; ++vertex) {
						 const Foundation::Vec2 point = chunk.mesh.vertices[chunk.mesh.indices[corner + vertex]];
						 points[vertex] = {point.x, point.y};
						 box.minX = std::min(box.minX, point.x);
						 box.minY = std::min(box.minY, point.y);
						 box.maxX = std::max(box.maxX, point.x);
						 box.maxY = std::max(box.maxY, point.y);
					 }
					 const glm::dvec2 first = points[1] - points[0];
					 const glm::dvec2 second = points[2] - points[0];
					 const double	  piece = std::abs(first.x * second.y - first.y * second.x) * 0.5;
					 area += piece;
					 centreX += piece * (points[0].x + points[1].x + points[2].x) / 3.0;
					 centreY += piece * (points[0].y + points[1].y + points[2].y) / 3.0;
				 }
			 }
			 std::printf("SIG %s d%g err%d area %.5f centre %.4f %.4f box %.3f %.3f %.3f %.3f\n", name.c_str(), static_cast<double>(density),
						 wallView.error.empty() ? 0 : 1, area * 1e4, area > 0 ? centreX / area : 0.0, area > 0 ? centreY / area : 0.0,
						 static_cast<double>(box.minX), static_cast<double>(box.minY), static_cast<double>(box.maxX), static_cast<double>(box.maxY));
		};
		const std::array<std::string, 3> presets{"Light", "Standard", "Heavy"};
		const std::array<float, 2>		 densities{24.0F, 160.0F};
		for (const float faceMinimum : {1.0F}) {
			config.walls.faceMinimumPixels = faceMinimum;
			for (const std::string& first : presets) {
				for (const std::string& second : presets) {
					for (const int degrees : {10, 15, 20, 25, 28, 30, 45, 90, 135, 170}) {
						const double radians = degrees * std::numbers::pi / 180.0;
						for (const float density : densities) {
							world = construction::ConstructionWorld();
							wall({0, 0}, {3000, 0}, first);
							wall({0, 0}, {std::llround(3000.0 * std::cos(radians)), std::llround(3000.0 * std::sin(radians))}, second);
							signature("corner-" + first + "-" + second + "-" + std::to_string(degrees) + "-f" + std::to_string(faceMinimum), density);
							world = construction::ConstructionWorld();
							wall({-3000, 0}, {0, 0}, first);
							wall({0, 0}, {3000, 0}, first);
							wall({0, 0}, {std::llround(2500.0 * std::cos(radians)), std::llround(2500.0 * std::sin(radians))}, second);
							signature("stem-" + first + "-" + second + "-" + std::to_string(degrees) + "-f" + std::to_string(faceMinimum), density);
						}
					}
				}
			}
		}
		config.walls.faceMinimumPixels = 1.0F;
		for (const float density : densities) {
			world = construction::ConstructionWorld();
			wall({0, 0}, {4000, 0});
			wall({4000, 0}, {4000, 3000});
			wall({4000, 3000}, {0, 3000});
			wall({0, 3000}, {0, 0});
			wall({2000, 0}, {2000, 3000}, "Heavy");
			wall({0, 3000}, {1500, 1800}, "Light");
			signature("room", density);
			world = construction::ConstructionWorld();
			Vec2i64 at{0, 0};
			for (int step = 0; step < 30; ++step) {
				const Vec2i64 next = (step % 2 == 0) ? Vec2i64{at.x + 1500, at.y} : Vec2i64{at.x - 400, at.y + 1500};
				wall(at, next, presets[static_cast<std::size_t>(step % 3)]);
				at = next;
			}
			signature("zigzag", density);
		}
	}

} // namespace
