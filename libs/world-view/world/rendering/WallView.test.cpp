#include "world/rendering/WallView.h"
#include <construction/ConstructionPoints.test.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include "BaseShader.h"
#include "world/rendering/ColorShades.h"
#include "world/rendering/GlTest.test.h"

#include <assets/ConstructionRegistry.h>
#include <assets/FaceTone.h>
#include <assets/StrokeBands.h>
#include <assets/ViewConfig.h>
#include <cedar/backend/gl/GLBackend.h>
#include <boolean/RingBoolean.h>
#include <construction/ConstructionWorld.h>
#include <construction/OpeningGeometry.h>
#include <construction/WallShape.h>
#include <core/Vec2i64.h>
#include <offset/WallOffset.h>
#include <offset/WallPrism.h>
#include <polygon/Polygon.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/resources/RenderTarget.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>
#include <construction/StructureFrame.h>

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

	bool sameColor(const cedar::Color& left, const cedar::Color& right, float kTolerance = 1e-4F) {
		return std::abs(left.r - right.r) < kTolerance && std::abs(left.g - right.g) < kTolerance && std::abs(left.b - right.b) < kTolerance &&
			   std::abs(left.a - right.a) < kTolerance;
	}

	/// The colour at any coverage: a feathered edge's vertices keep their colour and ramp its alpha (walls-with-height 7.9).
	bool sameTint(const cedar::Color& left, const cedar::Color& right, float kTolerance = 1e-4F) {
		return std::abs(left.r - right.r) < kTolerance && std::abs(left.g - right.g) < kTolerance &&
			   std::abs(left.b - right.b) < kTolerance;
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
				world.commitSegment(standing, from, to, "Wood", thickness, construction::kInvalidFoundation, world.version());
			EXPECT_TRUE(result.ok());
			world.setSegmentState(result.id, state);
			return result.id;
		}

		/// A built foundation, and a wall on it.
		construction::FoundationId foundation(const geometry::Ring& ring) {
			const construction::CommitResult result = world.commitFoundation(standing, ring, "Wood");
			EXPECT_TRUE(result.ok());
			world.setState(result.id, FoundationState::Built);
			return result.id;
		}
		SegmentId wallOn(
			construction::FoundationId host, Vec2i64 from, Vec2i64 to, const std::string& thickness = "Standard", FoundationState state = FoundationState::Built
		) {
			const construction::SegmentCommitResult result = world.commitSegment(standing, from, to, "Wood", thickness, host, world.version());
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
			const std::vector<construction::WallGraphShape> shapes = construction::wallGraphShapes(world, world.structures().front(), config.walls.taperFraction);
			EXPECT_FALSE(shapes.empty());
			worldview::WallBuild build;
			build.shape = shapes.front();
			if (reshape) {
				reshape(build.shape);
			}
			std::vector<std::uint16_t> steps;
			for (std::size_t index = 0; index < build.shape.built.size(); ++index) {
				const auto			raised = heightStepsOf.find(build.shape.segments[index]);
				const std::uint16_t whole = build.shape.built[index] != 0 ? fullHeightSteps : 0;
				steps.push_back(raised != heightStepsOf.end() ? raised->second : whole);
			}
			std::vector<std::uint8_t> goingDown;
			for (const SegmentId segment : build.shape.segments) {
				goingDown.push_back(takenDown.contains(segment) ? 1 : 0);
			}
			build.regions = construction::wallRegions(build.shape, steps, goingDown);
			build.config = config;
			build.look = look;
			build.wallLift = lift >= 0.0F ? lift : worldview::wallLiftFor(look, config);
			build.blueprintLineColor = blueprintLineColor;
			build.blueprintLineWidthPixels = blueprintLineWidthPixels;
			build.fullHeightSteps = fullHeightSteps;
			build.chunkVertexBudget = chunkVertexBudget;
			build.chunkVertexLimit = chunkVertexLimit;
			build.pixelsPerMeter = pixelsPerMeter;
			build.wallHeightMeters = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
			for (const SegmentId segment : build.shape.segments) {
				const auto own = segmentColor.find(segment);
				build.segmentColors.push_back(own != segmentColor.end() ? own->second : wallColor);
			}
			for (const construction::WallNotchSpec& notch : build.shape.notches) {
				build.openings.push_back({.window = !notch.door, .color = openingColor});
			}
			build.openingStyle = assets::ConstructionRegistry::Get().rendering().opening;
			if (asOneStrip) {
				// One band with one interval: every piece goes to the nearest strip there is, and nothing is cut.
				const std::vector<std::vector<glm::vec2>> oneBand{{{-0.1F, -0.1F}, {0.1F, -0.1F}, {0.1F, 0.1F}, {-0.1F, 0.1F}}};
				cut = std::make_shared<const assets::StripCut>(assets::cutDepthStrips(oneBand, config));
			} else {
				cut = std::make_shared<const assets::StripCut>(worldview::wallStripCut(build.shape, config));
			}
			build.strips = cut;
			origin = standing.millimeters(build.shape.originPoint); // as the tests measure
			shape = build.shape;
			return worldview::buildWallView(build);
		}

		/// The box of every vertex drawn in `color`, in plan metres (the view's metres plus the origin).
		Box boxOf(const worldview::WallView& wallView, const cedar::Color& color, float fromX = -1e9F, float toX = 1e9F, float tolerance = 1e-4F) const {
			return boxWhere(wallView, fromX, toX, [&](const cedar::Color& drawn) { return sameColor(drawn, color, tolerance); });
		}

		/// The same at any coverage, so with a feathered edge's ramp: as far as anything in `color` reaches.
		Box reachOf(const worldview::WallView& wallView, const cedar::Color& color, float fromX = -1e9F, float toX = 1e9F) const {
			return boxWhere(wallView, fromX, toX, [&](const cedar::Color& drawn) { return sameTint(drawn, color); });
		}

		template <typename Matches>
		Box boxWhere(const worldview::WallView& wallView, float fromX, float toX, Matches matches) const {
			Box box;
			for (const worldview::WallViewChunk& chunk : wallView.chunks) {
				for (std::size_t index = 0; index < chunk.mesh.vertices.size(); ++index) {
					if (!matches(chunk.mesh.colors[index])) {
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

		cedar::Color faceColor(float normalX, float normalY) const {
			const float tone = assets::faceTone({normalX, normalY}, config);
			return {std::min(wallColor.r * tone, 1.0F), std::min(wallColor.g * tone, 1.0F), std::min(wallColor.b * tone, 1.0F), wallColor.a};
		}

		/// A line wall's colour (section 7.5): the wall's, lineOutlineMix of the way to the outline's.
		cedar::Color lineColor() const {
			const float mix = config.walls.lineOutlineMix;
			return {
				wallColor.r + (config.outlineColor.r - wallColor.r) * mix,
				wallColor.g + (config.outlineColor.g - wallColor.g) * mix,
				wallColor.b + (config.outlineColor.b - wallColor.b) * mix,
				wallColor.a,
			};
		}

		// Where the tests' millimetres are measured from.
		world::Frame standing = construction::test::landingFrame();
		construction::ConstructionWorld world;
		assets::ViewConfig				config;
		cedar::Color				wallColor{0.6F, 0.45F, 0.3F, 1.0F};
		cedar::Color				openingColor{0.2F, 0.3F, 0.9F, 1.0F};
		cedar::Color				blueprintLineColor{0.9F, 0.1F, 0.8F, 0.65F};
		float						blueprintLineWidthPixels = 1.0F;
		worldview::WallLook				look = worldview::WallLook::ShortWalls;
		/// The density the view is built at: the reference level's unless a test sets another.
		float							pixelsPerMeter = 24.0F;
		/// A wall's height in steps of `fullHeightSteps` where it is not a built wall's, whole, or a blueprint's, none.
		std::map<SegmentId, std::uint16_t> heightStepsOf;
		std::uint16_t					   fullHeightSteps = 1;
		/// The blueprints being taken down again.
		std::set<SegmentId> takenDown;
		Vec2i64							origin;
		construction::WallGraphShape	shape; // of the last view built
		std::shared_ptr<const assets::StripCut> cut; // and its depth strips
		/// The view is held as one strip, a box round everything, so nothing of it is cut or sorted.
		bool asOneStrip = false;
		/// A segment drawn in a colour of its own, not `wallColor`.
		std::map<SegmentId, cedar::Color> segmentColor;
		/// Changes the sim's shape before the view is built from it, for a shape the sim's own checks never give.
		std::function<void(construction::WallGraphShape&)> reshape;
	};

	/// Every vertex of the view, its colour, and its plan position (the view's metres plus the origin).
	struct DrawnVertex {
		cedar::Color color;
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

	/// How many separate pieces the triangles drawn in `color` make: triangles sharing a vertex, or a vertex position,
	/// are one piece. Each stroked ring is one closed band.
	std::size_t piecesIn(const worldview::WallView& wallView, const cedar::Color& color) {
		std::vector<std::size_t>									 parent;
		std::map<std::pair<std::int64_t, std::int64_t>, std::size_t> atPosition;
		const auto													 root = [&](std::size_t node) {
			  while (parent[node] != node) {
				  node = parent[node] = parent[parent[node]];
			  }
			  return node;
		};
		const auto join = [&](std::size_t first, std::size_t second) {
			parent[root(first)] = root(second);
		};
		for (const worldview::WallViewChunk& chunk : wallView.chunks) {
			for (std::size_t corner = 0; corner + 2 < chunk.mesh.indices.size(); corner += 3) {
				if (!sameTint(chunk.mesh.colors[chunk.mesh.indices[corner]], color)) {
					continue;
				}
				const std::size_t triangle = parent.size();
				parent.push_back(triangle);
				for (std::size_t vertex = 0; vertex < 3; ++vertex) {
					const cedar::Vec2							point = chunk.mesh.vertices[chunk.mesh.indices[corner + vertex]];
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

	/// Whether a colour is `color` at any tone and any coverage: a face's tone multiplies its three channels alike.
	bool tonedFrom(const cedar::Color& drawn, const cedar::Color& color) {
		const float tone = drawn.r / color.r;
		return tone > 0.0F && std::abs(drawn.g - color.g * tone) < 1e-3F && std::abs(drawn.b - color.b * tone) < 1e-3F;
	}

	/// Calls `each(strip, corners)` for every triangle of the view with the strip that holds it, the corners in the
	/// view's own metres.
	template <typename Each>
	void eachStripTriangle(const worldview::WallView& wallView, Each each) {
		for (std::size_t strip = 0; strip < wallView.strips.size(); ++strip) {
			const worldview::WallViewStrip& held = wallView.strips[strip];
			if (held.range.indexCount == 0) {
				continue; // a strip that draws nothing may name a chunk the view never made
			}
			const cedar::TessellatedMesh& mesh = wallView.chunks[held.chunk].mesh;
			for (std::uint32_t index = held.range.firstIndex; index + 2 < held.range.firstIndex + held.range.indexCount; index += 3) {
				std::array<DrawnVertex, 3> corners{};
				for (std::uint32_t corner = 0; corner < 3; ++corner) {
					const std::uint16_t vertex = mesh.indices[index + corner];
					corners[corner] = {mesh.colors[vertex], mesh.vertices[vertex].x, mesh.vertices[vertex].y};
				}
				each(strip, corners);
			}
		}
	}

	/// Whether a triangle holds a point, clear of its edges.
	bool holdsWithin(const std::array<DrawnVertex, 3>& triangle, float x, float y) {
		const auto side = [&](std::size_t from, std::size_t to) {
			return (static_cast<double>(triangle[to].x) - triangle[from].x) * (static_cast<double>(y) - triangle[from].y) -
				   (static_cast<double>(triangle[to].y) - triangle[from].y) * (static_cast<double>(x) - triangle[from].x);
		};
		constexpr double			kClear = 1e-7; // of an edge two pieces share
		const std::array<double, 3> sides{side(0, 1), side(1, 2), side(2, 0)};
		return std::all_of(sides.begin(), sides.end(), [](double value) { return value > kClear; }) ||
			   std::all_of(sides.begin(), sides.end(), [](double value) { return value < -kClear; });
	}

	/// Whether a whole fill of exactly `color` is drawn over a point in plan metres, whatever is drawn over that.
	bool fillsAt(const worldview::WallView& wallView, Vec2i64 origin, glm::dvec2 point, const cedar::Color& color) {
		const auto x = static_cast<float>(point.x - static_cast<double>(origin.x) * 0.001);
		const auto y = static_cast<float>(point.y - static_cast<double>(origin.y) * 0.001);
		bool	   fills = false;
		eachStripTriangle(wallView, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) {
			const bool all = std::all_of(corners.begin(), corners.end(), [&](const DrawnVertex& corner) { return sameColor(corner.color, color); });
			fills = fills || (all && holdsWithin(corners, x, y));
		});
		return fills;
	}

	/// How many triangles, of any colour and coverage, are drawn over a point in plan metres.
	std::size_t drawnOver(const worldview::WallView& wallView, Vec2i64 origin, glm::dvec2 point) {
		const auto	x = static_cast<float>(point.x - static_cast<double>(origin.x) * 0.001);
		const auto	y = static_cast<float>(point.y - static_cast<double>(origin.y) * 0.001);
		std::size_t over = 0;
		eachStripTriangle(wallView, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) { over += holdsWithin(corners, x, y) ? 1 : 0; });
		return over;
	}

	/// How many of six points of a Standard wall's cap a fill of `color` is drawn over: a hair in from each long edge of
	/// the cap, at the middle of an opening 0.9 m wide `middle` along an east to west wall and near its two ends.
	std::size_t capFillsOver(const worldview::WallView& wallView, Vec2i64 origin, double middle, const cedar::Color& color) {
		std::size_t filled = 0;
		for (const double along : {-0.42, 0.01, 0.42}) {
			for (const double edge : {-0.255, -0.145}) {
				filled += fillsAt(wallView, origin, {middle + along, edge}, color) ? 1 : 0;
			}
		}
		return filled;
	}

	/// How many draws a view takes while the doors in `open` show open, all its strips in view.
	std::size_t drawsOf(const worldview::WallView& wallView, const std::unordered_set<construction::OpeningId>& open) {
		const std::span<const worldview::WallViewStrip> strips(wallView.strips);
		std::vector<worldview::WallDrawRange>			ranges;
		std::size_t										draws = 0;
		for (std::size_t first = 0, past = 0; first < strips.size(); first = past) {
			while (past < strips.size() && strips[past].chunk == strips[first].chunk) {
				++past;
			}
			worldview::wallDrawRanges(strips.subspan(first, past - first), wallView.doorPieces, open, ranges);
			draws += ranges.size();
		}
		return draws;
	}

	/// The view as it is drawn while the doors in `open` show open (section 7.10), each strip's draws put together in
	/// their order in a chunk of its own: a chunk's two meshes together may pass what 16-bit indices reach.
	worldview::WallView drawnWith(const worldview::WallView& wallView, const std::unordered_set<construction::OpeningId>& open) {
		constexpr std::uint32_t kNotTaken = std::numeric_limits<std::uint32_t>::max();
		worldview::WallView		drawn;
		drawn.strips = wallView.strips;
		std::array<std::vector<std::vector<std::uint32_t>>, 2> taken; // where each vertex went, by mesh and chunk: no two strips share one
		for (const worldview::WallViewChunk& chunk : wallView.chunks) {
			taken[0].emplace_back(chunk.mesh.vertices.size(), kNotTaken);
			taken[1].emplace_back(chunk.whenOpen.vertices.size(), kNotTaken);
		}
		std::vector<worldview::WallDrawRange> ranges;
		for (std::size_t index = 0; index < drawn.strips.size(); ++index) {
			worldview::WallViewStrip& strip = drawn.strips[index];
			if (strip.range.indexCount == 0) {
				EXPECT_EQ(strip.doorPieceCount, 0U) << "strip " << index << " draws nothing shut, so WallViews skips it open too";
				continue;
			}
			const std::uint16_t		from = strip.chunk;
			cedar::TessellatedMesh& into = drawn.chunks.emplace_back().mesh;
			worldview::wallDrawRanges(std::span(wallView.strips).subspan(index, 1), wallView.doorPieces, open, ranges);
			for (const worldview::WallDrawRange& range : ranges) {
				const worldview::WallViewChunk& chunk = wallView.chunks[from];
				const cedar::TessellatedMesh&	mesh = range.open ? chunk.whenOpen : chunk.mesh;
				std::vector<std::uint32_t>&		went = taken[range.open ? 1 : 0][from];
				EXPECT_LE(range.firstIndex + range.indexCount, mesh.indices.size());
				for (std::uint32_t at = range.firstIndex; at < range.firstIndex + range.indexCount; ++at) {
					const std::uint16_t vertex = mesh.indices[at];
					if (went[vertex] == kNotTaken) {
						went[vertex] = static_cast<std::uint32_t>(into.vertices.size());
						into.vertices.push_back(mesh.vertices[vertex]);
						into.colors.push_back(mesh.colors[vertex]);
					}
					into.indices.push_back(static_cast<std::uint16_t>(went[vertex]));
				}
			}
			EXPECT_LE(into.vertices.size(), worldview::kWallChunkVertexLimit);
			strip.chunk = static_cast<std::uint16_t>(drawn.chunks.size() - 1);
			strip.range.firstIndex = 0;
			strip.range.indexCount = static_cast<std::uint32_t>(into.indices.size());
		}
		return drawn;
	}

	// A Standard wall is 0.2 m thick, its taper 0.2 of that, 0.04 m, and a 2.5 m wall at shortLift 0.08 rises 0.2 m. The
	// south face runs from the base edge at y 0.1 up to the cap's edge, 0.06 in plan and raised 0.2: 0.24 m on screen.
	// In the full-height view it rises 0.875 m (heightRatio 0.35): the face is 0.915 m, and the cap's north edge, 0.04
	// in from the base's at y -0.1, hides 0.835 m of the floor north of the wall.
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

		look = worldview::WallLook::FullHeight;
		const worldview::WallView fullView = view();
		ASSERT_TRUE(fullView.error.empty()) << fullView.error;
		const Box fullSouth = boxOf(fullView, faceColor(0.0F, 1.0F));
		ASSERT_FALSE(fullSouth.empty());
		EXPECT_NEAR(fullSouth.maxY, 0.1F, 0.002F);
		EXPECT_NEAR(fullSouth.maxY - fullSouth.minY, 0.915F, 0.002F);
		const Box fullCap = boxOf(fullView, wallColor);
		ASSERT_FALSE(fullCap.empty());
		EXPECT_NEAR(-0.1F - fullCap.minY, 0.835F, 0.002F);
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
	// (0.0417 m), so the hold raises it to 1/24 m and the cap is what is left: 0.2 - 2/24 = 0.1167 m, 2.8 px. Its ends
	// are free and have no taper: the cap runs the wall's whole length, raised by the lift, and the south end's face
	// stands straight on the end's own line, the wall's full width at its foot and the lift tall.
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
		EXPECT_NEAR(cap.minY, -0.2F, 0.0005F);
		EXPECT_NEAR(cap.maxY, 3.8F, 0.0005F);
		const Box southEnd = boxOf(wallView, faceColor(0.0F, 1.0F));
		ASSERT_FALSE(southEnd.empty());
		EXPECT_NEAR(southEnd.minY, 3.8F, 0.0005F);
		EXPECT_NEAR(southEnd.maxY, 4.0F, 0.0005F);
		EXPECT_NEAR(southEnd.maxX - southEnd.minX, 0.2F, 0.0005F);
	}

	// Section 7.5's limit on a Light wall, 0.15 m thick with a 0.2 m lift. It stands as a prism while it is wide enough
	// on the screen for a held face each side and the least cap, 3 px, so from 20 px a metre. Under that it is a line:
	// one band on its centreline at the wall's lift, in the wall's colour lineOutlineMix of the way to the outline's,
	// with no face, cap, highlight, or stroke.
	TEST_F(WallViewTest, PrismOrLineByWidth) {
		const auto northSouth = [&](float density) {
			world = construction::ConstructionWorld();
			pixelsPerMeter = density;
			wall({0, 0}, {0, 4000}, "Light");
			return view();
		};
		const auto eastWest = [&](float density, float lift = -1.0F) {
			world = construction::ConstructionWorld();
			pixelsPerMeter = density;
			wall({0, 0}, {4000, 0}, "Light");
			return view(lift);
		};
		const cedar::Color eastColor = faceColor(1.0F, 0.0F);
		const cedar::Color line = lineColor();
		const auto		   onlyTheLine = [&](const worldview::WallView& wallView) {
			const std::vector<DrawnVertex> vertices = verticesOf(wallView, origin);
			return !vertices.empty() &&
				   std::all_of(vertices.begin(), vertices.end(), [&](const DrawnVertex& vertex) { return sameTint(vertex.color, line); });
		};

		// The reference level, 3.6 px: a prism as the thicker walls are. Its side strips are held at a pixel, 42 mm, and
		// the cap is what is left, 1.6 px.
		const worldview::WallView reference = northSouth(24.0F);
		ASSERT_TRUE(reference.error.empty()) << reference.error;
		const Box strip = boxOf(reference, eastColor);
		ASSERT_FALSE(strip.empty());
		EXPECT_NEAR(strip.maxX - strip.minX, 1.0F / 24.0F, 0.0006F);
		const Box narrowCap = boxOf(reference, wallColor);
		EXPECT_NEAR(narrowCap.maxX - narrowCap.minX, 0.15F - 2.0F / 24.0F, 0.0011F);

		// The limit is exact: at 20 px a metre the wall is 3 px, with strips of a pixel, 50 mm, and a cap of a pixel.
		const worldview::WallView atTheLimit = northSouth(20.0F);
		const Box				  limitStrip = boxOf(atTheLimit, eastColor);
		ASSERT_FALSE(limitStrip.empty());
		EXPECT_NEAR(limitStrip.maxX - limitStrip.minX, 0.05F, 0.0005F);
		const Box limitCap = boxOf(atTheLimit, wallColor);
		EXPECT_NEAR(limitCap.maxX - limitCap.minX, 0.05F, 0.0005F);

		// At 19.5 px a metre it is 2.925 px, a line as wide as the wall: whole over that width less a feather (a pixel)
		// and ramped out half a feather past each side. Its ends are the wall's, cut square with no ramp, raised by the
		// lift.
		const worldview::WallView thin = northSouth(19.5F);
		ASSERT_TRUE(thin.error.empty()) << thin.error;
		EXPECT_TRUE(onlyTheLine(thin));
		const float pixel = 1.0F / 19.5F;
		const Box	whole = boxOf(thin, line);
		ASSERT_FALSE(whole.empty());
		EXPECT_NEAR(whole.minX, -(0.15F - pixel) * 0.5F, 0.0005F);
		EXPECT_NEAR(whole.maxX, (0.15F - pixel) * 0.5F, 0.0005F);
		const Box reach = reachOf(thin, line);
		EXPECT_NEAR(reach.minX, -(0.15F + pixel) * 0.5F, 0.0005F);
		EXPECT_NEAR(reach.maxX, (0.15F + pixel) * 0.5F, 0.0005F);
		EXPECT_NEAR(reach.minY, -0.2F, 0.0005F);
		EXPECT_NEAR(reach.maxY, 3.8F, 0.0005F);

		// A line is partOutline minimumPixels wide at the least. At 4 px a metre the wall is 0.6 px and its line a pixel,
		// 0.25 m: the two ramps meet on the centreline, the one place it is whole.
		const worldview::WallView farOut = eastWest(4.0F);
		ASSERT_TRUE(farOut.error.empty()) << farOut.error;
		EXPECT_TRUE(onlyTheLine(farOut));
		const Box farWhole = boxOf(farOut, line);
		ASSERT_FALSE(farWhole.empty());
		EXPECT_NEAR(farWhole.minX, 0.0F, 0.0005F);
		EXPECT_NEAR(farWhole.maxX, 4.0F, 0.0005F);
		EXPECT_NEAR(farWhole.minY, -0.2F, 0.0005F);
		EXPECT_NEAR(farWhole.maxY, -0.2F, 0.0005F);
		const Box farReach = reachOf(farOut, line);
		EXPECT_NEAR(farReach.minY, -0.45F, 0.0005F);
		EXPECT_NEAR(farReach.maxY, 0.05F, 0.0005F);

		// The width alone decides, in either view: in the full-height view, a 0.875 m lift, the wall is a line at 19.5 px
		// a metre, its band raised by that lift with no cap, nothing drawn but the line and the south face under it, and
		// a prism at 20.
		look = worldview::WallLook::FullHeight;
		const worldview::WallView tall = eastWest(19.5F);
		ASSERT_TRUE(tall.error.empty()) << tall.error;
		EXPECT_TRUE(boxOf(tall, wallColor).empty());
		const cedar::Color			   southFace = faceColor(0.0F, 1.0F);
		const std::vector<DrawnVertex> tallVertices = verticesOf(tall, origin);
		ASSERT_FALSE(tallVertices.empty());
		EXPECT_TRUE(std::all_of(tallVertices.begin(), tallVertices.end(), [&](const DrawnVertex& vertex) {
			return sameTint(vertex.color, line) || sameTint(vertex.color, southFace);
		})) << "a line wall at full height is its line and its south face, nothing else";
		EXPECT_FALSE(boxOf(tall, southFace).empty());
		const Box tallWhole = boxOf(tall, line);
		ASSERT_FALSE(tallWhole.empty());
		EXPECT_NEAR((tallWhole.minY + tallWhole.maxY) * 0.5F, -0.875F, 0.0005F);
		EXPECT_FALSE(boxOf(eastWest(20.0F), wallColor).empty());
	}

	// Section 7.5: in the full-height view a line wall stands under its line. At 16 px a metre a Light wall (2.4 px) is
	// a line 0.15 m wide, a feather is 1/16 m, and the lift is 0.875 m.
	// - A wall running east to west: its band is whole from end to end at the lift, over its built door and window. Its
	//   south side has a face in the south face's colour from the ground edge, y 0.075, feathered there, up to the
	//   band's south edge, cut hard at the wall's two ends. Under the band's south half the band's own triangles are
	//   drawn first in that colour: whole from where the band's south ramp starts (0.044 m south of the centreline) to
	//   where it ends, and fading out across the whole band to nothing at its north ramp. The door is its colour on the
	//   face from the ground to its head, lineOutlineMix of the way to the outline's, and the window the glass's from
	//   its sill to its head, each from the face's tone.
	// - The same wall part risen: an opening whose head reaches what stands breaks the band, and one whose sill is over
	//   what stands draws nothing, as on a standing wall.
	// - A wall running north to south has no long face, and at its south end a face as wide as its band.
	// - Two lines mitred at a corner: the face starts at the mitre, the outer one at a south-east corner and the inner
	//   one at a north-west corner, where the wall running south has its end's face. Under the band's ramp the face's
	//   colour goes with the ramp to its own corner, half a feather past the mitre.
	// - A line's end against standing walls has no face, where the same end free has one.
	// - A face under faceMinimumPixels wide is not drawn: at 8 px a metre the lift is 7 px, and a wall 5 degrees off
	//   north to south would show 0.61 px of its long side, one 10 degrees off 1.2 px.
	TEST_F(WallViewTest, ALineWallStandsUnderItsLineAtFullHeight) {
		look = worldview::WallLook::FullHeight;
		pixelsPerMeter = 16.0F;
		const float		   feather = 1.0F / 16.0F;
		const float		   lift = 0.875F;
		const cedar::Color line = lineColor();
		const cedar::Color south = faceColor(0.0F, 1.0F);
		const auto		   tonedSouth = [&](const cedar::Color& color) {
			const float tone = assets::faceTone({0.0F, 1.0F}, config);
			return cedar::Color{std::min(color.r * tone, 1.0F), std::min(color.g * tone, 1.0F), std::min(color.b * tone, 1.0F), color.a};
		};
		const auto drawnIn = [&](const worldview::WallView& wallView, const cedar::Color& color) {
			const std::vector<DrawnVertex> vertices = verticesOf(wallView, origin);
			return std::count_if(vertices.begin(), vertices.end(), [&](const DrawnVertex& vertex) { return sameTint(vertex.color, color); });
		};

		const SegmentId					light = wall({0, 0}, {4000, 0}, "Light");
		const construction::OpeningId door = world.addOpening(light, 0.25F, "Door", "Wood", "Regular");
		ASSERT_TRUE(world.setOpeningState(door, FoundationState::Built));
		const construction::OpeningId window = world.addOpening(light, 0.75F, "Window", "Wood", "Regular");
		ASSERT_TRUE(world.setOpeningState(window, FoundationState::Built));
		const worldview::WallView eastWest = view();
		ASSERT_TRUE(eastWest.error.empty()) << eastWest.error;
		EXPECT_EQ(piecesIn(eastWest, line), 1U);
		const Box band = reachOf(eastWest, line);
		ASSERT_FALSE(band.empty());
		EXPECT_NEAR(band.minX, 0.0F, 0.0005F);
		EXPECT_NEAR(band.maxX, 4.0F, 0.0005F);
		EXPECT_NEAR((band.minY + band.maxY) * 0.5F, -lift, 0.0005F);
		const Box face = boxOf(eastWest, south);
		ASSERT_FALSE(face.empty());
		EXPECT_NEAR(face.minX, 0.0F, 0.0005F);
		EXPECT_NEAR(face.maxX, 4.0F, 0.0005F);
		EXPECT_NEAR(face.minY, -lift + (0.15F - feather) * 0.5F, 0.0005F);
		EXPECT_NEAR(face.maxY, 0.075F - feather * 0.5F, 0.0005F);
		EXPECT_NEAR(reachOf(eastWest, south).minY, -lift - (0.15F - feather) * 0.5F, 0.0005F);
		EXPECT_NEAR(reachOf(eastWest, south).maxY, 0.075F + feather * 0.5F, 0.0005F);

		ASSERT_EQ(shape.notches.size(), 2U);
		const assets::StyleColor& glass = assets::ConstructionRegistry::Get().rendering().opening.glassColor;
		const cedar::Color		  leaf = tonedSouth(openingColor);
		const float				  mix = config.walls.lineOutlineMix;
		const cedar::Color		  outline = config.outlineColor;
		const std::array<cedar::Color, 2> colors{
			cedar::Color{leaf.r + (outline.r - leaf.r) * mix, leaf.g + (outline.g - leaf.g) * mix, leaf.b + (outline.b - leaf.b) * mix, leaf.a},
			tonedSouth({glass.r, glass.g, glass.b, glass.a}),
		};
		for (std::size_t index = 0; index < 2; ++index) {
			const construction::WallNotchSpec& notch = shape.notches[index];
			SCOPED_TRACE(notch.door ? "door" : "window");
			ASSERT_LT(notch.headMm, 2500);
			const Box drawn = reachOf(eastWest, colors[notch.door ? 0 : 1]);
			ASSERT_FALSE(drawn.empty());
			EXPECT_NEAR(drawn.minX, static_cast<float>(std::min(notch.from.x, notch.to.x)) * kMillimetre, 0.0005F);
			EXPECT_NEAR(drawn.maxX, static_cast<float>(std::max(notch.from.x, notch.to.x)) * kMillimetre, 0.0005F);
			EXPECT_NEAR(drawn.minY, 0.075F - lift * static_cast<float>(notch.headMm) / 2500.0F - feather * 0.5F, 0.0005F);
			EXPECT_NEAR(drawn.maxY, 0.075F - lift * static_cast<float>(notch.sillMm) / 2500.0F + feather * 0.5F, 0.0005F);
		}

		// The same wall a fifth risen, 0.5 m: the door's head is over what stands, so it breaks the band and is on the
		// face to the band; the window's sill is over what stands, and nothing of it is drawn.
		for (const construction::WallNotchSpec& notch : shape.notches) {
			if (!notch.door) {
				ASSERT_GT(notch.sillMm, 500);
			}
		}
		heightStepsOf[light] = 1;
		fullHeightSteps = 5;
		const worldview::WallView risen = view();
		ASSERT_TRUE(risen.error.empty()) << risen.error;
		EXPECT_EQ(piecesIn(risen, line), 2U);
		EXPECT_GT(drawnIn(risen, openingColor), 0);
		EXPECT_GT(drawnIn(risen, colors[0]), 0);
		EXPECT_EQ(drawnIn(risen, colors[1]), 0);
		EXPECT_EQ(drawnIn(risen, cedar::Color{glass.r, glass.g, glass.b, glass.a}), 0);
		heightStepsOf.clear();
		fullHeightSteps = 1;

		world = construction::ConstructionWorld();
		wall({0, 0}, {0, 4000}, "Light");
		const worldview::WallView northSouth = view();
		ASSERT_TRUE(northSouth.error.empty()) << northSouth.error;
		EXPECT_EQ(drawnIn(northSouth, line) + drawnIn(northSouth, south), static_cast<std::ptrdiff_t>(northSouth.vertexCount));
		const Box end = boxOf(northSouth, south);
		ASSERT_FALSE(end.empty());
		EXPECT_NEAR(end.minX, -0.075F, 0.0005F);
		EXPECT_NEAR(end.maxX, 0.075F, 0.0005F);
		EXPECT_NEAR(end.minY, 4.0F - lift, 0.0005F);
		EXPECT_NEAR(end.maxY, 4.0F - feather * 0.5F, 0.0005F);

		world = construction::ConstructionWorld();
		wall({0, 0}, {3000, 0}, "Light");
		wall({3000, 0}, {3000, -2500}, "Light");
		const worldview::WallView southEast = view();
		ASSERT_TRUE(southEast.error.empty()) << southEast.error;
		EXPECT_EQ(piecesIn(southEast, line), 1U);
		EXPECT_NEAR(boxOf(southEast, south).maxX, 3.075F + feather * 0.5F, 0.0005F);
		for (const DrawnVertex& vertex : verticesOf(southEast, origin)) {
			if (sameTint(vertex.color, south) && vertex.y > 0.075F + feather * 0.5F - lift + 0.0005F) {
				EXPECT_LE(vertex.x, 3.075F + 0.0005F) << vertex.x << ", " << vertex.y;
			}
		}

		world = construction::ConstructionWorld();
		wall({0, 0}, {3000, 0}, "Light");
		wall({0, 0}, {0, 2500}, "Light");
		const worldview::WallView northWest = view();
		ASSERT_TRUE(northWest.error.empty()) << northWest.error;
		// Under the band the face reaches the centreline's corner; below it, no further west than the mitre.
		for (const DrawnVertex& vertex : verticesOf(northWest, origin)) {
			if (sameTint(vertex.color, south) && vertex.y > 0.075F - lift + 0.0005F && vertex.y < 1.0F) {
				EXPECT_GE(vertex.x, 0.075F - 0.0005F) << vertex.x << ", " << vertex.y;
			}
		}
		EXPECT_NEAR(boxOf(northWest, south, -1.0F, -0.07F).minY, 2.5F - lift, 0.0005F);

		// A stem from the north-west ends facing south-east, a tone no other face here has.
		const cedar::Color stemEnd = faceColor(std::numbers::sqrt2_v<float> * 0.5F, std::numbers::sqrt2_v<float> * 0.5F);
		ASSERT_FALSE(sameTint(stemEnd, south));
		ASSERT_FALSE(sameTint(stemEnd, faceColor(-std::numbers::sqrt2_v<float> * 0.5F, std::numbers::sqrt2_v<float> * 0.5F)));
		world = construction::ConstructionWorld();
		wall({-2000, -2000}, {0, 0}, "Light");
		EXPECT_GT(drawnIn(view(), stemEnd), 0);
		wall({-3000, 0}, {0, 0}, "Heavy");
		wall({0, 0}, {3000, 0}, "Heavy");
		const worldview::WallView tee = view();
		ASSERT_TRUE(tee.error.empty()) << tee.error;
		EXPECT_GT(drawnIn(tee, line), 0);
		EXPECT_EQ(drawnIn(tee, stemEnd), 0);

		pixelsPerMeter = 8.0F;
		const auto longSide = [&](double degrees) {
			world = construction::ConstructionWorld();
			const double radians = degrees * std::numbers::pi / 180.0;
			wall({0, 0}, {std::llround(4000.0 * std::sin(radians)), std::llround(4000.0 * std::cos(radians))}, "Light");
			const worldview::WallView wallView = view();
			EXPECT_TRUE(wallView.error.empty()) << wallView.error;
			return drawnIn(wallView, faceColor(static_cast<float>(-std::cos(radians)), static_cast<float>(std::sin(radians))));
		};
		EXPECT_EQ(longSide(5.0), 0);
		EXPECT_GT(longSide(10.0), 0);
	}

	// Section 7.5's table, level by level of the shipped `walls detailLevels`, in the short-wall view (a 0.2 m lift). A
	// prism running north to south shows its east strip and its cap at the widths the table gives, in pixels at the
	// level's own density, with a highlight on the cap, and the same wall running east to west shows its south face. A
	// strip of 0 is a line: nothing is drawn but the line, as wide as the table gives.
	TEST_F(WallViewTest, SmallSizes) {
		ASSERT_EQ(config.walls.detailLevels, (std::vector<float>{2.0F, 4.0F, 8.0F, 16.0F, 24.0F, 48.0F, 96.0F, 160.0F}));
		struct Preset {
			const char*			 thickness;
			std::array<float, 8> stripPixels;
			std::array<float, 8> capOrLinePixels;
		};
		const std::array<Preset, 3> presets{{
			{"Light", {0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 1.44F, 2.88F, 4.8F}, {1.0F, 1.0F, 1.2F, 2.4F, 1.6F, 4.32F, 8.64F, 14.4F}},
			{"Standard", {0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 1.92F, 3.84F, 6.4F}, {1.0F, 1.0F, 1.6F, 1.2F, 2.8F, 5.76F, 11.52F, 19.2F}},
			{"Heavy", {0.0F, 0.0F, 0.0F, 1.0F, 1.44F, 2.88F, 5.76F, 9.6F}, {1.0F, 1.2F, 2.4F, 2.8F, 4.32F, 8.64F, 17.28F, 28.8F}},
		}};
		const cedar::Color eastColor = faceColor(1.0F, 0.0F);
		const cedar::Color southColor = faceColor(0.0F, 1.0F);
		const cedar::Color			line = lineColor();
		const cedar::Color			highlightColor = worldview::lighten(wallColor, config.walls.highlightLighten);
		const auto					drawnIn = [&](const worldview::WallView& wallView, const cedar::Color& color) {
			 const std::vector<DrawnVertex> vertices = verticesOf(wallView, origin);
			 return static_cast<std::size_t>(std::count_if(vertices.begin(), vertices.end(), [&](const DrawnVertex& vertex) {
				 return sameTint(vertex.color, color);
			 }));
		};
		for (const Preset& preset : presets) {
			for (std::size_t level = 0; level < config.walls.detailLevels.size(); ++level) {
				const float density = config.walls.detailLevels[level];
				// A held strip's inset is rounded to the millimetre on each side.
				const float tolerance = 0.0011F * density + 0.001F;
				SCOPED_TRACE(std::string(preset.thickness) + " at " + std::to_string(density));
				pixelsPerMeter = density;
				world = construction::ConstructionWorld();
				wall({0, 0}, {0, 4000}, preset.thickness);
				const worldview::WallView northSouth = view();
				ASSERT_TRUE(northSouth.error.empty()) << northSouth.error;
				world = construction::ConstructionWorld();
				wall({0, 0}, {4000, 0}, preset.thickness);
				const worldview::WallView eastWest = view();
				ASSERT_TRUE(eastWest.error.empty()) << eastWest.error;

				if (preset.stripPixels[level] == 0.0F) {
					for (const worldview::WallView* wallView : {&northSouth, &eastWest}) {
						EXPECT_EQ(drawnIn(*wallView, line), wallView->vertexCount);
					}
					// Its two ramps reach half a pixel past each side.
					const Box reach = reachOf(northSouth, line);
					ASSERT_FALSE(reach.empty());
					EXPECT_NEAR((reach.maxX - reach.minX) * density, preset.capOrLinePixels[level] + 1.0F, tolerance);
					continue;
				}
				const Box strip = boxOf(northSouth, eastColor);
				ASSERT_FALSE(strip.empty());
				EXPECT_NEAR((strip.maxX - strip.minX) * density, preset.stripPixels[level], tolerance);
				const Box cap = boxOf(northSouth, wallColor);
				ASSERT_FALSE(cap.empty());
				EXPECT_NEAR((cap.maxX - cap.minX) * density, preset.capOrLinePixels[level], tolerance);
				EXPECT_FALSE(boxOf(eastWest, southColor).empty());
				for (const worldview::WallView* wallView : {&northSouth, &eastWest}) {
					EXPECT_GT(drawnIn(*wallView, highlightColor), 0U);
					EXPECT_EQ(drawnIn(*wallView, line), 0U);
				}
			}
		}
	}

	// In one graph each wall takes its own form. At 16 px a metre a Light wall (2.4 px) is a line and a Heavy wall
	// (4.8 px) a prism: end to end from west to east, the line runs from its free end to the point they meet at, and the
	// Heavy wall stands from there, its cap narrower than its footprint by a taper each side. A built door on the line
	// is a break in it, filled in the door's colour at the line's width. A window not built draws nothing, and the line
	// runs through it.
	TEST_F(WallViewTest, LineBesideAPrismAndUnderADoor) {
		pixelsPerMeter = 16.0F;
		const SegmentId light = wall({0, 0}, {4000, 0}, "Light");
		wall({4000, 0}, {6000, 0}, "Heavy");
		const construction::OpeningId door = world.addOpening(light, 0.25F, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_TRUE(world.setOpeningState(door, FoundationState::Built));
		ASSERT_NE(world.addOpening(light, 0.75F, "Window", "Wood", "Regular"), construction::kInvalidOpening);
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;

		// The line, its width and a feather across, either side of the 0.9 m door centred a metre along.
		const cedar::Color line = lineColor();
		const float		   halfAcross = (0.15F + 1.0F / 16.0F) * 0.5F;
		const Box		   lineReach = reachOf(wallView, line);
		ASSERT_FALSE(lineReach.empty());
		EXPECT_NEAR(lineReach.minX, 0.0F, 0.0005F);
		EXPECT_NEAR(lineReach.maxX, 4.0F, 0.0005F);
		EXPECT_NEAR(lineReach.minY, -0.2F - halfAcross, 0.0005F);
		EXPECT_NEAR(lineReach.maxY, -0.2F + halfAcross, 0.0005F);
		EXPECT_TRUE(reachOf(wallView, line, 0.56F, 1.44F).empty());
		EXPECT_EQ(piecesIn(wallView, line), 2U) << "one each side of the door, the second through the window";
		const Box doorReach = reachOf(wallView, openingColor);
		ASSERT_FALSE(doorReach.empty());
		EXPECT_NEAR(doorReach.minX, 0.55F, 0.0005F);
		EXPECT_NEAR(doorReach.maxX, 1.45F, 0.0005F);
		EXPECT_NEAR(doorReach.minY, lineReach.minY, 0.0005F);
		EXPECT_NEAR(doorReach.maxY, lineReach.maxY, 0.0005F);
		// The door open, its band is gone and the line is as it was.
		const worldview::WallView open = drawnWith(wallView, {door});
		EXPECT_TRUE(reachOf(open, openingColor).empty());
		EXPECT_EQ(piecesIn(open, line), 2U);
		EXPECT_EQ(drawnOver(open, origin, {1.0, -0.2}), 0U);
		// Nothing else is drawn along the line: no ghost of the window, no stroke.
		for (const DrawnVertex& vertex : verticesOf(wallView, origin)) {
			if (vertex.x < 3.9F) {
				EXPECT_TRUE(sameTint(vertex.color, line) || sameTint(vertex.color, openingColor)) << vertex.x << ", " << vertex.y;
			}
		}

		// The Heavy wall's cap starts where the line ends, square, and at its free end is 0.3 m less a 0.06 m taper each
		// side.
		const Box heavyCap = boxOf(wallView, wallColor);
		ASSERT_FALSE(heavyCap.empty());
		EXPECT_NEAR(heavyCap.minX, 4.0F, 0.0005F);
		EXPECT_NEAR(heavyCap.maxX, 6.0F, 0.0005F);
		EXPECT_NEAR(heavyCap.maxY - heavyCap.minY, 0.3F - 2.0F * 0.06F, 0.0005F);
	}

	// Section 5.1's owner of a junction, at 16 px a metre, where a Light wall is a line and a Heavy wall stands.
	// - A corner of one standing wall and a line is the line's. The line runs on across the Heavy wall's end to its far
	//   edge and the Heavy wall stands from the line's near edge, so none of it shows past the line.
	// - A tee of two standing walls with a line for its stem is theirs: their cap runs through it in one piece, and the
	//   line stops at their near edge.
	// - A corner of two lines alone is one stroke, mitred at the point.
	// - Two standing walls keep it whatever a line's height there: with the two Heavy walls of a corner half raised and
	//   the line that ends on it at full height, the corner is still their cap's, in one piece to its outer edges, and
	//   the line stops at their edge. The walls paint lowest first and a height's lines after its standing walls,
	//   and a depth strip keeps that order (section 8.2): the stem of a tee is in the strip of the band it meets the
	//   run in, where a full-height stem is drawn after the half-raised run's cap, and a half-raised stem beside a
	//   full-height run before it. A line that runs on east of a corner is in a band of its own and shares no strip
	//   with the corner's cap, which it does not overlap: every strip that draws the line comes before every strip
	//   that draws the cap and is anchored north of it, whichever of the two is taller.
	TEST_F(WallViewTest, JunctionGoesToTheLineOrTheStandingWalls) {
		pixelsPerMeter = 16.0F;
		const cedar::Color line = lineColor();
		const float		   halfAcross = (0.15F + 1.0F / 16.0F) * 0.5F;

		wall({0, 0}, {3000, 0}, "Heavy");
		wall({0, 0}, {0, 2500}, "Light");
		const worldview::WallView corner = view();
		ASSERT_TRUE(corner.error.empty()) << corner.error;
		const Box cornerLine = reachOf(corner, line);
		ASSERT_FALSE(cornerLine.empty());
		EXPECT_NEAR(cornerLine.minX, -halfAcross, 0.0005F);
		EXPECT_NEAR(cornerLine.maxX, halfAcross, 0.0005F);
		EXPECT_NEAR(cornerLine.minY, -0.15F - 0.2F, 0.0005F);
		EXPECT_NEAR(cornerLine.maxY, 2.5F - 0.2F, 0.0005F);
		EXPECT_NEAR(boxOf(corner, wallColor).minX, 0.075F, 0.0005F);

		world = construction::ConstructionWorld();
		wall({-3000, 0}, {0, 0}, "Heavy");
		wall({0, 0}, {3000, 0}, "Heavy");
		wall({0, 0}, {0, 2500}, "Light");
		const worldview::WallView tee = view();
		ASSERT_TRUE(tee.error.empty()) << tee.error;
		const Box stem = reachOf(tee, line);
		ASSERT_FALSE(stem.empty());
		EXPECT_NEAR(stem.minY, 0.15F - 0.2F, 0.0005F);
		EXPECT_NEAR(stem.maxY, 2.5F - 0.2F, 0.0005F);
		const Box run = boxOf(tee, wallColor);
		EXPECT_NEAR(run.minX, -3.0F, 0.0005F);
		EXPECT_NEAR(run.maxX, 3.0F, 0.0005F);
		EXPECT_EQ(piecesIn(tee, wallColor), 1U);

		world = construction::ConstructionWorld();
		wall({0, 0}, {3000, 0}, "Light");
		wall({0, 0}, {0, 2500}, "Light");
		const worldview::WallView lines = view();
		ASSERT_TRUE(lines.error.empty()) << lines.error;
		EXPECT_EQ(lines.vertexCount, static_cast<std::uint32_t>(verticesOf(lines, origin).size()));
		// One stroke: the whole part's outer corner is the mitre of its two edges, half the width less a feather from
		// each centreline, and the ramp's as far as half the width and a feather.
		EXPECT_EQ(piecesIn(lines, line), 1U);
		const Box both = boxOf(lines, line);
		ASSERT_FALSE(both.empty());
		EXPECT_NEAR(both.minX, -(0.15F - 1.0F / 16.0F) * 0.5F, 0.0005F);
		EXPECT_NEAR(both.minY, -(0.15F - 1.0F / 16.0F) * 0.5F - 0.2F, 0.0005F);
		EXPECT_NEAR(both.maxX, 3.0F, 0.0005F);
		EXPECT_NEAR(both.maxY, 2.5F - 0.2F, 0.0005F);
		const Box bothReach = reachOf(lines, line);
		EXPECT_NEAR(bothReach.minX, -halfAcross, 0.0005F);
		EXPECT_NEAR(bothReach.minY, -halfAcross - 0.2F, 0.0005F);

		// In how many of the view's strips both colours are drawn, and in how many of those everything in `later`
		// follows everything in `earlier`.
		struct Shared {
			std::size_t strips = 0;
			std::size_t inOrder = 0;
		};
		const auto drawnInOrder = [&](const worldview::WallView& wallView, const cedar::Color& earlier, const cedar::Color& later) {
			Shared shared;
			for (const worldview::WallViewStrip& strip : wallView.strips) {
				if (strip.range.indexCount == 0) {
					continue; // a strip that draws nothing may name a chunk the view never made
				}
				const cedar::TessellatedMesh& mesh = wallView.chunks[strip.chunk].mesh;
				std::size_t					  lastEarlier = 0;
				std::size_t					  firstLater = std::numeric_limits<std::size_t>::max();
				bool						  hasEarlier = false;
				for (std::size_t corner = strip.range.firstIndex; corner < strip.range.firstIndex + strip.range.indexCount; ++corner) {
					const cedar::Color& drawn = mesh.colors[mesh.indices[corner]];
					if (sameTint(drawn, earlier)) {
						hasEarlier = true;
						lastEarlier = corner;
					} else if (sameTint(drawn, later)) {
						firstLater = std::min(firstLater, corner);
					}
				}
				if (hasEarlier && firstLater != std::numeric_limits<std::size_t>::max()) {
					++shared.strips;
					shared.inOrder += firstLater > lastEarlier ? 1 : 0;
				}
			}
			return shared;
		};
		// Whether every strip that draws `earlier` comes before every strip that draws `later` in the view's strips,
		// which are in the stream's order, and is anchored north of it.
		const auto stripsInOrder = [&](const worldview::WallView& wallView, const cedar::Color& earlier, const cedar::Color& later) {
			std::size_t lastEarlier = wallView.strips.size();
			std::size_t firstLater = wallView.strips.size();
			for (std::size_t index = 0; index < wallView.strips.size(); ++index) {
				const worldview::WallViewStrip& strip = wallView.strips[index];
				if (strip.range.indexCount == 0) {
					continue;
				}
				const cedar::TessellatedMesh& mesh = wallView.chunks[strip.chunk].mesh;
				for (std::size_t corner = strip.range.firstIndex; corner < strip.range.firstIndex + strip.range.indexCount; ++corner) {
					const cedar::Color& drawn = mesh.colors[mesh.indices[corner]];
					if (sameTint(drawn, earlier)) {
						lastEarlier = index;
					} else if (sameTint(drawn, later) && firstLater == wallView.strips.size()) {
						firstLater = index;
					}
				}
			}
			return lastEarlier < firstLater && firstLater < wallView.strips.size() &&
				   wallView.strips[lastEarlier].range.anchorLocalY < wallView.strips[firstLater].range.anchorLocalY;
		};
		world = construction::ConstructionWorld();
		fullHeightSteps = 2;
		const SegmentId west = wall({-3000, 0}, {0, 0}, "Heavy");
		const SegmentId south = wall({0, 0}, {0, 3000}, "Heavy");
		const SegmentId east = wall({0, 0}, {3000, 0}, "Light");
		heightStepsOf = {{west, 1}, {south, 1}};
		const worldview::WallView lowCorner = view();
		ASSERT_TRUE(lowCorner.error.empty()) << lowCorner.error;
		EXPECT_EQ(piecesIn(lowCorner, wallColor), 1U);
		// The cap's east edge is the corner's own, 0.15 m out, where the line stops against it; its north edge is the
		// corner's less a half-raised wall's taper, 0.03 m, raised 0.1 m.
		const Box lowCap = boxOf(lowCorner, wallColor);
		EXPECT_NEAR(lowCap.maxX, 0.15F, 0.0005F);
		EXPECT_NEAR(lowCap.minY, -0.15F + 0.03F - 0.1F, 0.0005F);
		const Box tallLine = reachOf(lowCorner, line);
		ASSERT_FALSE(tallLine.empty());
		EXPECT_NEAR(tallLine.minX, 0.15F, 0.0005F);
		EXPECT_NEAR(tallLine.maxX, 3.0F, 0.0005F);
		EXPECT_NEAR((tallLine.minY + tallLine.maxY) * 0.5F, -0.2F, 0.0005F);
		EXPECT_EQ(drawnInOrder(lowCorner, wallColor, line).strips, 0U);
		EXPECT_TRUE(stripsInOrder(lowCorner, line, wallColor));

		heightStepsOf = {{east, 1}};
		const worldview::WallView lowLine = view();
		ASSERT_TRUE(lowLine.error.empty()) << lowLine.error;
		EXPECT_EQ(piecesIn(lowLine, wallColor), 1U);
		EXPECT_NEAR(reachOf(lowLine, line).minX, 0.15F, 0.0005F);
		EXPECT_TRUE(stripsInOrder(lowLine, line, wallColor));

		world = construction::ConstructionWorld();
		const SegmentId runWest = wall({-3000, 0}, {0, 0}, "Heavy");
		const SegmentId runEast = wall({0, 0}, {3000, 0}, "Heavy");
		const SegmentId stemSouth = wall({0, 0}, {0, 2500}, "Light");
		heightStepsOf = {{runWest, 1}, {runEast, 1}};
		const worldview::WallView lowRun = view();
		ASSERT_TRUE(lowRun.error.empty()) << lowRun.error;
		const Shared capThenLine = drawnInOrder(lowRun, wallColor, line);
		EXPECT_GT(capThenLine.strips, 0U);
		EXPECT_EQ(capThenLine.inOrder, capThenLine.strips);
		heightStepsOf = {{stemSouth, 1}};
		const worldview::WallView lowStem = view();
		ASSERT_TRUE(lowStem.error.empty()) << lowStem.error;
		const Shared lineThenCap = drawnInOrder(lowStem, line, wallColor);
		EXPECT_GT(lineThenCap.strips, 0U);
		EXPECT_EQ(lineThenCap.inOrder, lineThenCap.strips);

		// One standing wall taller than the line it meets has their corner: the line, half raised, starts at the Heavy
		// wall's south edge, 0.15 m from the point.
		world = construction::ConstructionWorld();
		wall({0, 0}, {3000, 0}, "Heavy");
		heightStepsOf = {{wall({0, 0}, {0, 2500}, "Light"), 1}};
		const worldview::WallView tallCorner = view();
		ASSERT_TRUE(tallCorner.error.empty()) << tallCorner.error;
		EXPECT_NEAR(reachOf(tallCorner, line).minY, 0.15F - 0.1F, 0.0005F);
		EXPECT_LT(boxOf(tallCorner, wallColor).minX, 0.0F);

		// Blueprint walls do not stand: a built line that ends on two of them has the junction, and runs on across it
		// by their half width, 0.15 m. The view draws nothing of the blueprints.
		world = construction::ConstructionWorld();
		heightStepsOf.clear();
		fullHeightSteps = 1;
		wall({-3000, 0}, {0, 0}, "Heavy", FoundationState::Blueprint);
		wall({0, 0}, {3000, 0}, "Heavy", FoundationState::Blueprint);
		wall({0, 0}, {0, 2500}, "Light");
		const worldview::WallView onBlueprints = view();
		ASSERT_TRUE(onBlueprints.error.empty()) << onBlueprints.error;
		EXPECT_NEAR(reachOf(onBlueprints, line).minY, -0.15F - 0.2F, 0.0005F);
		EXPECT_TRUE(boxOf(onBlueprints, wallColor).empty());
	}

	// Section 7.5's line ends, at 8 px a metre, where a Light wall is a line 0.15 m wide with a feather of 0.125 m.
	// - Three lines round a triangle with a corner of 30 degrees are one closed stroke. Its ramp's outer line, 0.1375 m
	//   from each centreline, reaches the mitre of that corner, 0.1375 / tan(15 degrees) past the point along the wall,
	//   where square ends run on by the sine would stop 0.0375 m past it.
	// - A ring of four lines with a built door in one is one open stroke from one side of the door round to the other,
	//   square at the door, with the door's band between.
	// - A corner sharper than the mitre limit allows (under 29 degrees; here 10) is not mitred: a stroke's corner
	//   vertices would be pulled in to the limit and its bands narrow all the way to them. Each line is cut square,
	//   run on by the sine.
	// - A Light line and a Standard one, 0.2 m wide, at a corner are two bands with square ends, each run on by the
	//   other's half width.
	// - Three lines at one point are three bands with square ends. Each of the two in line runs on by the stem's half
	//   width, 0.075 m, and the stem by theirs, to their far edge.
	TEST_F(WallViewTest, LinesMitreWhereTwoMeetAndRunOnWhereMoreDo) {
		pixelsPerMeter = 8.0F;
		const cedar::Color	   line = lineColor();
		static constexpr float kRampOffset = (0.15F + 0.125F) * 0.5F;

		wall({0, 0}, {3000, 0}, "Light");
		wall({3000, 0}, {3000, 1733}, "Light");
		wall({3000, 1733}, {0, 0}, "Light");
		const worldview::WallView triangle = view();
		ASSERT_TRUE(triangle.error.empty()) << triangle.error;
		for (const DrawnVertex& vertex : verticesOf(triangle, origin)) {
			EXPECT_TRUE(sameTint(vertex.color, line));
		}
		EXPECT_EQ(piecesIn(triangle, line), 1U);
		const float halfCorner = std::atan2(1733.0F, 3000.0F) * 0.5F;
		const Box	triangleReach = reachOf(triangle, line);
		EXPECT_NEAR(triangleReach.minX, -kRampOffset / std::tan(halfCorner), 0.001F);
		EXPECT_NEAR(triangleReach.minY, -kRampOffset - 0.2F, 0.0005F);
		EXPECT_NEAR(triangleReach.maxX, 3.0F + kRampOffset, 0.0005F);

		world = construction::ConstructionWorld();
		const SegmentId north = wall({0, 0}, {4000, 0}, "Light");
		wall({4000, 0}, {4000, 3000}, "Light");
		wall({4000, 3000}, {0, 3000}, "Light");
		wall({0, 3000}, {0, 0}, "Light");
		const construction::OpeningId door = world.addOpening(north, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_TRUE(world.setOpeningState(door, FoundationState::Built));
		const worldview::WallView room = view();
		ASSERT_TRUE(room.error.empty()) << room.error;
		EXPECT_EQ(piecesIn(room, line), 1U);
		EXPECT_TRUE(reachOf(room, line, 1.56F, 2.44F).empty());
		for (const float doorEdge : {1.55F, 2.45F}) {
			const Box end = reachOf(room, line, doorEdge - 0.01F, doorEdge + 0.01F);
			ASSERT_FALSE(end.empty());
			EXPECT_NEAR(end.minX, doorEdge, 0.0005F);
			EXPECT_NEAR(end.maxX, doorEdge, 0.0005F);
			EXPECT_NEAR(end.maxY - end.minY, 2.0F * kRampOffset, 0.0005F);
		}
		const Box doorBand = reachOf(room, openingColor);
		EXPECT_NEAR(doorBand.minX, 1.55F, 0.0005F);
		EXPECT_NEAR(doorBand.maxX, 2.45F, 0.0005F);

		world = construction::ConstructionWorld();
		wall({0, 0}, {4000, 0}, "Light");
		wall({0, 0}, {3939, 695}, "Light");
		const worldview::WallView sharp = view();
		ASSERT_TRUE(sharp.error.empty()) << sharp.error;
		EXPECT_EQ(piecesIn(sharp, line), 2U);
		const float sharpCorner = std::atan2(695.0F, 3939.0F);
		EXPECT_NEAR(
			reachOf(sharp, line).minX, -0.075F * std::sin(sharpCorner) * std::cos(sharpCorner) - kRampOffset * std::sin(sharpCorner), 0.001F
		);
		const Box sharpEnd = reachOf(sharp, line, 3.99F, 4.01F);
		EXPECT_NEAR(sharpEnd.maxY - sharpEnd.minY, 2.0F * kRampOffset, 0.0005F);

		world = construction::ConstructionWorld();
		wall({0, 0}, {3000, 0}, "Light");
		wall({0, 0}, {0, 2500});
		const worldview::WallView unlike = view();
		ASSERT_TRUE(unlike.error.empty()) << unlike.error;
		EXPECT_EQ(piecesIn(unlike, line), 2U);
		const Box lightEnd = reachOf(unlike, line, -0.11F, -0.09F);
		ASSERT_FALSE(lightEnd.empty());
		EXPECT_NEAR(lightEnd.minX, -0.1F, 0.0005F);
		EXPECT_NEAR(lightEnd.maxY - lightEnd.minY, 2.0F * kRampOffset, 0.0005F);
		EXPECT_NEAR(reachOf(unlike, line, 0.16F, 0.165F).minY, -0.075F - 0.2F, 0.0005F);

		world = construction::ConstructionWorld();
		wall({-3000, 0}, {0, 0}, "Light");
		wall({0, 0}, {3000, 0}, "Light");
		wall({0, 0}, {0, 2500}, "Light");
		const worldview::WallView tee = view();
		ASSERT_TRUE(tee.error.empty()) << tee.error;
		for (const DrawnVertex& vertex : verticesOf(tee, origin)) {
			EXPECT_TRUE(sameTint(vertex.color, line));
		}
		// The stem's ramp lines are 0.1375 m either side of x 0; the two in line end 0.075 m either side of it.
		const Box stem = reachOf(tee, line, 0.13F, 0.14F);
		ASSERT_FALSE(stem.empty());
		EXPECT_NEAR(stem.minY, -0.075F - 0.2F, 0.0005F);
		EXPECT_NEAR(stem.maxY, 2.5F - 0.2F, 0.0005F);
		// The stem is cut into its depth strip on the same line, x 0.075 (section 8.2), and has vertices of its own
		// there down its length, so the east line's end is read by its two corners.
		const Box westEnd = reachOf(tee, line, 0.07F, 0.08F);
		ASSERT_FALSE(westEnd.empty());
		EXPECT_NEAR(westEnd.minY, -kRampOffset - 0.2F, 0.0005F);
		const std::vector<DrawnVertex> teeVertices = verticesOf(tee, origin);
		EXPECT_TRUE(std::any_of(teeVertices.begin(), teeVertices.end(), [&](const DrawnVertex& vertex) {
			return sameTint(vertex.color, line) && std::abs(vertex.x - 0.075F) < 0.0005F && std::abs(vertex.y - (kRampOffset - 0.2F)) < 0.0005F;
		}));
		EXPECT_FALSE(reachOf(tee, line, -0.08F, -0.07F).empty());
	}

	// Section 7.5: at a level under partOutline heldFromPixelsPerMeter a standing wall's strokes are at most strokeWallFraction
	// of the wall's width, the hold at a pixel given up, and a stroke narrower than its feather is as much fainter. A
	// Standard wall at 16 px a metre: its silhouette, 0.03 m held at a pixel (0.0625 m) where the limit does not apply,
	// is 0.11 of 0.2 m, 0.022 m. Round the south face's base edge, 0.1 m south of the centreline, it reaches half that
	// and half a feather, and it peaks at 0.022 / 0.0625 of its coverage; the top stroke, drawn at 0.8, peaks at that
	// share of it. At the limit's own level the hold stands. In a region the thinnest standing wall sets the width for
	// them all: a Heavy wall joined to that Standard one draws the same 0.022 m, and one joined to a Light wall, a line
	// at this level, its own 0.033 m.
	TEST_F(WallViewTest, StrokesThinWithTheWallUnderTheLimitLevel) {
		const cedar::Color strokeColor{0.0F, 1.0F, 0.0F, 1.0F};
		const cedar::Color topColor{1.0F, 0.0F, 1.0F, 0.8F};
		config.outlineColor = strokeColor;
		config.outlineTopColor = topColor;
		pixelsPerMeter = 16.0F;
		static constexpr float kFeather = 1.0F / 16.0F;
		const auto			   peakOf = [&](const worldview::WallView& wallView, const cedar::Color& color) {
			float peak = 0.0F;
			for (const DrawnVertex& vertex : verticesOf(wallView, origin)) {
				if (sameTint(vertex.color, color)) {
					peak = std::max(peak, vertex.color.a);
				}
			}
			return peak;
		};

		wall({0, 0}, {4000, 0});
		const worldview::WallView thinned = view();
		ASSERT_TRUE(thinned.error.empty()) << thinned.error;
		EXPECT_NEAR(reachOf(thinned, strokeColor).maxY, 0.1F + (0.022F + kFeather) * 0.5F, 0.0005F);
		EXPECT_NEAR(peakOf(thinned, strokeColor), 0.022F / kFeather, 0.001F);
		EXPECT_NEAR(peakOf(thinned, topColor), topColor.a * 0.022F / kFeather, 0.001F);

		config.outlineHeldFromPixelsPerMeter = 16.0F;
		const worldview::WallView held = view();
		EXPECT_NEAR(reachOf(held, strokeColor).maxY, 0.1F + kFeather, 0.0005F);
		EXPECT_NEAR(peakOf(held, strokeColor), 1.0F, 0.001F);
		config.outlineHeldFromPixelsPerMeter = 24.0F;

		// Past x 3.5 is the Heavy wall alone, its base edge 0.15 m south.
		world = construction::ConstructionWorld();
		wall({0, 0}, {3000, 0});
		wall({3000, 0}, {6000, 0}, "Heavy");
		EXPECT_NEAR(reachOf(view(), strokeColor, 3.5F).maxY, 0.15F + (0.022F + kFeather) * 0.5F, 0.0005F);
		world = construction::ConstructionWorld();
		wall({0, 0}, {3000, 0}, "Light");
		wall({3000, 0}, {6000, 0}, "Heavy");
		EXPECT_NEAR(reachOf(view(), strokeColor, 3.5F).maxY, 0.15F + (0.033F + kFeather) * 0.5F, 0.0005F);
	}

	// The light is at 315 degrees: of a lone east-west wall the north cap edge is lit and the south is not; of a
	// north-south wall the west is lit and the east is not. Each band's centre sits insetFraction of the cap's width in
	// from its lit edge.
	TEST_F(WallViewTest, HighlightOnLitEdgesOnly) {
		const cedar::Color highlightColor = worldview::lighten(wallColor, config.walls.highlightLighten);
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
		bool		westOnly = true;
		bool		anyAlongTheSide = false;
		const float capCentre = (sideCap.minX + sideCap.maxX) * 0.5F;
		Box			alongTheSide;
		Box			acrossTheEnd;
		for (const DrawnVertex& vertex : verticesOf(northSouth, origin)) {
			if (!sameColor(vertex.color, highlightColor)) {
				continue;
			}
			if (vertex.y > 1.0F) {
				anyAlongTheSide = true;
				westOnly = westOnly && vertex.x < capCentre;
				alongTheSide.minX = std::min(alongTheSide.minX, vertex.x);
				alongTheSide.maxX = std::max(alongTheSide.maxX, vertex.x);
			} else if (vertex.x > capCentre) {
				acrossTheEnd.minY = std::min(acrossTheEnd.minY, vertex.y);
				acrossTheEnd.maxY = std::max(acrossTheEnd.maxY, vertex.y);
			}
		}
		EXPECT_FALSE(westBand.empty());
		EXPECT_TRUE(anyAlongTheSide);
		EXPECT_TRUE(westOnly);
		// The north end is free, square, and lit: its band crosses the cap, as far in from the end as the west band
		// lies in from the side.
		EXPECT_NEAR(acrossTheEnd.minY - sideCap.minY, alongTheSide.minX - sideCap.minX, 0.002F);
		EXPECT_NEAR(acrossTheEnd.maxY - sideCap.minY, alongTheSide.maxX - sideCap.minX, 0.002F);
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

	// An unbuilt door on a built wall is lines over the wall drawn whole (section 7.8): nothing of it is filled, and the
	// cap under it is one piece. Where its notch does not draw, the outline of its whole width on the cap; where it
	// does, the notch's edges, leaning back as the jambs will. At both, the outline of its elevation on the south face.
	TEST_F(WallViewTest, BlueprintOpeningIsItsOutline) {
		config.walls.notchMinimumPixels = 2.0F;
		const SegmentId segment = wall({0, 0}, {4000, 0});
		ASSERT_NE(world.addOpening(segment, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
		const auto capIsWhole = [&](const worldview::WallView& wallView) {
			std::size_t capVertices = 0;
			for (const DrawnVertex& vertex : verticesOf(wallView, origin)) {
				capVertices += sameColor(vertex.color, wallColor) ? 1 : 0;
			}
			return capVertices <= 8U;
		};

		// At 24 px a metre the 0.06 m notch is under two pixels. The cap runs from -0.26 to -0.14 on the screen
		// (FaceWidths) and the south face from there down to the ground at 0.1.
		const worldview::WallView far = view();
		ASSERT_TRUE(far.error.empty()) << far.error;
		EXPECT_TRUE(reachOf(far, openingColor).empty());
		EXPECT_TRUE(capIsWhole(far));
		// A line a pixel wide reaches half of it and half a pixel of feather from its centre.
		const float farReach = 1.0F / pixelsPerMeter;
		const Box	farLines = reachOf(far, blueprintLineColor);
		ASSERT_FALSE(farLines.empty());
		EXPECT_NEAR(farLines.minX, 1.55F - farReach, 0.002F);
		EXPECT_NEAR(farLines.maxX, 2.45F + farReach, 0.002F);
		EXPECT_NEAR(farLines.minY, -0.26F - farReach, 0.002F);
		EXPECT_NEAR(farLines.maxY, 0.1F + farReach, 0.002F);
		// The cap's outline crosses the cap at the door's two ends.
		EXPECT_FALSE(reachOf(far, blueprintLineColor, 1.54F, 1.56F).empty());

		pixelsPerMeter = 48.0F;
		const worldview::WallView near = view();
		ASSERT_TRUE(near.error.empty()) << near.error;
		EXPECT_TRUE(reachOf(near, openingColor).empty());
		EXPECT_TRUE(capIsWhole(near));
		const float nearHalf = 1.0F / pixelsPerMeter;
		const Box	nearLines = reachOf(near, blueprintLineColor);
		// The notch's edges reach 0.04 m past the clear width at each end, under the leaning jambs.
		EXPECT_NEAR(nearLines.minX, 1.51F - nearHalf, 0.002F);
		EXPECT_NEAR(nearLines.maxX, 2.49F + nearHalf, 0.002F);
		// They step in from the cap's edges to the leaf, 0.02 m, and nothing of them crosses the leaf's own top
		// between: the lines there are the notch's two backs, at -0.24 and -0.16.
		for (const DrawnVertex& vertex : verticesOf(near, origin)) {
			if (sameTint(vertex.color, blueprintLineColor) && vertex.x > 1.6F && vertex.x < 2.4F && vertex.y < -0.15F) {
				EXPECT_TRUE(std::abs(vertex.y + 0.24F) <= nearHalf + 0.001F || std::abs(vertex.y + 0.16F) <= nearHalf + 0.001F) << vertex.y;
			}
		}
		// The elevation's outline runs down the south face to the ground.
		EXPECT_NEAR(nearLines.maxY, 0.1F + nearHalf, 0.002F);
	}

	// Section 7.5: an opening's notch draws from the level where it is notchMinimumPixels deep.
	TEST_F(WallViewTest, NotchByLevel) {
		const float		   southTone = assets::faceTone({0.0F, 1.0F}, config);
		const cedar::Color leafFace{openingColor.r * southTone, openingColor.g * southTone, openingColor.b * southTone, 1.0F};
		const auto		   count = [&](const worldview::WallView& wallView, const cedar::Color& color, float x, float y) {
			std::size_t found = 0;
			for (const DrawnVertex& vertex : verticesOf(wallView, origin)) {
				found += sameColor(vertex.color, color) && std::abs(vertex.x - x) < 0.0015F && std::abs(vertex.y - y) < 0.0015F ? 1 : 0;
			}
			return found;
		};
		const auto builtOpening = [&](const char* type, const char* thickness, const char* wallThickness) {
			world = construction::ConstructionWorld();
			const SegmentId				  segment = wall({0, 0}, {4000, 0}, wallThickness);
			const construction::OpeningId opening = world.addOpening(segment, 0.5F, type, "Wood", thickness);
			EXPECT_NE(opening, construction::kInvalidOpening);
			EXPECT_TRUE(world.setOpeningState(opening, FoundationState::Built));
		};

		// A Regular door in a Standard wall: 0.06 m deep, 1.4 px at 24 px a metre and 2.9 px at 48, either side of a
		// two pixel threshold.
		config.walls.notchMinimumPixels = 2.0F;
		builtOpening("Door", "Regular", "Standard");
		const worldview::WallView far = view();
		ASSERT_TRUE(far.error.empty()) << far.error;
		// No notch: the cap runs whole to its north edge at -0.26, the door's plan drawing lies across it, and its
		// elevation is flush on the south face from the ground up to the cap.
		EXPECT_EQ(capFillsOver(far, origin, 2.0, wallColor), 6U);
		EXPECT_TRUE(boxOf(far, leafFace).empty());
		const Box flush = reachOf(far, leafFace);
		ASSERT_FALSE(flush.empty());
		EXPECT_NEAR(flush.minX, 1.55F, 0.002F);
		EXPECT_NEAR(flush.maxX, 2.45F, 0.002F);
		EXPECT_NEAR(flush.maxY, 0.1F, 0.002F);
		EXPECT_NEAR(flush.minY, -0.14F, 0.002F);
		const Box across = reachOf(far, openingColor);
		EXPECT_LE(across.minY, -0.26F + 0.002F);
		EXPECT_GE(across.maxY, -0.14F - 0.002F);

		pixelsPerMeter = 48.0F;
		const worldview::WallView near = view();
		ASSERT_TRUE(near.error.empty()) << near.error;
		EXPECT_TRUE(near.warning.empty()) << near.warning;
		EXPECT_EQ(capFillsOver(near, origin, 2.0, wallColor), 0U);
		// The cap steps in 0.02 m on both sides, from its edges at -0.26 and -0.14 to the leaf at -0.24 and -0.16,
		// 0.04 m past the clear width at each end where the jambs lean back.
		for (const float x : {1.51F, 2.49F}) {
			for (const float y : {-0.26F, -0.24F, -0.16F, -0.14F}) {
				EXPECT_GE(count(near, wallColor, x, y), 1U) << x << ", " << y;
			}
		}
		// The leaf's own face stands straight at the notch's back, from the ground 0.06 m in from the wall's base
		// up to the cap.
		const Box leaf = boxOf(near, leafFace);
		ASSERT_FALSE(leaf.empty());
		EXPECT_NEAR(leaf.maxY, 0.04F, 0.0015F);
		EXPECT_NEAR(leaf.minY, -0.16F, 0.0015F);
		EXPECT_NEAR(leaf.minX, 1.51F, 0.0015F);
		EXPECT_NEAR(leaf.maxX, 2.49F, 0.0015F);
		// Its top is its plan drawing at its own thickness, on the cap between the two notches.
		const Box top = boxOf(near, {openingColor.r, openingColor.g, openingColor.b, assets::ConstructionRegistry::Get().rendering().opening.fillAlpha});
		ASSERT_FALSE(top.empty());
		EXPECT_NEAR(top.minY, -0.24F, 0.0015F);
		EXPECT_NEAR(top.maxY, -0.16F, 0.0015F);
		// A jamb stands at each end of the notch toward the viewer: the west one looks east.
		const Box westJamb = boxOf(near, faceColor(1.0F, 0.0F));
		ASSERT_FALSE(westJamb.empty());
		EXPECT_NEAR(westJamb.minX, 1.51F, 0.0015F);
		EXPECT_NEAR(westJamb.maxX, 1.55F, 0.0015F);
		EXPECT_NEAR(westJamb.maxY, 0.1F, 0.0015F);
		// The door open, nothing of the leaf is drawn and the jamb runs from face to face, its north edge up to the cap's.
		const worldview::WallView nearOpen = drawnWith(near, {shape.notches.front().opening});
		EXPECT_TRUE(reachOf(nearOpen, leafFace).empty());
		EXPECT_TRUE(reachOf(nearOpen, openingColor).empty());
		const Box openJamb = boxOf(nearOpen, faceColor(1.0F, 0.0F));
		ASSERT_FALSE(openJamb.empty());
		EXPECT_NEAR(openJamb.minX, 1.51F, 0.0015F);
		EXPECT_NEAR(openJamb.maxX, 1.55F, 0.0015F);
		EXPECT_NEAR(openJamb.maxY, 0.1F, 0.0015F);
		EXPECT_NEAR(openJamb.minY, -0.26F, 0.0015F);

		// A window's notch runs from the cap down to its sill, 0.9 m of the wall's 2.5 m, and the wall's top shows
		// there: the glass from -0.16 down to 0.04 - 0.36 * 0.2, then the sill out to the face's own line at that
		// height, 0.0144 m in from the base, then the wall below.
		builtOpening("Window", "Regular", "Standard");
		const worldview::WallView window = view();
		ASSERT_TRUE(window.error.empty()) << window.error;
		const Box glass = boxOf(window, leafFace);
		ASSERT_FALSE(glass.empty());
		EXPECT_NEAR(glass.minY, -0.16F, 0.0015F);
		EXPECT_NEAR(glass.maxY, 0.04F - 0.072F, 0.0015F);
		// The sill's top is the wall's own colour, as its cap is. It widens by the jambs' lean at that height, 0.0144 m
		// at each end. The far side's sill is drawn too, behind the glass.
		for (const float x : {1.7F - 0.0144F, 2.3F + 0.0144F}) {
			EXPECT_GE(count(window, wallColor, x, 0.04F - 0.072F), 1U) << x;
			EXPECT_GE(count(window, wallColor, x, 0.1F - 0.0144F - 0.072F), 1U) << x;
		}
		const Box sills = boxOf(window, wallColor, 1.68F, 1.69F);
		EXPECT_NEAR(sills.minY, -0.1F + 0.0144F - 0.072F, 0.0015F);
		EXPECT_NEAR(sills.maxY, 0.1F - 0.0144F - 0.072F, 0.0015F);
		const Box below = boxOf(window, faceColor(0.0F, 1.0F), 1.68F, 2.32F);
		ASSERT_FALSE(below.empty());
		EXPECT_NEAR(below.maxY, 0.1F, 0.0015F);
		EXPECT_NEAR(below.minY, 0.1F - 0.0144F - 0.072F, 0.0015F);

		// A Thick opening in a Light wall is 0.015 m in from the base, 2.4 px at the 160 level, and wider than the
		// cap: the cap is cut at the jambs, 0.03 m back from the clear width, and the leaf's top stands 0.015 m proud
		// of it on each side.
		pixelsPerMeter = 160.0F;
		builtOpening("Door", "Thick", "Light");
		const worldview::WallView thick = view();
		ASSERT_TRUE(thick.error.empty()) << thick.error;
		EXPECT_TRUE(thick.warning.empty()) << thick.warning;
		EXPECT_TRUE(boxOf(thick, wallColor, 1.525F, 2.475F).empty());
		EXPECT_GE(count(thick, wallColor, 1.52F, -0.245F), 1U);
		EXPECT_GE(count(thick, wallColor, 2.48F, -0.155F), 1U);
		const Box proud = boxOf(thick, openingColor);
		ASSERT_FALSE(proud.empty());
		EXPECT_NEAR(proud.minY, -0.26F, 0.0015F);
		EXPECT_NEAR(proud.maxY, -0.14F, 0.0015F);

		// At full height a door's notch stops at its head, 2.0 m of 2.5 m: a recess in the face under a whole cap,
		// the leaf set back in it from the ground to the head.
		pixelsPerMeter = 48.0F;
		look = worldview::WallLook::FullHeight;
		builtOpening("Door", "Regular", "Standard");
		const worldview::WallView full = view();
		ASSERT_TRUE(full.error.empty()) << full.error;
		const float fullLift = worldview::wallLiftFor(look, config) * assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		EXPECT_TRUE(boxOf(full, wallColor, 1.0F, 3.0F).empty());
		EXPECT_TRUE(reachOf(full, openingColor).empty());
		const Box recess = boxOf(full, leafFace);
		ASSERT_FALSE(recess.empty());
		EXPECT_NEAR(recess.maxY, 0.04F, 0.0015F);
		EXPECT_NEAR(recess.minY, 0.04F - 0.8F * fullLift, 0.0015F);
		// The face over the head runs on above it, up to the cap.
		const Box lintel = boxOf(full, faceColor(0.0F, 1.0F), 1.6F, 2.4F);
		EXPECT_TRUE(lintel.empty());
		EXPECT_GE(count(full, faceColor(0.0F, 1.0F), 1.55F - 0.04F * 0.8F, 0.1F - 0.04F * 0.8F - 0.8F * fullLift), 1U);
		EXPECT_GE(count(full, faceColor(0.0F, 1.0F), 1.51F, 0.06F - fullLift), 1U);
		// The door open, the wall over the head stands and the doorway under it is clear.
		const worldview::WallView fullOpen = drawnWith(full, {shape.notches.front().opening});
		const auto				  onTheFace = [&](double heightFraction) {
			 return glm::dvec2{2.0, 0.1 - (0.04 + static_cast<double>(fullLift)) * heightFraction};
		};
		EXPECT_TRUE(reachOf(fullOpen, leafFace).empty());
		EXPECT_EQ(drawnOver(fullOpen, origin, onTheFace(0.4)), 0U);
		EXPECT_TRUE(fillsAt(fullOpen, origin, onTheFace(0.9), faceColor(0.0F, 1.0F)));
		// Off the cap's middle, where its two triangles' shared side runs.
		for (const double across : {-0.03, 0.03}) {
			EXPECT_TRUE(fillsAt(fullOpen, origin, {2.0, across - static_cast<double>(fullLift)}, wallColor)) << across;
		}
	}

	// The rule is the notch's depth in pixels under notchMinimumPixels: a notch exactly that deep draws.
	TEST_F(WallViewTest, NotchExactlyAtTheThresholdDraws) {
		const float		   southTone = assets::faceTone({0.0F, 1.0F}, config);
		const cedar::Color leafFace{openingColor.r * southTone, openingColor.g * southTone, openingColor.b * southTone, 1.0F};
		const SegmentId				  segment = wall({0, 0}, {4000, 0});
		const construction::OpeningId opening = world.addOpening(segment, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(opening, construction::kInvalidOpening);
		ASSERT_TRUE(world.setOpeningState(opening, FoundationState::Built));

		// A Regular door in a Standard wall is 0.06 m deep: 1.5 px at 25 px a metre, in numbers a float holds exactly.
		pixelsPerMeter = 25.0F;
		config.walls.notchMinimumPixels = 1.5F;
		const worldview::WallView atTheThreshold = view();
		ASSERT_TRUE(atTheThreshold.error.empty()) << atTheThreshold.error;
		EXPECT_TRUE(atTheThreshold.warning.empty()) << atTheThreshold.warning;
		const Box leaf = boxOf(atTheThreshold, leafFace);
		ASSERT_FALSE(leaf.empty());
		EXPECT_NEAR(leaf.minY, -0.16F, 0.0015F);
		EXPECT_EQ(capFillsOver(atTheThreshold, origin, 2.0, wallColor), 0U);

		// The least amount over it, and the door is flat on an uncut wall.
		config.walls.notchMinimumPixels = std::nextafter(1.5F, 2.0F);
		const worldview::WallView under = view();
		ASSERT_TRUE(under.error.empty()) << under.error;
		EXPECT_TRUE(boxOf(under, leafFace).empty());
		EXPECT_EQ(capFillsOver(under, origin, 2.0, wallColor), 6U);
		EXPECT_FALSE(reachOf(under, leafFace).empty());
	}

	// Two openings of one wall at one level, one deep enough to notch and one not: each draws whole in its own form.
	TEST_F(WallViewTest, EachOpeningOfAWallTakesItsOwnForm) {
		const float		   southTone = assets::faceTone({0.0F, 1.0F}, config);
		const cedar::Color leafFace{openingColor.r * southTone, openingColor.g * southTone, openingColor.b * southTone, 1.0F};
		const cedar::Color leafTop{openingColor.r, openingColor.g, openingColor.b, assets::ConstructionRegistry::Get().rendering().opening.fillAlpha};
		// In a Standard wall at 24 px a metre a Regular door is 0.06 m deep, 1.44 px, and a Thick one 0.04 m, 0.96 px.
		config.walls.notchMinimumPixels = 1.0F;
		const SegmentId				  segment = wall({0, 0}, {6000, 0});
		const construction::OpeningId regular = world.addOpening(segment, 0.25F, "Door", "Wood", "Regular");
		const construction::OpeningId thick = world.addOpening(segment, 0.75F, "Door", "Wood", "Thick");
		ASSERT_NE(regular, construction::kInvalidOpening);
		ASSERT_NE(thick, construction::kInvalidOpening);
		ASSERT_TRUE(world.setOpeningState(regular, FoundationState::Built));
		ASSERT_TRUE(world.setOpeningState(thick, FoundationState::Built));
		const worldview::WallView mixed = view();
		ASSERT_TRUE(mixed.error.empty()) << mixed.error;
		EXPECT_TRUE(mixed.warning.empty()) << mixed.warning;

		// The Regular door, 1.05 to 1.95 m: its leaf stands at the notch's back between the jambs' cap ends, and its
		// top is at its own thickness.
		const Box leaf = boxOf(mixed, leafFace, 1.0F, 2.0F);
		ASSERT_FALSE(leaf.empty());
		EXPECT_NEAR(leaf.minX, 1.01F, 0.003F);
		EXPECT_NEAR(leaf.maxX, 1.99F, 0.003F);
		EXPECT_NEAR(leaf.minY, -0.16F, 0.0015F);
		EXPECT_NEAR(leaf.maxY, 0.04F, 0.0015F);
		const Box top = boxOf(mixed, leafTop, 1.0F, 2.0F);
		ASSERT_FALSE(top.empty());
		EXPECT_NEAR(top.minY, -0.24F, 0.0015F);
		EXPECT_NEAR(top.maxY, -0.16F, 0.0015F);

		// The Thick door, 4.05 to 4.95 m: the cap and the face run on uncut, its elevation lies on the face from the
		// ground to the cap, and its plan drawing crosses the cap's drawn width.
		EXPECT_TRUE(boxOf(mixed, leafFace, 4.0F, 5.0F).empty());
		EXPECT_EQ(capFillsOver(mixed, origin, 4.5, wallColor), 6U);
		EXPECT_EQ(capFillsOver(mixed, origin, 1.5, wallColor), 0U);
		const Box flush = reachOf(mixed, leafFace, 4.0F, 5.0F);
		ASSERT_FALSE(flush.empty());
		EXPECT_NEAR(flush.minX, 4.05F, 0.002F);
		EXPECT_NEAR(flush.maxX, 4.95F, 0.002F);
		EXPECT_NEAR(flush.maxY, 0.1F, 0.002F);
		EXPECT_NEAR(flush.minY, -0.14F, 0.002F);
		const Box across = reachOf(mixed, openingColor, 4.0F, 5.0F);
		EXPECT_LE(across.minY, -0.26F + 0.002F);
		EXPECT_GE(across.maxY, -0.14F - 0.002F);

		// Each opens by itself: the other's leaf is drawn as it was.
		for (const auto& [opened, openFrom, shutFrom] : {std::tuple{regular, 1.0F, 4.0F}, std::tuple{thick, 4.0F, 1.0F}}) {
			const worldview::WallView open = drawnWith(mixed, {opened});
			EXPECT_TRUE(reachOf(open, openingColor, openFrom, openFrom + 1.0F).empty()) << openFrom;
			EXPECT_TRUE(reachOf(open, leafFace, openFrom, openFrom + 1.0F).empty()) << openFrom;
			for (const cedar::Color& of : {openingColor, leafFace}) {
				const Box before = reachOf(mixed, of, shutFrom, shutFrom + 1.0F);
				const Box after = reachOf(open, of, shutFrom, shutFrom + 1.0F);
				EXPECT_EQ(before.minX, after.minX) << shutFrom;
				EXPECT_EQ(before.minY, after.minY) << shutFrom;
				EXPECT_EQ(before.maxX, after.maxX) << shutFrom;
				EXPECT_EQ(before.maxY, after.maxY) << shutFrom;
			}
		}
	}

	// Section 7.10: an open door's doorway is clear. Over the middle of it and as near each jamb as nothing of the jamb
	// or its strokes reaches (across the wall's thickness a turned wall's jamb is seen beside its own foot), on the wall's near face from the ground to the
	// head, nothing at all is drawn, and in the short-wall view, where the doorway cuts the cap, nothing on its far face
	// either; a shut one is covered there. In every wall thickness, square to the screen and turned 20 degrees each way,
	// at levels that notch the wall (160, 48), draw the door flat on it (16), and draw the wall as a line (8).
	TEST_F(WallViewTest, AnOpenDoorsDoorwayIsClear) {
		const double wallHeight = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		const auto	 thicknessOf = [](const std::string& preset) { return preset == "Light" ? 0.15 : preset == "Standard" ? 0.2 : 0.3; };
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = wallLook;
			const bool	 full = wallLook == worldview::WallLook::FullHeight;
			const double lift = wallHeight * static_cast<double>(worldview::wallLiftFor(look, config));
			for (const std::string preset : {"Light", "Standard", "Heavy"}) {
				for (const double degrees : {0.0, 20.0, 340.0}) {
					world = construction::ConstructionWorld();
					const double				  radians = degrees * std::numbers::pi / 180.0;
					const glm::dvec2			  along{std::cos(radians), std::sin(radians)};
					const SegmentId				  segment = wall({0, 0}, {std::llround(4000.0 * along.x), std::llround(4000.0 * along.y)}, preset);
					const construction::OpeningId door = world.addOpening(segment, 0.5F, "Door", "Wood", "Regular");
					ASSERT_NE(door, construction::kInvalidOpening);
					ASSERT_TRUE(world.setOpeningState(door, FoundationState::Built));
					for (const float density : {160.0F, 48.0F, 16.0F, 8.0F}) {
						pixelsPerMeter = density;
						SCOPED_TRACE(testing::Message() << preset << ", " << degrees << " degrees, " << density << " px a metre, " << (full ? "full" : "short"));
						const worldview::WallView shut = view();
						ASSERT_TRUE(shut.error.empty()) << shut.error;
						const worldview::WallView open = drawnWith(shut, {door});
						const double			  head = full ? static_cast<double>(shape.notches.front().headMm) * 0.001 / wallHeight : 1.0;
						const glm::dvec2		  toFace = glm::dvec2{-along.y, along.x} * (thicknessOf(preset) * 0.5);
						// A stroke's reach short of a corner, where no mitre carries it further.
						const double strokeReach = static_cast<double>(worldview::wallStrokeReachMeters(config, density) / assets::kFeatherMitreLimit);
						const double jambReach = thicknessOf(preset) * std::abs(along.y / along.x) + strokeReach + 0.02;
						ASSERT_LT(jambReach, 0.4);
						for (const double from : {jambReach - 0.45, 0.0, 0.45 - jambReach}) {
							std::size_t coveredShut = 0;
							for (const double up : {0.15, 0.5, 0.85}) {
								const glm::dvec2 lifted = along * (2.0 + from) - glm::dvec2{0.0, lift * head * up};
								coveredShut += drawnOver(shut, origin, lifted + toFace);
								EXPECT_EQ(drawnOver(open, origin, lifted + toFace), 0U) << from << " along, " << up;
								if (!full) {
									coveredShut += drawnOver(shut, origin, lifted - toFace);
									EXPECT_EQ(drawnOver(open, origin, lifted - toFace), 0U) << from << " along, " << up << ", far face";
								}
							}
							EXPECT_GT(coveredShut, 0U) << from << " along";
						}
						if (full) {
							// The wall over the head stands.
							EXPECT_GT(drawnOver(open, origin, along * 2.0 - glm::dvec2{0.0, lift * (1.0 + head) * 0.5} + toFace), 0U);
						}
					}
				}
			}
		}
	}

	// Section 7.10: beside an open door and over its head the wall's face is the colour it is while the door is shut. Two
	// walls of two colours in line share a face, drawn in the colour of one of them, so a door by the join in the other
	// stands in a face that is not its wall's colour. At levels that notch the wall (160, 48) and draw the door flat (16).
	TEST_F(WallViewTest, AnOpenDoorLeavesTheFaceBesideItItsColour) {
		const double	   wallHeight = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		const cedar::Color westColor{0.6F, 0.45F, 0.3F, 1.0F};
		const cedar::Color eastColor{0.3F, 0.5F, 0.6F, 1.0F};
		const SegmentId	   west = wall({0, 0}, {3000, 0});
		const SegmentId	   east = wall({3000, 0}, {6000, 0});
		segmentColor = {{west, westColor}, {east, eastColor}};
		struct Doored {
			construction::OpeningId id;
			double					middle;
			cedar::Color			another; // the other wall's
		};
		const std::array<Doored, 2> doors{
			Doored{world.addOpening(west, 2.3F / 3.0F, "Door", "Wood", "Regular"), 2.3, eastColor},
			Doored{world.addOpening(east, 0.7F / 3.0F, "Door", "Wood", "Regular"), 3.7, westColor},
		};
		for (const Doored& door : doors) {
			ASSERT_NE(door.id, construction::kInvalidOpening);
			ASSERT_TRUE(world.setOpeningState(door.id, FoundationState::Built));
		}
		const float southTone = assets::faceTone({0.0F, 1.0F}, config);
		const auto	onTheSouthFace = [&](const cedar::Color& color) { return cedar::Color{color.r * southTone, color.g * southTone, color.b * southTone, 1.0F}; };
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = wallLook;
			const bool	 full = wallLook == worldview::WallLook::FullHeight;
			const double lift = wallHeight * static_cast<double>(worldview::wallLiftFor(look, config));
			for (const float density : {160.0F, 48.0F, 16.0F}) {
				pixelsPerMeter = density;
				const worldview::WallView shut = view();
				ASSERT_TRUE(shut.error.empty()) << shut.error;
				std::size_t ofAnother = 0;
				for (const Doored& door : doors) {
					const worldview::WallView open = drawnWith(shut, {door.id});
					// On the face past each jamb's lean, and in the full-height view over the head.
					std::vector<std::pair<double, double>> points{{-0.48, 0.3}, {0.48, 0.3}};
					if (full) {
						points.emplace_back(0.01, 0.95);
					}
					for (const auto& [from, up] : points) {
						SCOPED_TRACE(testing::Message() << (full ? "full, " : "short, ") << density << " px a metre, " << door.middle << " m, " << from << ", " << up);
						const glm::dvec2 point{door.middle + from, 0.1 - 0.04 * up - lift * up};
						for (const cedar::Color& color : {westColor, eastColor}) {
							EXPECT_EQ(fillsAt(open, origin, point, onTheSouthFace(color)), fillsAt(shut, origin, point, onTheSouthFace(color)));
						}
						EXPECT_NE(fillsAt(shut, origin, point, onTheSouthFace(westColor)), fillsAt(shut, origin, point, onTheSouthFace(eastColor)));
						ofAnother += fillsAt(shut, origin, point, onTheSouthFace(door.another)) ? 1 : 0;
					}
				}
				EXPECT_GT(ofAnother, 0U) << density;
			}
		}
	}

	// Section 7.10: a door open alone costs up to 14 draws among shut ones on a square wall, each step of the drawing broken
	// off at the door and taken up past it, and up to 20 on one turned 20 degrees, whose doorway lies in several strips. All
	// 20 open at once are 15 draws on the square wall, where their pieces lie together, and up to 335 on the turned one.
	TEST_F(WallViewTest, AnOpenDoorIsAFewDraws) {
		pixelsPerMeter = 48.0F;
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = wallLook;
			for (const auto& [degrees, most, mostOfAll] : {std::tuple{0.0, std::size_t{16}, std::size_t{20}}, std::tuple{20.0, std::size_t{24}, std::size_t{360}}}) {
				for (const int count : {1, 20}) {
					SCOPED_TRACE(testing::Message() << degrees << " degrees, " << count << " doors, look " << static_cast<int>(wallLook));
					world = construction::ConstructionWorld();
					const double	radians = degrees * std::numbers::pi / 180.0;
					const double	lengthMm = 2000.0 * count;
					const SegmentId segment = wall({0, 0}, {std::llround(lengthMm * std::cos(radians)), std::llround(lengthMm * std::sin(radians))});
					std::unordered_set<construction::OpeningId> doors;
					for (int door = 0; door < count; ++door) {
						const construction::OpeningId id =
							world.addOpening(segment, (static_cast<float>(door) + 0.5F) / static_cast<float>(count), "Door", "Wood", "Regular");
						ASSERT_NE(id, construction::kInvalidOpening);
						ASSERT_TRUE(world.setOpeningState(id, FoundationState::Built));
						doors.insert(id);
					}
					const worldview::WallView drawn = view();
					ASSERT_TRUE(drawn.error.empty()) << drawn.error;
					ASSERT_EQ(drawsOf(drawn, {}), drawn.chunks.size());
					for (const construction::OpeningId door : doors) {
						EXPECT_LE(drawsOf(drawn, {door}), most) << door;
					}
					EXPECT_LE(drawsOf(drawn, doors), count == 1 ? most : mostOfAll);
				}
			}
		}
	}

	// An opening whose thickness preset the registry does not hold has no thickness to notch to: it draws flat at
	// every level, and no notch is asked of the outline.
	TEST_F(WallViewTest, OpeningWithNoThicknessDrawsFlat) {
		const float		   southTone = assets::faceTone({0.0F, 1.0F}, config);
		const cedar::Color leafFace{openingColor.r * southTone, openingColor.g * southTone, openingColor.b * southTone, 1.0F};
		const SegmentId				  segment = wall({0, 0}, {4000, 0});
		const construction::OpeningId opening = world.addOpening(segment, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(opening, construction::kInvalidOpening);
		ASSERT_TRUE(world.setOpeningState(opening, FoundationState::Built));
		reshape = [](construction::WallGraphShape& changed) {
			for (construction::WallNotchSpec& notch : changed.notches) {
				notch.openingHalfMm = 0;
			}
		};
		pixelsPerMeter = 160.0F;
		const worldview::WallView flat = view();
		ASSERT_TRUE(flat.error.empty()) << flat.error;
		EXPECT_TRUE(flat.warning.empty()) << flat.warning;
		EXPECT_TRUE(boxOf(flat, leafFace).empty());
		EXPECT_EQ(capFillsOver(flat, origin, 2.0, wallColor), 6U);
		EXPECT_FALSE(reachOf(flat, leafFace).empty());
	}

	/// Triangles over every chunk of a view, checking each index lies in its chunk, and per colour (at any coverage,
	/// since a feathered edge ramps its alpha) their summed area and their summed alpha over that area: a triangle's
	/// alpha is linear, so its sum is the area times the mean of its corners'.
	struct ChunkTally {
		std::size_t										  triangles = 0;
		std::map<std::array<float, 3>, double> areaByColor;
		std::map<std::array<float, 3>, double> alphaByColor;
	};

	ChunkTally tallyOf(const worldview::WallView& wallView) {
		ChunkTally tally;
		for (const worldview::WallViewChunk& chunk : wallView.chunks) {
			for (std::size_t corner = 0; corner + 2 < chunk.mesh.indices.size(); corner += 3) {
				std::array<glm::dvec2, 3> points{};
				const cedar::Color&  color = chunk.mesh.colors[chunk.mesh.indices[corner]];
				double					  alpha = 0.0;
				for (std::size_t vertex = 0; vertex < 3; ++vertex) {
					const std::uint16_t index = chunk.mesh.indices[corner + vertex];
					EXPECT_LT(index, chunk.mesh.vertices.size());
					points[vertex] = {chunk.mesh.vertices[index].x, chunk.mesh.vertices[index].y};
					alpha += static_cast<double>(chunk.mesh.colors[index].a) / 3.0;
				}
				const glm::dvec2 first = points[1] - points[0];
				const glm::dvec2 second = points[2] - points[0];
				const double	 area = std::abs(first.x * second.y - first.y * second.x) * 0.5;
				tally.areaByColor[{color.r, color.g, color.b}] += area;
				tally.alphaByColor[{color.r, color.g, color.b}] += area * alpha;
				++tally.triangles;
			}
		}
		return tally;
	}

	// A wall's length, its angle, and its place on the planet change nothing an opening draws: its notch at the levels
	// that hold one, and on the wall's faces where it is flat or not yet built. The same three openings on a wall of
	// 12 m and one of 100 m cover the same area in the opening's colours and in the blueprint's, and none falls back to
	// flat. Two headings, one of them 1,000,000 m from the origin: a notch search that lays its line through two
	// rounded points loses the Standard and the Heavy wall's notches at every one of these, and geometry's
	// WallNotch.AnyAngleLengthAndPlaceOnThePlanet sweeps the angles, the lengths to 200 m, and the places. With the door
	// open nothing in its colour is left where it stands, and the window and the unbuilt one are drawn as they were.
	TEST_F(WallViewTest, LongWallsAtAnyAngleDrawTheirOpenings) {
		struct Pairing {
			const char* wall;
			const char* opening;
		};
		struct Heading {
			double	degrees;
			Vec2i64 start;
		};
		config.walls.notchMinimumPixels = 1.0F;
		const auto isOpeningTint = [&](const std::array<float, 3>& tint) {
			const float tone = tint[0] / openingColor.r;
			return tone > 0.0F && std::abs(tint[1] - openingColor.g * tone) < 1e-3F && std::abs(tint[2] - openingColor.b * tone) < 1e-3F;
		};
		const auto isBlueprintTint = [&](const std::array<float, 3>& tint) {
			return std::abs(tint[0] - blueprintLineColor.r) < 1e-3F && std::abs(tint[1] - blueprintLineColor.g) < 1e-3F &&
				   std::abs(tint[2] - blueprintLineColor.b) < 1e-3F;
		};
		std::size_t views = 0;
		// 24 px a metre draws the Light wall's Thick openings flat on its faces, and 48 notches all three pairings.
		for (const float density : {24.0F, 48.0F}) {
			pixelsPerMeter = density;
			for (const Heading& heading : {Heading{22.62, {0, 0}}, Heading{301.3, {1'000'000'000, 700'000'000}}}) {
				for (const Pairing& pairing : {Pairing{"Standard", "Regular"}, Pairing{"Heavy", "Thin"}, Pairing{"Light", "Thick"}}) {
					double shortestOpeningArea = 0.0;
					double shortestBlueprintArea = 0.0;
					double shortestOpenArea = 0.0;
					for (const double lengthMeters : {12.0, 100.0}) {
						const double  radians = heading.degrees * std::numbers::pi / 180.0;
						const Vec2i64 end{
							heading.start.x + std::llround(lengthMeters * 1000.0 * std::cos(radians)),
							heading.start.y + std::llround(lengthMeters * 1000.0 * std::sin(radians))
						};
						world = construction::ConstructionWorld();
						const SegmentId segment = wall(heading.start, end, pairing.wall);
						// A door 1 m from the first end, a window 1 m from the last, and a window not yet built 3 m along.
						const auto					  fractionAt = [&](double meters) { return static_cast<float>(meters / lengthMeters); };
						const construction::OpeningId door = world.addOpening(segment, fractionAt(1.0), "Door", "Wood", pairing.opening);
						const construction::OpeningId window = world.addOpening(segment, fractionAt(lengthMeters - 1.0), "Window", "Wood", pairing.opening);
						const construction::OpeningId planned = world.addOpening(segment, fractionAt(3.0), "Window", "Wood", pairing.opening);
						ASSERT_NE(door, construction::kInvalidOpening);
						ASSERT_NE(window, construction::kInvalidOpening);
						ASSERT_NE(planned, construction::kInvalidOpening);
						ASSERT_TRUE(world.setOpeningState(door, FoundationState::Built));
						ASSERT_TRUE(world.setOpeningState(window, FoundationState::Built));
						const worldview::WallView drawn = view();
						const std::string		  label = std::to_string(heading.degrees) + " degrees, " + std::to_string(lengthMeters) + " m, " +
														  pairing.wall + " wall, " + std::to_string(density) + " px a metre";
						ASSERT_TRUE(drawn.error.empty()) << label << ": " << drawn.error;
						EXPECT_TRUE(drawn.warning.empty()) << label << ": " << drawn.warning;
						double openingArea = 0.0;
						double blueprintArea = 0.0;
						const ChunkTally tally = tallyOf(drawn);
						for (const auto& [tint, area] : tally.areaByColor) {
							openingArea += isOpeningTint(tint) ? area : 0.0;
							blueprintArea += isBlueprintTint(tint) ? area : 0.0;
						}
						const worldview::WallView open = drawnWith(drawn, {door});
						double					  openArea = 0.0;
						double					  openBlueprintArea = 0.0;
						const ChunkTally		  openTally = tallyOf(open);
						for (const auto& [tint, area] : openTally.areaByColor) {
							openArea += isOpeningTint(tint) ? area : 0.0;
							openBlueprintArea += isBlueprintTint(tint) ? area : 0.0;
						}
						// From the graph's origin, a metre along the wall.
						const glm::dvec2 doorAt{
							static_cast<double>(heading.start.x - origin.x) * 0.001 + std::cos(radians), static_cast<double>(heading.start.y - origin.y) * 0.001 + std::sin(radians)
						};
						const auto ofTheDoor = [&](const worldview::WallView& of) {
							std::size_t found = 0;
							eachStripTriangle(of, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) {
								const bool beside = std::all_of(corners.begin(), corners.end(), [&](const DrawnVertex& corner) {
									return glm::length(glm::dvec2(corner.x, corner.y) - doorAt) < 1.0;
								});
								found += beside && tonedFrom(corners[0].color, openingColor) ? 1 : 0;
							});
							return found;
						};
						if (lengthMeters == 12.0) {
							shortestOpeningArea = openingArea;
							shortestBlueprintArea = blueprintArea;
							shortestOpenArea = openArea;
						}
						EXPECT_GT(ofTheDoor(drawn), 0U) << label;
						EXPECT_EQ(ofTheDoor(open), 0U) << label;
						EXPECT_LT(openArea, openingArea) << label;
						EXPECT_NEAR(openArea, shortestOpenArea, shortestOpenArea * 0.01) << label;
						EXPECT_NEAR(openBlueprintArea, blueprintArea, 1e-6) << label;
						EXPECT_GT(openingArea, 0.0) << label;
						EXPECT_GT(blueprintArea, 0.0) << label;
						EXPECT_NEAR(openingArea, shortestOpeningArea, shortestOpeningArea * 0.01) << label;
						EXPECT_NEAR(blueprintArea, shortestBlueprintArea, shortestBlueprintArea * 0.01) << label;
						++views;
					}
				}
			}
		}
		EXPECT_EQ(views, 24U);
	}

	// A 4 m wall between a corner and a tee, the walls beside it of another thickness, draws an opening at the
	// validator's margin from each junction as it draws one half a metre further in: the junctions' corners are the
	// neighbouring bands', rounded on their own, so the wall's face ends millimetres off its own line there, and both
	// the notch and the flat opening's face are still found. A face search 2 mm wide loses the Light wall's face at
	// 15 degrees and the Standard wall's under its unbuilt window at 22.62, and the Heavy wall's at neither.
	TEST_F(WallViewTest, OpeningsBesideAJunctionDrawAsElsewhere) {
		struct Pairing {
			const char* wall;
			const char* beside;
			const char* opening;
		};
		config.walls.notchMinimumPixels = 1.0F;
		constexpr double kMarginMeters = 0.3;
		constexpr double kInwardMeters = 0.5;
		constexpr double kLengthMeters = 4.0;
		const double	 doorMeters = static_cast<double>(assets::ConstructionRegistry::Get().getOpeningType("Door")->widthMeters);
		const double	 windowMeters = static_cast<double>(assets::ConstructionRegistry::Get().getOpeningType("Window")->widthMeters);
		const auto		 isOpeningTint = [&](const std::array<float, 3>& tint) {
			  const float tone = tint[0] / openingColor.r;
			  return tone > 0.0F && std::abs(tint[1] - openingColor.g * tone) < 1e-3F && std::abs(tint[2] - openingColor.b * tone) < 1e-3F;
		};
		const auto isBlueprintTint = [&](const std::array<float, 3>& tint) {
			return std::abs(tint[0] - blueprintLineColor.r) < 1e-3F && std::abs(tint[1] - blueprintLineColor.g) < 1e-3F &&
				   std::abs(tint[2] - blueprintLineColor.b) < 1e-3F;
		};
		const auto pointFrom = [](const Vec2i64& start, double degrees, double meters) {
			const double radians = degrees * std::numbers::pi / 180.0;
			return Vec2i64{start.x + std::llround(meters * 1000.0 * std::cos(radians)), start.y + std::llround(meters * 1000.0 * std::sin(radians))};
		};
		std::size_t views = 0;
		// 24 px a metre draws the Light wall's Thick openings flat on its faces, and 48 notches all three pairings.
		for (const float density : {24.0F, 48.0F}) {
			pixelsPerMeter = density;
			for (const double degrees : {15.0, 22.62}) {
				for (const Pairing& pairing :
					 {Pairing{"Standard", "Heavy", "Regular"}, Pairing{"Heavy", "Light", "Thin"}, Pairing{"Light", "Heavy", "Thick"}}) {
					// The door built and the window planned, then the window built and the door planned.
					for (const bool doorBuilt : {true, false}) {
						std::array<double, 2> openingArea{};
						std::array<double, 2> blueprintArea{};
						for (const std::size_t inward : {0U, 1U}) {
							const Vec2i64 start{4'000'000, -1'333'333};
							const Vec2i64 end = pointFrom(start, degrees, kLengthMeters);
							world = construction::ConstructionWorld();
							const SegmentId segment = wall(start, end, pairing.wall);
							wall(start, pointFrom(start, degrees + 270.0, 3.0), pairing.beside);
							wall(end, pointFrom(end, degrees + 90.0, 3.0), pairing.beside);
							wall(end, pointFrom(end, degrees - 90.0, 3.0), pairing.beside);
							const std::optional<construction::OpeningRange> doorRange =
								construction::openingRange(world, segment, doorMeters, kMarginMeters);
							const std::optional<construction::OpeningRange> windowRange =
								construction::openingRange(world, segment, windowMeters, kMarginMeters);
							ASSERT_TRUE(doorRange.has_value() && windowRange.has_value());
							const auto					  shift = static_cast<float>(static_cast<double>(inward) * kInwardMeters / doorRange->lengthMeters);
							const construction::OpeningId door = world.addOpening(segment, doorRange->minT + shift, "Door", "Wood", pairing.opening);
							const construction::OpeningId window =
								world.addOpening(segment, windowRange->maxT - shift, "Window", "Wood", pairing.opening);
							ASSERT_NE(door, construction::kInvalidOpening);
							ASSERT_NE(window, construction::kInvalidOpening);
							ASSERT_TRUE(world.setOpeningState(doorBuilt ? door : window, FoundationState::Built));
							const worldview::WallView drawn = view();
							const std::string		  label = std::to_string(degrees) + " degrees, " + pairing.wall + " wall, " + std::to_string(density) +
															  " px a metre, " + (doorBuilt ? "door" : "window") + " built, " +
															  (inward == 0 ? "at the margin" : "further in");
							ASSERT_TRUE(drawn.error.empty()) << label << ": " << drawn.error;
							EXPECT_TRUE(drawn.warning.empty()) << label << ": " << drawn.warning;
							for (const auto& [tint, area] : tallyOf(drawn).areaByColor) {
								openingArea[inward] += isOpeningTint(tint) ? area : 0.0;
								blueprintArea[inward] += isBlueprintTint(tint) ? area : 0.0;
							}
							EXPECT_GT(openingArea[inward], 0.0) << label;
							EXPECT_GT(blueprintArea[inward], 0.0) << label;
							++views;
						}
						const std::string label = std::to_string(degrees) + " degrees, " + pairing.wall + " wall, " + std::to_string(density) +
												  " px a metre, " + (doorBuilt ? "door" : "window") + " built";
						EXPECT_NEAR(openingArea[0], openingArea[1], openingArea[1] * 0.01) << label;
						EXPECT_NEAR(blueprintArea[0], blueprintArea[1], blueprintArea[1] * 0.01) << label;
					}
				}
			}
		}
		EXPECT_EQ(views, 48U);
	}

	// A wall graph held in several chunks draws what it draws in one: a chunk starts between two depth strips, so every
	// triangle lands whole in exactly one chunk, and each colour's area, and its alpha summed over that area, is the
	// same. The strips are the cut's in its order, each chunk's laid end to end over its indices.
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
			// Its indices are 16-bit and its own: none reaches past its vertices, into another chunk's.
			EXPECT_LE(chunk.mesh.vertices.size(), worldview::kWallChunkVertexLimit);
			EXPECT_EQ(chunk.mesh.indices.size() % 3, 0U);
			for (const std::uint16_t index : chunk.mesh.indices) {
				ASSERT_LT(index, chunk.mesh.vertices.size());
			}
		}
		ASSERT_EQ(chunked.strips.size(), cut->strips.size());
		std::vector<std::uint32_t> indicesHeld(chunked.chunks.size(), 0);
		std::uint16_t			   chunkAt = 0;
		for (std::size_t strip = 0; strip < chunked.strips.size(); ++strip) {
			const worldview::WallViewStrip& held = chunked.strips[strip];
			ASSERT_LT(held.chunk, chunked.chunks.size());
			EXPECT_GE(held.chunk, chunkAt);
			chunkAt = held.chunk;
			EXPECT_EQ(held.range.firstIndex, indicesHeld[held.chunk]);
			EXPECT_EQ(held.range.anchorLocalY, cut->strips[strip].anchorLocalY);
			indicesHeld[held.chunk] += held.range.indexCount;
		}
		for (std::size_t chunk = 0; chunk < chunked.chunks.size(); ++chunk) {
			EXPECT_EQ(indicesHeld[chunk], chunked.chunks[chunk].mesh.indices.size());
		}
		const ChunkTally wholeTally = tallyOf(whole);
		const ChunkTally chunkedTally = tallyOf(chunked);
		EXPECT_EQ(chunkedTally.triangles, wholeTally.triangles);
		// A dropped triangle of the thinnest piece, a stroke, is about 0.01 square metres.
		ASSERT_EQ(chunkedTally.areaByColor.size(), wholeTally.areaByColor.size());
		for (const auto& [color, area] : wholeTally.areaByColor) {
			EXPECT_NEAR(chunkedTally.areaByColor.at(color), area, 1e-4) << color[0] << "," << color[1] << "," << color[2];
			EXPECT_NEAR(chunkedTally.alphaByColor.at(color), wholeTally.alphaByColor.at(color), 1e-4)
				<< color[0] << "," << color[1] << "," << color[2];
		}
	}

	// Section 8.2: a line wall's band is wider than its wall and feathered past it, and goes to the strip its
	// centreline is in. A room of Light walls at 8 px a metre is four lines 0.15 m wide with a 0.125 m feather, so each
	// reaches 0.1375 m from its centreline and 0.0625 m past its wall. The west and east lines reach into the band
	// between them, where only the north and south walls have strips: the north wall's strip draws its own line and
	// nothing south of it, and the west wall's strip holds the west line whole, its eastern reach too.
	TEST_F(WallViewTest, ALineWallIsDrawnInItsOwnWallsStrip) {
		pixelsPerMeter = 8.0F;
		wall({0, 0}, {4000, 0}, "Light");
		wall({4000, 0}, {4000, 3000}, "Light");
		wall({4000, 3000}, {0, 3000}, "Light");
		wall({0, 3000}, {0, 0}, "Light");
		const worldview::WallView room = view();
		ASSERT_TRUE(room.error.empty()) << room.error;
		// Ascending anchor, ties left to right: the north wall, then the west, the south, and the east.
		ASSERT_EQ(room.strips.size(), 4U);
		static constexpr float kReach = (0.15F + 0.125F) * 0.5F;
		static constexpr float kLift = 0.2F;
		const float			   originX = static_cast<float>(origin.x) * kMillimetre;
		const float			   originY = static_cast<float>(origin.y) * kMillimetre;
		const assets::ViewStrip& north = room.strips[0].range;
		const assets::ViewStrip& west = room.strips[1].range;
		const assets::ViewStrip& south = room.strips[2].range;
		EXPECT_NEAR(north.anchorLocalY + originY, 0.075F, 1e-4F);
		EXPECT_NEAR(north.minY + originY, -kReach - kLift, 0.0005F);
		EXPECT_NEAR(north.maxY + originY, kReach - kLift, 0.0005F);
		EXPECT_NEAR(south.minY + originY, 3.0F - kReach - kLift, 0.0005F);
		EXPECT_NEAR(west.maxX + originX, kReach, 0.0005F);
		EXPECT_LT(west.minY + originY, 0.0F - kLift);
		EXPECT_GT(west.maxY + originY, 3.0F - kLift);
	}

	// Section 8.2: a triangle is drawn in the strip its source's ground lies in, wherever the lift puts it on the screen.
	TEST_F(WallViewTest, StripsFollowTheirSource) {
		// An east to west wall is one strip, and it holds everything the view draws.
		const SegmentId north = wall({0, 0}, {4000, 0});
		const worldview::WallView alone = view(config.heightRatio);
		ASSERT_TRUE(alone.error.empty()) << alone.error;
		ASSERT_EQ(cut->strips.size(), 1U);
		ASSERT_EQ(alone.strips.size(), 1U);
		EXPECT_EQ(alone.strips.front().range.indexCount, alone.chunks.front().mesh.indices.size());
		EXPECT_NEAR(alone.strips.front().range.anchorLocalY + static_cast<float>(origin.y) * kMillimetre, 0.1F, 1e-4F);

		// A second wall 0.5 m south of it, joined to it at their west ends: a strip each, and one for the band the join
		// stands in. At full height the southern wall's cap is drawn 0.875 m up the screen, over the northern wall's
		// ground, and stays in the southern wall's strip.
		const SegmentId south = wall({0, 500}, {4000, 500});
		const SegmentId join = wall({0, 0}, {0, 500});
		const cedar::Color red{0.8F, 0.0F, 0.0F, 1.0F};
		const cedar::Color blue{0.0F, 0.0F, 0.8F, 1.0F};
		segmentColor = {{north, red}, {south, blue}, {join, blue}};
		const worldview::WallView pair = view(config.heightRatio);
		ASSERT_TRUE(pair.error.empty()) << pair.error;
		ASSERT_EQ(pair.strips.size(), 3U);
		const float originY = static_cast<float>(origin.y) * kMillimetre;
		// Ascending anchor, ties left to right: the northern wall, the join's band, the southern wall.
		EXPECT_NEAR(pair.strips[0].range.anchorLocalY + originY, 0.1F, 1e-4F);
		EXPECT_NEAR(pair.strips[2].range.anchorLocalY + originY, 0.6F, 1e-4F);
		EXPECT_LT(pair.strips[1].range.maxX, pair.strips[2].range.minX + 0.05F);

		// Per strip, its whole triangles in a colour (a feathered edge's are not), how many and their y range.
		struct Drawn {
			std::size_t triangles = 0;
			float		minY = std::numeric_limits<float>::max();
			float		maxY = std::numeric_limits<float>::lowest();
		};
		const auto drawn = [&](std::size_t strip, const cedar::Color& color) {
			const worldview::WallViewStrip& held = pair.strips[strip];
			const cedar::TessellatedMesh&	mesh = pair.chunks[held.chunk].mesh;
			Drawn							found;
			for (std::uint32_t index = held.range.firstIndex; index + 2 < held.range.firstIndex + held.range.indexCount; index += 3) {
				bool whole = true;
				for (std::uint32_t corner = index; corner < index + 3; ++corner) {
					whole = whole && sameColor(mesh.colors[mesh.indices[corner]], color);
				}
				if (!whole) {
					continue;
				}
				++found.triangles;
				for (std::uint32_t corner = index; corner < index + 3; ++corner) {
					found.minY = std::min(found.minY, mesh.vertices[mesh.indices[corner]].y + originY);
					found.maxY = std::max(found.maxY, mesh.vertices[mesh.indices[corner]].y + originY);
				}
			}
			return found;
		};
		const float		   tone = assets::faceTone({0.0F, 1.0F}, config);
		const cedar::Color redFace{red.r * tone, 0.0F, 0.0F, 1.0F};
		const cedar::Color blueFace{0.0F, 0.0F, blue.b * tone, 1.0F};
		ASSERT_GT(std::abs(tone - 1.0F), 0.01F) << "a face is told from the cap by its tone";
		// Each wall's south face is in its own strip alone, though the two overlap on the screen: the northern wall's
		// from y -0.815 to 0.1, the southern wall's from -0.315 to 0.6.
		const Drawn northFace = drawn(0, redFace);
		const Drawn southFace = drawn(2, blueFace);
		EXPECT_GT(northFace.triangles, 0U);
		EXPECT_GT(southFace.triangles, 0U);
		EXPECT_LT(southFace.minY, northFace.maxY - 0.3F);
		EXPECT_EQ(drawn(0, blueFace).triangles, 0U) << "the southern wall's face in the northern wall's strip";
		EXPECT_EQ(drawn(2, redFace).triangles, 0U) << "the northern wall's face in the southern wall's strip";
		// The region's cap is one colour, its first wall's. The northern wall's is drawn from y -0.935 to -0.815 and the
		// southern wall's from -0.435 to -0.315, over the northern wall's face and north of its ground: each in its strip.
		const Drawn northCap = drawn(0, red);
		const Drawn southCap = drawn(2, red);
		ASSERT_GT(northCap.triangles, 0U);
		ASSERT_GT(southCap.triangles, 0U);
		EXPECT_NEAR(northCap.minY, -0.935F, 0.002F);
		EXPECT_NEAR(northCap.maxY, -0.815F, 0.002F);
		EXPECT_NEAR(southCap.minY, -0.435F, 0.002F);
		EXPECT_NEAR(southCap.maxY, -0.315F, 0.002F);
	}

	// A wall at an angle is a strip a band. The view is cut on the band edges: a strip's faces and cap reach its band's
	// edges exactly and lie nowhere past them, and a stroke, which goes with the edge it runs along, lies within its
	// reach of them.
	TEST_F(WallViewTest, AngledWallIsCutOnItsBandEdges) {
		const cedar::Color strokeColor{0.0F, 1.0F, 0.0F, 1.0F};
		config.outlineColor = strokeColor;
		config.outlineTopColor = strokeColor;
		wall({0, 0}, {4000, 2000});
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		ASSERT_GT(wallView.strips.size(), 10U);
		ASSERT_EQ(wallView.strips.size(), cut->strips.size());
		const float reach = worldview::wallStrokeReachMeters(config, pixelsPerMeter);
		std::size_t cutEdges = 0;
		for (std::size_t strip = 0; strip < wallView.strips.size(); ++strip) {
			const worldview::WallViewStrip& held = wallView.strips[strip];
			const cedar::TessellatedMesh&	mesh = wallView.chunks[held.chunk].mesh;
			ASSERT_GT(held.range.indexCount, 0U) << strip;
			if (strip > 0) {
				EXPECT_GE(held.range.anchorLocalY, wallView.strips[strip - 1].range.anchorLocalY);
			}
			float fillMinX = std::numeric_limits<float>::max();
			float fillMaxX = std::numeric_limits<float>::lowest();
			for (std::uint32_t index = held.range.firstIndex; index < held.range.firstIndex + held.range.indexCount; ++index) {
				if (!sameTint(mesh.colors[mesh.indices[index]], strokeColor)) {
					fillMinX = std::min(fillMinX, mesh.vertices[mesh.indices[index]].x);
					fillMaxX = std::max(fillMaxX, mesh.vertices[mesh.indices[index]].x);
				}
			}
			ASSERT_LE(fillMinX, fillMaxX) << strip;
			if (std::isfinite(cut->strips[strip].bandMinX)) {
				EXPECT_EQ(fillMinX, cut->strips[strip].bandMinX) << strip;
				EXPECT_GE(held.range.minX, cut->strips[strip].bandMinX - reach) << strip;
				++cutEdges;
			}
			if (std::isfinite(cut->strips[strip].bandMaxX)) {
				EXPECT_EQ(fillMaxX, cut->strips[strip].bandMaxX) << strip;
				EXPECT_LE(held.range.maxX, cut->strips[strip].bandMaxX + reach) << strip;
				++cutEdges;
			}
		}
		EXPECT_EQ(cutEdges, (wallView.strips.size() - 1) * 2);
	}

	// A room a hair off square. Its side walls are cut each 0.1 m south or so, and the long walls they meet are not cut at
	// them, so a room of 100 m fits its chunks. Two pieces that share a cut side are cut at the same point: a corner part
	// way along another piece's side is only where the wall's own parts meet, some 90 of them however long the walls.
	TEST_F(WallViewTest, ARoomAHairOffSquareIsCutWhereItsStripsChange) {
		const auto roomOf = [&](double side) {
			world = {};
			const auto turned = [](double x, double y) {
				constexpr double kTurn = 0.5 * std::numbers::pi / 180.0;
				return Vec2i64{
					std::llround(x * std::cos(kTurn) - y * std::sin(kTurn)), std::llround(y * std::cos(kTurn) + x * std::sin(kTurn))
				};
			};
			const std::array<Vec2i64, 4> corners{turned(0, 0), turned(side, 0), turned(side, side), turned(0, side)};
			for (std::size_t corner = 0; corner < corners.size(); ++corner) {
				wall(corners[corner], corners[(corner + 1) % corners.size()]);
			}
			return view();
		};
		const worldview::WallView large = roomOf(100'000);
		ASSERT_TRUE(large.error.empty()) << large.error;
		EXPECT_GT(large.strips.size(), 500U);

		const worldview::WallView small = roomOf(12'000);
		ASSERT_TRUE(small.error.empty()) << small.error;
		std::set<std::pair<float, float>>	  corners;
		std::vector<std::array<glm::vec2, 2>> sides;
		eachStripTriangle(small, [&](std::size_t, const std::array<DrawnVertex, 3>& triangle) {
			for (std::size_t corner = 0; corner < 3; ++corner) {
				const DrawnVertex& from = triangle[corner];
				const DrawnVertex& to = triangle[(corner + 1) % 3];
				corners.insert({from.x, from.y});
				sides.push_back({glm::vec2(from.x, from.y), glm::vec2(to.x, to.y)});
			}
		});
		constexpr float kEnd = 5e-5F; // of a side's own corners, metres
		int				partWay = 0;
		for (const auto& [from, to] : sides) {
			const float low = std::min(from.x, to.x) + kEnd;
			const float high = std::max(from.x, to.x) - kEnd;
			for (auto corner = corners.lower_bound({low, 0.0F}); corner != corners.end() && corner->first < high; ++corner) {
				const double along = (static_cast<double>(corner->first) - from.x) / (static_cast<double>(to.x) - from.x);
				partWay += std::abs(from.y + along * (static_cast<double>(to.y) - from.y) - corner->second) < 2e-6 ? 1 : 0;
			}
		}
		EXPECT_LT(partWay, 150);
	}

	// WOR-1727: a building's corner a millimetre out, or a big one turned under a tenth of a degree, was drawn as bare
	// lines. Its sides are cut each 2 mm they lean by, so it's a few strips more than the square one: 500 m turned 0.08
	// degrees leans 0.698 m, 350 of them.
	TEST_F(WallViewTest, ABuildingAMillimetreOffSquareIsDrawnAsASquareOneIs) {
		struct House {
			std::int64_t			 wide = 0;
			std::int64_t			 deep = 0;
			std::array<Vec2i64, 4> out{}; // how far each corner is moved
			std::uint32_t			 pieces = 0; // the 2 mm its two sides lean by, and the 0.02 m its two ends rise by
		};
		const auto drawn = [&](const House& house, bool square) {
			world = {};
			std::array<Vec2i64, 4> corners{Vec2i64{0, 0}, {house.wide, 0}, {house.wide, house.deep}, {0, house.deep}};
			for (std::size_t corner = 0; corner < corners.size() && !square; ++corner) {
				corners[corner] = {corners[corner].x + house.out[corner].x, corners[corner].y + house.out[corner].y};
			}
			for (std::size_t corner = 0; corner < corners.size(); ++corner) {
				wall(corners[corner], corners[(corner + 1) % corners.size()]);
			}
			return view();
		};
		pixelsPerMeter = 160.0F;
		const std::array<House, 5> houses{{
			{.wide = 17'000, .deep = 36'000, .out = {{{0, 0}, {0, 0}, {1, 0}, {0, 0}}}, .pieces = 2},
			{.wide = 33'000, .deep = 18'000, .out = {{{0, 0}, {1, 0}, {0, 0}, {0, 0}}}, .pieces = 2},
			{.wide = 129'000, .deep = 5'000, .out = {{{0, 0}, {0, 0}, {-5, 3}, {0, 0}}}, .pieces = 4},
			{.wide = 500'000, .deep = 500'000, .out = {{{0, 0}, {0, 87}, {-87, 87}, {-87, 0}}}, .pieces = 98},   // turned 0.01 degrees
			{.wide = 500'000, .deep = 500'000, .out = {{{0, 0}, {0, 698}, {-698, 698}, {-698, 0}}}, .pieces = 768}, // and 0.08
		}};
		for (const House& house : houses) {
			SCOPED_TRACE(testing::Message() << house.wide << " by " << house.deep << ", " << house.out[2].x << " out");
			const worldview::WallView square = drawn(house, true);
			ASSERT_TRUE(square.error.empty()) << square.error;
			const worldview::WallView off = drawn(house, false);
			ASSERT_TRUE(off.error.empty()) << off.error;
			EXPECT_LT(off.vertexCount, square.vertexCount * 2 + house.pieces * 200);
			const auto drawing = std::count_if(off.strips.begin(), off.strips.end(), [](const auto& strip) { return strip.range.indexCount > 0; });
			EXPECT_LE(static_cast<std::uint32_t>(drawing), 6 + house.pieces);
		}
	}

	// Sections 7.3 and 7.7: a wall's vertices grow with its openings, not with their square: with twice the length and twice
	// the openings it has about twice as many, whichever way it runs. Under a limit its chunks pass it is drawn from more of
	// them, a square wall's one strip from two, every triangle of it once.
	TEST_F(WallViewTest, AWallOfManyOpeningsIsDrawnFromTwoChunks) {
		constexpr int kOpenings = 100;
		const auto	  viewOf = [&](int openings, Vec2i64 end) {
			   world = {};
			   const SegmentId longWall = wall({0, 0}, end);
			   for (int opening = 0; opening < openings; ++opening) {
				   const float along = (static_cast<float>(opening) + 0.5F) / static_cast<float>(openings);
				   const construction::OpeningId id = world.addOpening(longWall, along, opening % 2 == 0 ? "Door" : "Window", "Wood", "Regular");
				   EXPECT_NE(id, construction::kInvalidOpening);
				   world.setOpeningState(id, FoundationState::Built);
			   }
			   return view();
		};
		pixelsPerMeter = 160.0F;
		for (const Vec2i64 end : {Vec2i64{200'000, 0}, {0, 200'000}, {3, 200'000}, {187'939, 68'404}}) {
			SCOPED_TRACE(testing::Message() << end.x << ", " << end.y);
			const bool				  turned = std::min(end.x, end.y) > 3;
			const worldview::WallView half = viewOf(kOpenings / 2, {end.x / 2, end.y / 2});
			ASSERT_TRUE(half.error.empty()) << half.error;
			const worldview::WallView whole = viewOf(kOpenings, end);
			ASSERT_TRUE(whole.error.empty()) << whole.error;
			EXPECT_LT(whole.vertexCount, half.vertexCount * 21 / 10);
			EXPECT_LT(whole.openVertexCount, half.openVertexCount * 21 / 10);
			// Turned, it is cut into 755 strips, and its long triangles at each: 2,062 an opening before doors were cut out of it.
			EXPECT_LT(whole.vertexCount, kOpenings * (turned ? 2300U : 300U));
			EXPECT_LT(whole.openVertexCount, kOpenings / 2 * (turned ? 450U : 300U));

			std::size_t most = 0;
			for (const worldview::WallViewChunk& chunk : whole.chunks) {
				most = std::max(most, chunk.mesh.vertices.size());
			}
			const auto				  limit = static_cast<std::uint32_t>(most * 2 / 3);
			const worldview::WallView pieces = view(-1.0F, limit, limit);
			ASSERT_TRUE(pieces.error.empty()) << pieces.error;
			EXPECT_GT(pieces.chunks.size(), whole.chunks.size());
			if (!turned) {
				EXPECT_EQ(pieces.chunks.size(), 2U);
			}
			const auto trianglesOf = [](const worldview::WallView& of) {
				std::vector<std::array<float, 6>> triangles;
				eachStripTriangle(of, [&triangles](std::size_t, const std::array<DrawnVertex, 3>& triangle) {
					triangles.push_back({triangle[0].x, triangle[0].y, triangle[1].x, triangle[1].y, triangle[2].x, triangle[2].y});
				});
				return triangles;
			};
			EXPECT_TRUE(trianglesOf(whole) == trianglesOf(pieces)); // in the same order too

			// And the same with every door open.
			std::unordered_set<construction::OpeningId> doors;
			for (const construction::WallNotchSpec& notch : shape.notches) {
				if (notch.door) {
					doors.insert(notch.opening);
				}
			}
			ASSERT_EQ(doors.size(), static_cast<std::size_t>(kOpenings / 2));
			EXPECT_TRUE(trianglesOf(drawnWith(whole, doors)) == trianglesOf(drawnWith(pieces, doors)));
		}
	}

	// Sections 7.5 and 8.2: in the full-height view a line wall's band is drawn over what lies under it at any angle. A
	// wall at an angle is cut into many strips, and a face in a later strip than the band over it would cover the line.
	// A Light wall (0.15 m) at 16 px a metre, a feather 0.0625 m, at angles from near north to south to near east to
	// west on both slants. The points are along the side of the lifted centreline that faces the viewer, a millimetre
	// and a half apart, at four distances where the band is whole (to 0.044 m) and one in its ramp (0.06 m, short of
	// the edge the face stops under, 0.075 m). In the strips' order, where the band is whole the last thing drawn whole
	// is the band, and in its ramp the last thing drawn whole is not the band and the band is drawn after it. Where the
	// wall starts makes no difference to the cut, which follows the wall.
	TEST_F(WallViewTest, ALineWallsBandIsOverItsFaceAtAnyAngle) {
		look = worldview::WallLook::FullHeight;
		pixelsPerMeter = 16.0F;
		const double			lift = 0.875;
		const cedar::Color		line = lineColor();
		static constexpr int	kSamples = 1500;
		static constexpr double kFirstMeters = 0.3;
		static constexpr double kRunMeters = 2.25;
		static constexpr std::array<double, 5> kAcrossMeters{0.002, 0.015, 0.03, 0.043, 0.06};
		static constexpr std::size_t		   kInTheRamp = 4;
		struct Sample {
			bool wholeIsTheBand = false;
			bool wholeIsSomethingElse = false;
			bool bandAfter = false;
		};
		for (const double degrees : {15.0, 25.0, 45.0, 75.0, 105.0, 135.0, 155.0, 165.0}) {
			SCOPED_TRACE(testing::Message() << degrees << " degrees from north");
			world = construction::ConstructionWorld();
			const double  radians = degrees * std::numbers::pi / 180.0;
			const Vec2i64 stop{std::llround(3000.0 * std::sin(radians)), -std::llround(3000.0 * std::cos(radians))};
			wall({0, 0}, stop, "Light");
			const worldview::WallView wallView = view();
			ASSERT_TRUE(wallView.error.empty()) << wallView.error;
			ASSERT_GT(wallView.strips.size(), 1U);

			// In the view's own metres.
			const glm::dvec2 from{static_cast<double>(-origin.x) * 0.001, static_cast<double>(-origin.y) * 0.001 - lift};
			const glm::dvec2 along = glm::normalize(glm::dvec2{static_cast<double>(stop.x), static_cast<double>(stop.y)});
			glm::dvec2		 side{-along.y, along.x};
			if (side.y < 0.0) {
				side = -side;
			}
			const auto pointOf = [&](int index) {
				return from + along * (kFirstMeters + kRunMeters * index / (kSamples - 1)) + side * kAcrossMeters[static_cast<std::size_t>(index) % kAcrossMeters.size()];
			};
			std::vector<Sample> samples(kSamples);
			eachStripTriangle(wallView, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) {
				const glm::dvec2 first{corners[0].x, corners[0].y};
				const glm::dvec2 second{corners[1].x, corners[1].y};
				const glm::dvec2 third{corners[2].x, corners[2].y};
				const double	 doubled = (second.x - first.x) * (third.y - first.y) - (second.y - first.y) * (third.x - first.x);
				if (std::abs(doubled) < 1e-12) {
					return;
				}
				// Only the points between its corners along the wall can lie in it.
				double low = std::numeric_limits<double>::infinity();
				double high = -low;
				for (const glm::dvec2 corner : {first, second, third}) {
					const double run = glm::dot(corner - from, along);
					low = std::min(low, run);
					high = std::max(high, run);
				}
				const int firstIndex = std::max(0, static_cast<int>(std::floor((low - kFirstMeters) / kRunMeters * (kSamples - 1))));
				const int lastIndex = std::min(kSamples - 1, static_cast<int>(std::ceil((high - kFirstMeters) / kRunMeters * (kSamples - 1))));
				const bool ofTheBand = sameTint(corners[0].color, line);
				for (int index = firstIndex; index <= lastIndex; ++index) {
					const glm::dvec2 point = pointOf(index);
					const double	 toSecond = ((point.x - first.x) * (third.y - first.y) - (point.y - first.y) * (third.x - first.x)) / doubled;
					const double	 toThird = ((second.x - first.x) * (point.y - first.y) - (second.y - first.y) * (point.x - first.x)) / doubled;
					if (toSecond < 0.0 || toThird < 0.0 || toSecond + toThird > 1.0) {
						continue;
					}
					const double alpha = corners[0].color.a * (1.0 - toSecond - toThird) + corners[1].color.a * toSecond + corners[2].color.a * toThird;
					Sample&		 sample = samples[static_cast<std::size_t>(index)];
					if (alpha > 0.99 * line.a) {
						sample = {.wholeIsTheBand = ofTheBand, .wholeIsSomethingElse = !ofTheBand, .bandAfter = false};
					} else if (ofTheBand && alpha > 0.0) {
						sample.bandAfter = true;
					}
				}
			});
			int lineCovered = 0;
			int rampOpen = 0;
			for (std::size_t index = 0; index < samples.size(); ++index) {
				if (index % kAcrossMeters.size() == kInTheRamp) {
					rampOpen += samples[index].wholeIsSomethingElse && samples[index].bandAfter ? 0 : 1;
				} else {
					lineCovered += samples[index].wholeIsTheBand ? 0 : 1;
				}
			}
			EXPECT_EQ(lineCovered, 0) << "points of the whole band with something drawn over it";
			EXPECT_EQ(rampOpen, 0) << "points of the band's ramp with no face under it, or the face over it";
		}
	}

	// Section 8.2: everything an opening draws goes to a strip, once. A wall at an angle with a built door, a built
	// window, and a window not yet built, in both views at a level that cuts the notches (48), one that draws the
	// openings flat on the wall (16), and one where the wall is a line (8). The strips' ranges tile every chunk's
	// indices; each colour covers the area, and sums the alpha, that it does with the view held as one strip; and what
	// is drawn in an opening's colours or the blueprint's lies in its strip's own band, a stroke within its reach of it.
	// A notch's jambs lie in their strip's band as its leaf does. And an opening is sorted with its wall: where a
	// piece of an elevation, a leaf, or a jamb lies on a piece of the wall's south face, it is in no earlier strip than
	// the face's piece, and an elevation flat on the wall is drawn after the face in the strip the two share.
	TEST_F(WallViewTest, AnOpeningIsCutIntoItsWallsStrips) {
		config.walls.notchMinimumPixels = 1.0F;
		const SegmentId				  segment = wall({0, 0}, {6000, 2500});
		const construction::OpeningId door = world.addOpening(segment, 0.25F, "Door", "Wood", "Regular");
		const construction::OpeningId window = world.addOpening(segment, 0.55F, "Window", "Wood", "Regular");
		const construction::OpeningId planned = world.addOpening(segment, 0.82F, "Window", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_NE(window, construction::kInvalidOpening);
		ASSERT_NE(planned, construction::kInvalidOpening);
		ASSERT_TRUE(world.setOpeningState(door, FoundationState::Built));
		ASSERT_TRUE(world.setOpeningState(window, FoundationState::Built));
		const assets::StyleColor& glassStyle = assets::ConstructionRegistry::Get().rendering().opening.glassColor;
		const cedar::Color		  glass{glassStyle.r, glassStyle.g, glassStyle.b, glassStyle.a};
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			for (const float density : {48.0F, 16.0F, 8.0F}) {
				look = wallLook;
				pixelsPerMeter = density;
				const std::string label = std::to_string(density) + " px a metre, " + (wallLook == worldview::WallLook::ShortWalls ? "short" : "full height");
				asOneStrip = true;
				const worldview::WallView whole = view();
				asOneStrip = false;
				const worldview::WallView strips = view();
				ASSERT_TRUE(whole.error.empty()) << label << ": " << whole.error;
				ASSERT_TRUE(strips.error.empty()) << label << ": " << strips.error;
				EXPECT_TRUE(strips.warning.empty()) << label << ": " << strips.warning;
				ASSERT_EQ(whole.strips.size(), 1U) << label;
				ASSERT_GT(strips.strips.size(), 10U) << label;
				ASSERT_EQ(strips.strips.size(), cut->strips.size()) << label;

				std::vector<std::uint32_t> indicesHeld(strips.chunks.size(), 0);
				for (const worldview::WallViewStrip& held : strips.strips) {
					ASSERT_LT(held.chunk, strips.chunks.size()) << label;
					EXPECT_EQ(held.range.firstIndex, indicesHeld[held.chunk]) << label;
					indicesHeld[held.chunk] += held.range.indexCount;
				}
				for (std::size_t chunk = 0; chunk < strips.chunks.size(); ++chunk) {
					EXPECT_EQ(indicesHeld[chunk], strips.chunks[chunk].mesh.indices.size()) << label;
				}

				const ChunkTally wholeTally = tallyOf(whole);
				const ChunkTally stripsTally = tallyOf(strips);
				ASSERT_EQ(stripsTally.areaByColor.size(), wholeTally.areaByColor.size()) << label;
				for (const auto& [color, area] : wholeTally.areaByColor) {
					ASSERT_TRUE(stripsTally.areaByColor.contains(color)) << label << ": " << color[0] << "," << color[1] << "," << color[2];
					EXPECT_NEAR(stripsTally.areaByColor.at(color), area, 1e-4) << label << ": " << color[0] << "," << color[1] << "," << color[2];
					EXPECT_NEAR(stripsTally.alphaByColor.at(color), wholeTally.alphaByColor.at(color), 1e-4)
						<< label << ": " << color[0] << "," << color[1] << "," << color[2];
				}

				// Section 7.10: with every door shut, or a window named as if it were one, a chunk's strips are one range.
				for (std::size_t first = 0, past = 0; first < strips.strips.size(); first = past) {
					while (past < strips.strips.size() && strips.strips[past].chunk == strips.strips[first].chunk) {
						++past;
					}
					const auto							  run = std::span(strips.strips).subspan(first, past - first);
					std::vector<worldview::WallDrawRange> ranges;
					for (const std::unordered_set<construction::OpeningId>& open :
						 {std::unordered_set<construction::OpeningId>{}, std::unordered_set<construction::OpeningId>{window, planned}}) {
						worldview::wallDrawRanges(run, strips.doorPieces, open, ranges);
						const auto held = static_cast<std::uint32_t>(strips.chunks[strips.strips[first].chunk].mesh.indices.size());
						EXPECT_EQ(ranges, (std::vector<worldview::WallDrawRange>{{.open = false, .firstIndex = 0, .indexCount = held}})) << label;
					}
					// Open, only the ranges are others: what is drawn of the shut mesh is left in its order.
					worldview::wallDrawRanges(run, strips.doorPieces, {door}, ranges);
					EXPECT_GT(ranges.size(), 1U) << label;
					std::uint32_t drawnTo = 0;
					for (const worldview::WallDrawRange& range : ranges) {
						if (!range.open) {
							EXPECT_GE(range.firstIndex, drawnTo) << label;
							drawnTo = range.firstIndex + range.indexCount;
						}
					}
				}
				const ChunkTally wholeOpen = tallyOf(drawnWith(whole, {door}));
				const ChunkTally stripsOpen = tallyOf(drawnWith(strips, {door}));
				ASSERT_EQ(stripsOpen.areaByColor.size(), wholeOpen.areaByColor.size()) << label;
				for (const auto& [color, area] : wholeOpen.areaByColor) {
					ASSERT_TRUE(stripsOpen.areaByColor.contains(color)) << label << ": " << color[0] << "," << color[1] << "," << color[2];
					EXPECT_NEAR(stripsOpen.areaByColor.at(color), area, 1e-4) << label << ": " << color[0] << "," << color[1] << "," << color[2];
				}

				// A fill is cut on its band's edges; a stroke goes with the stretch it runs along and lies within its
				// reach of them. A line wall's door is a band along its wall, a stroke, and so is every blueprint line.
				const float reach = worldview::wallStrokeReachMeters(config, density);
				std::size_t ofTheOpenings = 0;
				std::size_t ofTheBlueprint = 0;
				eachStripTriangle(strips, [&](std::size_t strip, const std::array<DrawnVertex, 3>& corners) {
					const bool blueprint = sameTint(corners[0].color, blueprintLineColor);
					const bool opening = tonedFrom(corners[0].color, openingColor) || tonedFrom(corners[0].color, glass);
					if (!blueprint && !opening) {
						return;
					}
					++(blueprint ? ofTheBlueprint : ofTheOpenings);
					const float past = blueprint || density == 8.0F ? reach : 0.0F;
					for (const DrawnVertex& corner : corners) {
						EXPECT_GE(corner.x, cut->strips[strip].bandMinX - past) << label << ", strip " << strip;
						EXPECT_LE(corner.x, cut->strips[strip].bandMaxX + past) << label << ", strip " << strip;
					}
				});
				EXPECT_GT(ofTheOpenings, 0U) << label;
				// A line wall draws nothing of an opening not yet built (section 7.5).
				EXPECT_EQ(ofTheBlueprint > 0U, density != 8.0F) << label;

				struct Piece {
					std::size_t				   strip = 0;
					std::size_t				   drawn = 0;
					std::array<DrawnVertex, 3> corners;
				};
				const auto tonedAs = [&](float normalX, float normalY) {
					const float tone = assets::faceTone({normalX, normalY}, config);
					return cedar::Color{wallColor.r * tone, wallColor.g * tone, wallColor.b * tone, wallColor.a};
				};
				// The wall runs 6 m east and 2.5 m south: its south face looks along (-2.5, 6), and of a notch's two
				// jambs the one that shows looks along the wall.
				const cedar::Color southFace = tonedAs(-2.5F / 6.5F, 6.0F / 6.5F);
				const cedar::Color jamb = tonedAs(6.0F / 6.5F, 2.5F / 6.5F);
				// The wall's east end looks the same way: every opening lies west of x 5.5.
				const float beforeTheEnd = 5.5F - static_cast<float>(origin.x) * kMillimetre;
				ASSERT_FALSE(sameColor(southFace, jamb, 0.005F)) << label;
				std::vector<Piece> ofTheFace;
				std::vector<Piece> overTheWall;
				std::size_t		   drawn = 0;
				std::size_t		   ofTheJambs = 0;
				eachStripTriangle(strips, [&](std::size_t strip, const std::array<DrawnVertex, 3>& corners) {
					++drawn;
					const bool ofAJamb = sameColor(corners[0].color, jamb) && sameColor(corners[1].color, jamb) &&
										 sameColor(corners[2].color, jamb) && corners[0].x < beforeTheEnd;
					if (sameColor(corners[0].color, southFace) && sameColor(corners[1].color, southFace) && sameColor(corners[2].color, southFace)) {
						ofTheFace.push_back({strip, drawn, corners});
					} else if (ofAJamb || tonedFrom(corners[0].color, openingColor) || tonedFrom(corners[0].color, glass)) {
						overTheWall.push_back({strip, drawn, corners});
					}
					if (ofAJamb) {
						++ofTheJambs;
						for (const DrawnVertex& corner : corners) {
							EXPECT_GE(corner.x, cut->strips[strip].bandMinX) << label << ", strip " << strip;
							EXPECT_LE(corner.x, cut->strips[strip].bandMaxX) << label << ", strip " << strip;
						}
					}
				});
				EXPECT_EQ(ofTheJambs > 0U, density == 48.0F) << label;
				std::size_t onTheFace = 0;
				std::size_t inAnEarlierStrip = 0;
				std::size_t beforeItsFace = 0;
				for (const Piece& piece : overTheWall) {
					const float x = (piece.corners[0].x + piece.corners[1].x + piece.corners[2].x) / 3.0F;
					const float y = (piece.corners[0].y + piece.corners[1].y + piece.corners[2].y) / 3.0F;
					for (const Piece& face : ofTheFace) {
						if (holdsWithin(face.corners, x, y)) {
							++onTheFace;
							inAnEarlierStrip += piece.strip < face.strip ? 1 : 0;
							beforeItsFace += piece.strip == face.strip && piece.drawn < face.drawn ? 1 : 0;
						}
					}
				}
				EXPECT_EQ(inAnEarlierStrip, 0U) << label;
				// Flat on the wall, an elevation lies on the face whole and is drawn after it. In a cut notch the leaf
				// stands back from the face, and the wall over a head, which hides the top of it, is drawn after the
				// leaf. A line wall has no face.
				if (density == 16.0F) {
					EXPECT_GT(onTheFace, 0U) << label;
					EXPECT_EQ(beforeItsFace, 0U) << label;
				}
			}
		}
	}

	// Section 8.4 at a doorway: a door's leaf, jambs, and top are in its wall's strips, so whatever is drawn of them
	// beside a colonist sorts as the wall there does. On a wall at 0, 20, 45, and 330 degrees with a built door, in
	// both views with the notch cut (48) and flat (16), every strip that draws something of the door within a
	// colonist's width of him is anchored north of his feet when he stands his radius clear of the wall's south face
	// at the doorway, and south of them when he stands as clear of its north face. And a door's elevation drawn up
	// the screen over a wall north of its own stays in its own wall's strip: of two walls 0.5 m apart at full height
	// with a door in the southern one, nothing of the door is in the northern wall's strip, which a colonist between
	// the two draws after. With the door open nothing of the wall is drawn over the doorway's near face from the ground to
	// the head, and what is drawn beside it, its jambs and the wall over the head, sorts as the shut door did.
	TEST_F(WallViewTest, ADoorSortsWithItsWallAtTheDoorway) {
		config.walls.notchMinimumPixels = 1.0F;
		static constexpr double kColonistRadius = 0.3;
		static constexpr double kHalfWall = 0.1;
		for (const double degrees : {0.0, 20.0, 45.0, 330.0}) {
			for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
				for (const float density : {48.0F, 16.0F}) {
					look = wallLook;
					pixelsPerMeter = density;
					const double  radians = degrees * std::numbers::pi / 180.0;
					const Vec2i64 start{2000, -1000};
					const Vec2i64 end{start.x + std::llround(5000.0 * std::cos(radians)), start.y + std::llround(5000.0 * std::sin(radians))};
					world = construction::ConstructionWorld();
					const SegmentId				  segment = wall(start, end);
					const construction::OpeningId door = world.addOpening(segment, 0.5F, "Door", "Wood", "Regular");
					ASSERT_NE(door, construction::kInvalidOpening);
					ASSERT_TRUE(world.setOpeningState(door, FoundationState::Built));
					const worldview::WallView drawn = view();
					const std::string		  label = std::to_string(degrees) + " degrees, " + std::to_string(density) + " px a metre, " +
													  (wallLook == worldview::WallLook::ShortWalls ? "short" : "full height");
					ASSERT_TRUE(drawn.error.empty()) << label << ": " << drawn.error;
					// From the graph's origin, as the view's vertices and anchors are.
					const glm::dvec2 centre{
						static_cast<double>(start.x + end.x - 2 * origin.x) * 0.0005, static_cast<double>(start.y + end.y - 2 * origin.y) * 0.0005
					};
					const glm::dvec2 south{-std::sin(radians), std::cos(radians)}; // the wall's normal that points down the screen
					const glm::dvec2 southFeet = centre + south * (kHalfWall + kColonistRadius);
					const glm::dvec2 northFeet = centre - south * (kHalfWall + kColonistRadius);
					std::size_t		 besideTheSouthern = 0;
					std::size_t		 besideTheNorthern = 0;
					eachStripTriangle(drawn, [&](std::size_t strip, const std::array<DrawnVertex, 3>& corners) {
						if (!tonedFrom(corners[0].color, openingColor)) {
							return;
						}
						const double lowX = std::min({corners[0].x, corners[1].x, corners[2].x});
						const double highX = std::max({corners[0].x, corners[1].x, corners[2].x});
						const double anchor = drawn.strips[strip].range.anchorLocalY;
						if (highX >= southFeet.x - kColonistRadius && lowX <= southFeet.x + kColonistRadius) {
							++besideTheSouthern;
							EXPECT_LT(anchor, southFeet.y) << label << ", strip " << strip;
						}
						if (highX >= northFeet.x - kColonistRadius && lowX <= northFeet.x + kColonistRadius) {
							++besideTheNorthern;
							EXPECT_GT(anchor, northFeet.y) << label << ", strip " << strip;
						}
					});
					EXPECT_GT(besideTheSouthern, 0U) << label;
					EXPECT_GT(besideTheNorthern, 0U) << label;

					const worldview::WallView open = drawnWith(drawn, {door});
					const double wallHeight = static_cast<double>(assets::ConstructionRegistry::Get().constraints().wallHeightMeters);
					const double lift = wallHeight * static_cast<double>(worldview::wallLiftFor(look, config));
					const double head = wallLook == worldview::WallLook::FullHeight ? static_cast<double>(shape.notches.front().headMm) * 0.001 / wallHeight : 1.0;
					const glm::dvec2 nearFace = glm::dvec2{static_cast<double>(start.x + end.x), static_cast<double>(start.y + end.y)} * 0.0005 + south * kHalfWall;
					for (const double up : {0.05, 0.3, 0.6, 0.85}) {
						EXPECT_EQ(drawnOver(open, origin, nearFace - glm::dvec2{0.0, lift * head * up}), 0U) << label << ", " << up << " of the way to the head";
					}
					eachStripTriangle(open, [&](std::size_t strip, const std::array<DrawnVertex, 3>& corners) {
						const double middle = (static_cast<double>(corners[0].x) + corners[1].x + corners[2].x) / 3.0;
						const double anchor = open.strips[strip].range.anchorLocalY;
						if (std::abs(middle - southFeet.x) <= kColonistRadius) {
							EXPECT_LT(anchor, southFeet.y) << label << ", open, strip " << strip;
						}
						if (std::abs(middle - northFeet.x) <= kColonistRadius) {
							EXPECT_GT(anchor, northFeet.y) << label << ", open, strip " << strip;
						}
					});
				}
			}
		}

		world = construction::ConstructionWorld();
		look = worldview::WallLook::FullHeight;
		wall({0, 0}, {4000, 0});
		const SegmentId southern = wall({0, 500}, {4000, 500});
		wall({0, 0}, {0, 500});
		const construction::OpeningId door = world.addOpening(southern, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_TRUE(world.setOpeningState(door, FoundationState::Built));
		for (const float density : {48.0F, 16.0F}) {
			pixelsPerMeter = density;
			const worldview::WallView pair = view();
			ASSERT_TRUE(pair.error.empty()) << density << ": " << pair.error;
			// Ascending anchor: the northern wall, the join's band, the southern wall.
			ASSERT_EQ(pair.strips.size(), 3U) << density;
			const float			originY = static_cast<float>(origin.y) * kMillimetre;
			std::array<std::size_t, 3> ofTheDoor{};
			float				highest = std::numeric_limits<float>::max();
			eachStripTriangle(pair, [&](std::size_t strip, const std::array<DrawnVertex, 3>& corners) {
				if (tonedFrom(corners[0].color, openingColor)) {
					++ofTheDoor[strip];
					highest = std::min({highest, corners[0].y + originY, corners[1].y + originY, corners[2].y + originY});
				}
			});
			EXPECT_EQ(ofTheDoor[0], 0U) << density;
			EXPECT_EQ(ofTheDoor[1], 0U) << density;
			EXPECT_GT(ofTheDoor[2], 0U) << density;
			// The door is drawn over the northern wall's ground, which lies from y -0.1 to 0.1.
			EXPECT_LT(highest, 0.0F) << density;
		}
	}

	// The footprint's loops come as one list of edges, a loop ending where an edge returns to its start. Two blocks
	// that meet at a corner are one loop through that corner twice: written from the corner it ends there midway and
	// is cut as two loops, written from another vertex as one, and either way as the two blocks.
	TEST_F(WallViewTest, AFootprintLoopThroughItsStartVertexIsCutAsItsTwoLoops) {
		const auto shapeOf = [](const std::vector<Vec2i64>& vertices) {
			construction::WallGraphShape made;
			for (std::size_t index = 0; index < vertices.size(); ++index) {
				made.footprint.push_back({.from = vertices[index], .to = vertices[(index + 1) % vertices.size()]});
			}
			made.origin = {0, 0};
			return made;
		};
		const Vec2i64		   corner{1000, 1000};
		const assets::StripCut fromCorner = worldview::wallStripCut(
			shapeOf({corner, {0, 1000}, {0, 0}, {1000, 0}, corner, {2000, 1000}, {2000, 2000}, {1000, 2000}}), config
		);
		const assets::StripCut fromElsewhere = worldview::wallStripCut(
			shapeOf({{0, 0}, {1000, 0}, corner, {2000, 1000}, {2000, 2000}, {1000, 2000}, corner, {0, 1000}}), config
		);
		for (const assets::StripCut* made : {&fromCorner, &fromElsewhere}) {
			ASSERT_EQ(made->strips.size(), 2U);
			EXPECT_FLOAT_EQ(made->strips[0].anchorLocalY, 1.0F);
			EXPECT_FLOAT_EQ(made->strips[0].bandMaxX, 1.0F);
			EXPECT_FLOAT_EQ(made->strips[1].anchorLocalY, 2.0F);
			EXPECT_FLOAT_EQ(made->strips[1].bandMinX, 1.0F);
			EXPECT_FLOAT_EQ(made->strips[1].minY, 1.0F);
			ASSERT_EQ(made->bands.size(), 8U);
			for (const assets::StripBand& band : made->bands) {
				EXPECT_EQ(band.intervals.size(), 1U) << band.minX;
			}
		}
	}

	// The chunk limit is the 16-bit index limit.
	static_assert(worldview::kWallChunkVertexLimit == std::numeric_limits<std::uint16_t>::max());

	// A graph that cannot be held in chunks under the limit has no view at all, so it draws as bare lines, its
	// problem named. A staircase under no budget holds its vertices in one chunk: with the limit at exactly that many
	// it builds, and with the limit one under them it has no view.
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
		EXPECT_NE(wallView.error.find("drawn as bare lines"), std::string::npos) << wallView.error;
		EXPECT_NE(wallView.error.find("past the " + std::to_string(limit) + " limit"), std::string::npos) << wallView.error;
	}

	// Two Heavy walls from one vertex at a sharp angle clip into one cap a wall, and nothing else takes the top stroke: the
	// cuts' rounding along the inner edges leaves no sliver of cap to stroke as a line or a dot.
	TEST_F(WallViewTest, ClippedJoinStrokesOnlyItsCaps) {
		const cedar::Color topColor{0.0F, 1.0F, 0.0F, 1.0F};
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

	// WOR-1569: a wireframe, or walls at one height step, can stop at the end of another's in a part narrower than its
	// insets: it then stands straight, and the graph keeps its view at every level. A plan of two walls against built
	// ones shorter than their corners, and a 100 mm Heavy piece a step behind the Light wall it joins.
	TEST_F(WallViewTest, APartNarrowerThanItsInsetsStandsStraight) {
		const auto drawnAtEveryLevel = [&]() {
			for (const worldview::WallLook each : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
				look = each;
				for (const float level : {8.0F, 16.0F, 24.0F, 48.0F, 96.0F, 160.0F}) {
					pixelsPerMeter = level;
					const worldview::WallView drawn = view();
					EXPECT_TRUE(drawn.error.empty()) << level << ": " << drawn.error;
					EXPECT_FALSE(drawn.chunks.empty()) << level;
				}
			}
		};
		wall({3751, 4471}, {4000, 4500}, "Standard", FoundationState::Blueprint);
		wall({3751, 4471}, {5900, 1900}, "Heavy", FoundationState::Blueprint);
		wall({3621, 5694}, {3751, 4471}, "Standard");
		wall({4000, 4500}, {6500, 5200}, "Light");
		drawnAtEveryLevel();

		world = construction::ConstructionWorld();
		fullHeightSteps = 5;
		heightStepsOf = {
			{wall({4400, 1300}, {4300, 1297}, "Heavy", FoundationState::Blueprint), 3},
			{wall({4300, 1297}, {4636, 4403}, "Light", FoundationState::Blueprint), 4},
		};
		drawnAtEveryLevel();
	}

	// WOR-1576: only the narrow part stands straight. A Standard piece shorter than its corners and a Heavy wall running
	// north from it, part built against two built walls: the Heavy wall keeps its side strips along its whole length.
	// Standing straight, a wall that runs north to south shows no side at all.
	TEST_F(WallViewTest, WallsBesideANarrowPartKeepTheirTaper) {
		fullHeightSteps = 5;
		const SegmentId piece = wall({0, 0}, {193, -52}, "Standard", FoundationState::Blueprint);
		const SegmentId beside = wall({0, 0}, {0, -3000}, "Heavy", FoundationState::Blueprint);
		heightStepsOf = {{piece, 3}, {beside, 3}};
		wall({-3000, 0}, {0, 0}, "Light");
		wall({193, -52}, {2608, -699}, "Light");
		for (const worldview::WallLook each : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = each;
			for (const float level : {24.0F, 48.0F, 96.0F, 160.0F}) {
				pixelsPerMeter = level;
				const worldview::WallView drawn = view();
				ASSERT_TRUE(drawn.error.empty()) << level << ": " << drawn.error;
				for (const float side : {-1.0F, 1.0F}) {
					const Box strip = boxOf(drawn, faceColor(side, 0.0F));
					ASSERT_FALSE(strip.empty()) << level << ", side " << side;
					EXPECT_GT(strip.maxY - strip.minY, 2.5F) << level << ", side " << side;
				}
			}
		}
	}

	// A Heavy wall running on from a stub of itself, where a planned wall joins, is an edge both of the stub's narrow part,
	// which stands straight, and of the outline that keeps its taper. A door lying flat across its cap spans the cap as the
	// second draws it, as it does on that wall alone.
	TEST_F(WallViewTest, ADoorOnAWallBesideANarrowPartSpansItsCap) {
		config.walls.notchMinimumPixels = 100.0F;
		const auto doorTops = [&](bool besideANarrowPart) {
			world = construction::ConstructionWorld();
			const SegmentId				  doored = wall({0, -111}, {0, -3092}, "Heavy");
			const construction::OpeningId door = world.addOpening(doored, 0.5F, "Door", "Wood", "Regular");
			EXPECT_TRUE(world.setOpeningState(door, FoundationState::Built));
			if (besideANarrowPart) {
				wall({0, 0}, {0, -111}, "Heavy");
				wall({0, 0}, {-113, -741}, "Light", FoundationState::Blueprint);
			}
			std::vector<Box> tops;
			for (const float level : {24.0F, 48.0F, 96.0F, 160.0F}) {
				pixelsPerMeter = level;
				const worldview::WallView drawn = view();
				EXPECT_TRUE(drawn.error.empty()) << level << ": " << drawn.error;
				tops.push_back(reachOf(drawn, openingColor));
				EXPECT_FALSE(tops.back().empty()) << level;
				EXPECT_TRUE(reachOf(drawnWith(drawn, {door}), openingColor).empty()) << level;
			}
			return tops;
		};
		const std::vector<Box> alone = doorTops(false);
		const std::vector<Box> beside = doorTops(true);
		for (std::size_t level = 0; level < alone.size(); ++level) {
			EXPECT_NEAR(beside[level].minX, alone[level].minX, 0.002F) << level;
			EXPECT_NEAR(beside[level].maxX, alone[level].maxX, 0.002F) << level;
		}
	}

	// Whatever the tuning, an ordinary wall's cap keeps its top stroke: here a Standard wall at the widest taper, whose cap
	// is 0.02 m wide, under a 0.2 m top stroke.
	TEST_F(WallViewTest, CapKeepsItsTopStrokeAtAnyTuning) {
		const cedar::Color topColor{0.0F, 1.0F, 0.0F, 1.0F};
		config.outlineTopColor = topColor;
		config.walls.taperFraction = 0.45F;
		config.outlineTopWidthMeters = 0.2F;
		wall({0, 0}, {4000, 0});
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		EXPECT_EQ(piecesIn(wallView, topColor), 1U);
	}

	// A graph's build grows with its walls and not their square, held to counts where a clock would follow the machine.
	// A staircase of 400 walls hands the polygon booleans and the highlight's clipping about four times what one of 100
	// does; work that met the whole region for each band or face would hand them sixteen. The same with one more wall
	// 20 degrees off the last, which puts the whole region on the clipped path (section 5.3 step 4), and the same of a
	// staircase closed into a ring, whose footprint has a hole.
	//
	// The clipped path itself is not held so: a face another piece reaches is cut by a boolean against the whole
	// footprint and cap. In a zigzag whose walls all meet at 20 degrees every face is such a face, and four times the
	// walls hand the booleans about sixteen times the points, the highlight still four.
	TEST_F(WallViewTest, BuildWorkGrowsWithTheWalls) {
		const auto built = [&]() {
			const worldview::WallView wallView = view();
			EXPECT_TRUE(wallView.error.empty()) << wallView.error;
			return wallView.work;
		};
		const auto staircase = [&](int walls, bool sharpEnd) {
			world = construction::ConstructionWorld();
			Vec2i64 at{0, 0};
			for (int step = 0; step < walls; ++step) {
				const Vec2i64 next = (step % 2 == 0) ? Vec2i64{at.x + 1500, at.y} : Vec2i64{at.x, at.y + 1500};
				wall(at, next);
				at = next;
			}
			if (sharpEnd) {
				wall(at, {at.x + 513, at.y - 1410});
			}
			return built();
		};
		// East and north, west and north, west and south, east and south: a diamond that ends where it began.
		const auto ring = [&](int walls) {
			world = construction::ConstructionWorld();
			static constexpr std::array<std::array<Vec2i64, 2>, 4> kQuarters{{
				{{{1500, 0}, {0, -1500}}},
				{{{-1500, 0}, {0, -1500}}},
				{{{-1500, 0}, {0, 1500}}},
				{{{1500, 0}, {0, 1500}}},
			}};
			Vec2i64												   at{0, 0};
			for (const std::array<Vec2i64, 2>& quarter : kQuarters) {
				for (int step = 0; step < walls / 4; ++step) {
					const Vec2i64 next = at + quarter[static_cast<std::size_t>(step % 2)];
					wall(at, next);
					at = next;
				}
			}
			EXPECT_EQ(at, (Vec2i64{0, 0}));
			const worldview::WallBuildWork work = built();
			EXPECT_EQ(
				geometry::wallRegionOutlines(
					shape.geometrySegments,
					{},
					shape.bands,
					std::vector<std::size_t>(shape.segments.size(), 0),
					std::vector<std::size_t>(shape.bands.junctions.size(), 0)
				)
					.regions.front()
					.size(),
				2U
			) << "an outer loop and a hole";
			return work;
		};
		// Each wall 80 degrees off the east, up then down, so each meets the last at 20.
		const auto zigzag = [&](int walls) {
			world = construction::ConstructionWorld();
			Vec2i64 at{0, 0};
			for (int step = 0; step < walls; ++step) {
				const Vec2i64 next{at.x + 260, at.y + (step % 2 == 0 ? 1477 : -1477)};
				wall(at, next);
				at = next;
			}
			return built();
		};
		const auto expectLinear = [](const worldview::WallBuildWork& small, const worldview::WallBuildWork& large, const char* what) {
			EXPECT_GT(small.booleanPoints, 0U) << what;
			EXPECT_GT(small.highlightClips, 0U) << what;
			EXPECT_LT(large.booleanPoints, 5 * small.booleanPoints)
				<< what << ": " << small.booleanPoints << " then " << large.booleanPoints;
			EXPECT_LT(large.highlightClips, 5 * small.highlightClips)
				<< what << ": " << small.highlightClips << " then " << large.highlightClips;
		};
		expectLinear(staircase(100, false), staircase(400, false), "a staircase");
		expectLinear(staircase(100, true), staircase(400, true), "a staircase with a sharp end");
		expectLinear(ring(104), ring(416), "a ring");

		const worldview::WallBuildWork smallZigzag = zigzag(25);
		const worldview::WallBuildWork largeZigzag = zigzag(100);
		EXPECT_GT(largeZigzag.booleanPoints, 10 * smallZigzag.booleanPoints)
			<< smallZigzag.booleanPoints << " then " << largeZigzag.booleanPoints;
		EXPECT_LT(largeZigzag.booleanPoints, 17 * smallZigzag.booleanPoints)
			<< smallZigzag.booleanPoints << " then " << largeZigzag.booleanPoints;
		EXPECT_GT(smallZigzag.highlightClips, 0U);
		EXPECT_LT(largeZigzag.highlightClips, 5 * smallZigzag.highlightClips)
			<< smallZigzag.highlightClips << " then " << largeZigzag.highlightClips;
	}

	// Section 7.3's bands by their area, on caps the cut against the cap's triangles has to get right: an L, whose cap
	// is concave; a room, whose cap has a hole; and a T. Standard walls at 100 px a metre with nothing held: a cap is
	// 0.12 m wide, its band 0.03 m with its centre 0.036 m in, and a feather is 0.01 m, so a band's lines lie 0.016,
	// 0.026, 0.046, and 0.056 m in, clear, whole, whole, clear. A band ends on its neighbours' lines at the same
	// offsets, the corner's diagonal where they meet square: at 0.036 m in it is that much shorter than its cap edge
	// at a corner the cap turns out at, and that much longer at one it turns in at. Its profile is even about that
	// line, so the band's triangles cover 0.04 m times its length there, and their coverage sums to 0.03 m times it.
	// The light is from the north-west: edges facing north or west are lit.
	TEST_F(WallViewTest, HighlightAreaOnAConcaveCapAHoleAndATee) {
		pixelsPerMeter = 100.0F;
		ASSERT_FLOAT_EQ(config.walls.highlightWidthFraction, 0.25F);
		ASSERT_FLOAT_EQ(config.walls.highlightInsetFraction, 0.3F);
		ASSERT_FLOAT_EQ(config.lightAzimuthDegrees, 315.0F);
		const cedar::Color highlightColor = worldview::lighten(wallColor, config.walls.highlightLighten);
		const auto		   expectLit = [&](double litMeters, const char* what) {
			const worldview::WallView wallView = view();
			ASSERT_TRUE(wallView.error.empty()) << what << ": " << wallView.error;
			const ChunkTally tally = tallyOf(wallView);
			const auto		 band = tally.areaByColor.find({highlightColor.r, highlightColor.g, highlightColor.b});
			ASSERT_NE(band, tally.areaByColor.end()) << what;
			// A square centimetre in a fifth of a square metre and more: a strip lost, or drawn twice, is tens.
			EXPECT_NEAR(band->second, 0.04 * litMeters, 1.0e-4) << what;
			EXPECT_NEAR(tally.alphaByColor.at(band->first), 0.03 * litMeters, 1.0e-4) << what;
		};

		// An L, the corner to the north-east. Lit: the north side, cap edge 4.06 m between two corners turned out, 3.988;
		// the west end, 0.12 m, 0.048; and the east wall's west side, 2.94 m from the south end, turned out, to the
		// inner corner, turned in, 2.94.
		wall({0, 0}, {4000, 0});
		wall({4000, 0}, {4000, 3000});
		expectLit(3.988 + 0.048 + 2.94, "an L");

		// A 4 by 3 m room. Lit: the outer ring's north and west sides, 4.12 and 3.12 m between corners turned out, 4.048
		// and 3.048; and round the hole the south wall's north side and the east wall's west side, 3.88 and 2.88 m
		// between corners turned in, 3.952 and 2.952.
		world = construction::ConstructionWorld();
		wall({0, 0}, {4000, 0});
		wall({4000, 0}, {4000, 3000});
		wall({4000, 3000}, {0, 3000});
		wall({0, 3000}, {0, 0});
		expectLit(4.048 + 3.048 + 3.952 + 2.952, "a room");

		// A T, the stem to the south. Lit: the run's north side, 6 m between its two free ends, 5.928; its west end,
		// 0.048; and the stem's west side, 2.94 m from the south end, turned out, to the run, turned in, 2.94.
		world = construction::ConstructionWorld();
		wall({-3000, 0}, {0, 0});
		wall({0, 0}, {3000, 0});
		wall({0, 0}, {0, 3000});
		expectLit(5.928 + 0.048 + 2.94, "a T");
	}

	// The cull box's reach (section 9): no vertex of a view lies further from its footprint's box than the reach, and
	// up the screen the lift as well. With the shipped strokes, both held at a pixel, and with a top stroke far wider
	// than the outline, which the reach follows: the top stroke runs round the cap, and at a free end the cap reaches
	// the footprint. And at every level of `walls detailLevels`, on a room with a Light wall run into its corner at 37
	// degrees: far out every wall is a line held at a pixel, wider than the wall it stands for.
	TEST_F(WallViewTest, StrokeReachHoldsEveryVertex) {
		wall({0, 0}, {3000, 1500});
		wall({3000, 1500}, {3400, 4000}, "Light");
		const auto furthestPastTheFootprint = [&](const worldview::WallView& wallView) {
			Box footprint;
			for (const geometry::OutlineEdge& edge : shape.footprint) {
				const float x = static_cast<float>(edge.from.x - shape.origin.x) * kMillimetre;
				const float y = static_cast<float>(edge.from.y - shape.origin.y) * kMillimetre;
				footprint.minX = std::min(footprint.minX, x);
				footprint.minY = std::min(footprint.minY, y);
				footprint.maxX = std::max(footprint.maxX, x);
				footprint.maxY = std::max(footprint.maxY, y);
			}
			const float lift = worldview::wallLiftFor(worldview::WallLook::ShortWalls, config) *
							   assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
			float furthest = 0.0F;
			for (const worldview::WallViewChunk& chunk : wallView.chunks) {
				for (const cedar::Vec2 vertex : chunk.mesh.vertices) {
					furthest = std::max(
						{furthest,
						 footprint.minX - vertex.x,
						 vertex.x - footprint.maxX,
						 footprint.minY - lift - vertex.y,
						 vertex.y - footprint.maxY}
					);
				}
			}
			return furthest;
		};
		const float pixel = 1.0F / pixelsPerMeter;
		const float shippedTopWidth = config.outlineTopWidthMeters;
		for (const float topWidth : {shippedTopWidth, 0.4F}) {
			config.outlineTopWidthMeters = topWidth;
			const worldview::WallView wallView = view();
			ASSERT_TRUE(wallView.error.empty()) << wallView.error;
			const float reach = worldview::wallStrokeReachMeters(config, pixelsPerMeter);
			EXPECT_FLOAT_EQ(reach, assets::kFeatherMitreLimit * (std::max({config.outlineWidthMeters, topWidth, pixel}) + pixel) * 0.5F)
				<< topWidth;
			const float furthest = furthestPastTheFootprint(wallView);
			EXPECT_LE(furthest, reach) << topWidth;
			// The wide top stroke reaches past what the outline alone would allow.
			if (topWidth == 0.4F) {
				EXPECT_GT(furthest, assets::kFeatherMitreLimit * (std::max(config.outlineWidthMeters, pixel) + pixel) * 0.5F);
			}
		}

		config.outlineTopWidthMeters = shippedTopWidth;
		world = construction::ConstructionWorld();
		const Vec2i64 corners[] = {{15000, 1000}, {21000, 1000}, {21000, 5000}, {15000, 5000}};
		for (std::size_t corner = 0; corner < 4; ++corner) {
			wall(corners[corner], corners[(corner + 1) % 4]);
		}
		wall({15000, 5000}, {17000, 3500}, "Light");
		for (const float density : config.walls.detailLevels) {
			pixelsPerMeter = density;
			const worldview::WallView wallView = view();
			ASSERT_TRUE(wallView.error.empty()) << wallView.error;
			EXPECT_LE(furthestPastTheFootprint(wallView), worldview::wallStrokeReachMeters(config, density)) << density;
		}
	}

	// Section 7.9 on an L of two Standard walls, the corner to the north-east. Every stroke is clear along both its
	// edges: an edge of a stroke's mesh that only one triangle has is clear at both ends. And where two faces of
	// different tone share an edge, the one painted later ramps out over the other and stays on it: the east wall's lit
	// west face (held a pixel wide, 0.042 m) meets the north wall's south face at the inner corner, from the ground at
	// (3.9, 0.1) up to the cap at (3.942, -0.14) on the screen, and its ramp ends a feather out from that seam along the
	// south face's base and cap edges.
	TEST_F(WallViewTest, StrokesAndFaceSeamsAreFeathered) {
		const cedar::Color strokeColor{0.0F, 1.0F, 0.0F, 1.0F};
		config.outlineColor = strokeColor;
		config.outlineTopColor = strokeColor;
		wall({0, 0}, {4000, 0});
		wall({4000, 0}, {4000, 3000});
		const worldview::WallView wallView = view();
		ASSERT_TRUE(wallView.error.empty()) << wallView.error;
		ASSERT_EQ(wallView.chunks.size(), 1U);
		const cedar::TessellatedMesh& mesh = wallView.chunks.front().mesh;

		// Edges by where their ends are: the pieces either side of a depth strip's edge keep vertices of their own, at
		// the same place bit for bit, so an edge inside the stroke is still two triangles' and only its rim is one's.
		using Corner = std::pair<float, float>;
		struct EdgeUse {
			int	  count = 0;
			float alpha = 0.0F; // the larger of its ends'
		};
		std::map<std::pair<Corner, Corner>, EdgeUse> uses;
		for (std::size_t corner = 0; corner + 2 < mesh.indices.size(); corner += 3) {
			if (!sameTint(mesh.colors[mesh.indices[corner]], strokeColor)) {
				continue;
			}
			for (std::size_t side = 0; side < 3; ++side) {
				const std::uint16_t from = mesh.indices[corner + side];
				const std::uint16_t to = mesh.indices[corner + (side + 1) % 3];
				const Corner		first{mesh.vertices[from].x, mesh.vertices[from].y};
				const Corner		second{mesh.vertices[to].x, mesh.vertices[to].y};
				EdgeUse&			use = uses[{std::min(first, second), std::max(first, second)}];
				++use.count;
				use.alpha = std::max({use.alpha, mesh.colors[from].a, mesh.colors[to].a});
			}
		}
		ASSERT_FALSE(uses.empty());
		std::size_t outerEdges = 0;
		for (const auto& [edge, use] : uses) {
			if (use.count == 1) {
				++outerEdges;
				EXPECT_FLOAT_EQ(use.alpha, 0.0F) << edge.first.first << "," << edge.first.second << " to " << edge.second.first << "," << edge.second.second;
			}
		}
		EXPECT_GT(outerEdges, 0U);

		const cedar::Color west = faceColor(-1.0F, 0.0F);
		const double			feather = 1.0 / static_cast<double>(pixelsPerMeter);
		// The seam leans 0.042 across in 0.24 up, so a feather square to it is 0.0423 m along the level edges beside it.
		const double along = feather * std::hypot(0.042, 0.24) / 0.24;
		bool		 atTheGround = false;
		bool		 atTheCap = false;
		for (const DrawnVertex& vertex : verticesOf(wallView, origin)) {
			if (!sameTint(vertex.color, west) || vertex.color.a > 0.0F || vertex.y > 0.2F) {
				continue;
			}
			atTheGround = atTheGround || (std::abs(vertex.x - (3.9 - along)) < 0.002 && std::abs(vertex.y - 0.1) < 0.002);
			atTheCap = atTheCap || (std::abs(vertex.x - (3.942 - along)) < 0.002 && std::abs(vertex.y + 0.14) < 0.002);
		}
		EXPECT_TRUE(atTheGround);
		EXPECT_TRUE(atTheCap);
	}

	/// The highlight's triangles, each corner's colour and plan position.
	std::vector<std::array<DrawnVertex, 3>>
	trianglesIn(const worldview::WallView& wallView, Vec2i64 origin, const cedar::Color& tint) {
		std::vector<std::array<DrawnVertex, 3>> triangles;
		for (const worldview::WallViewChunk& chunk : wallView.chunks) {
			for (std::size_t corner = 0; corner + 2 < chunk.mesh.indices.size(); corner += 3) {
				if (!sameTint(chunk.mesh.colors[chunk.mesh.indices[corner]], tint)) {
					continue;
				}
				std::array<DrawnVertex, 3> triangle;
				for (std::size_t vertex = 0; vertex < 3; ++vertex) {
					const std::uint16_t index = chunk.mesh.indices[corner + vertex];
					triangle[vertex] = {
						chunk.mesh.colors[index],
						chunk.mesh.vertices[index].x + static_cast<float>(origin.x) * kMillimetre,
						chunk.mesh.vertices[index].y + static_cast<float>(origin.y) * kMillimetre,
					};
				}
				triangles.push_back(triangle);
			}
		}
		return triangles;
	}

	double doubledArea(const std::array<DrawnVertex, 3>& triangle) {
		return static_cast<double>(triangle[1].x - triangle[0].x) * static_cast<double>(triangle[2].y - triangle[0].y) -
			   static_cast<double>(triangle[1].y - triangle[0].y) * static_cast<double>(triangle[2].x - triangle[0].x);
	}

	// A Light wall at 24 px a metre has a cap 0.066 m wide (0.15 m less a face held at a pixel each side), and its
	// highlight is held at a pixel, 0.042 m, from the lit edge: whole for half a pixel in, then a ramp a pixel long, so
	// its inner line lies 0.0625 m in, further than half the cap. Across the lit free end the two mitres meet at half
	// the cap's width before that line does, so the band's inner strip is a triangle with its apex there, part of the
	// way down the ramp. Any lit edge on a narrow cap is drawn by the same rule: at a corner where two Light walls join,
	// each band's lines meet the other's on the corner's diagonal at their own offsets, so each strip runs whole to it.
	TEST_F(WallViewTest, HighlightOnANarrowCap) {
		const cedar::Color highlightColor = worldview::lighten(wallColor, config.walls.highlightLighten);
		wall({0, 0}, {0, 3000}, "Light");
		const worldview::WallView freeEnd = view();
		ASSERT_TRUE(freeEnd.error.empty()) << freeEnd.error;
		const Box cap = boxOf(freeEnd, wallColor);
		ASSERT_FALSE(cap.empty());
		ASSERT_NEAR(cap.maxX - cap.minX, 0.066F, 0.001F);
		const float capCentre = (cap.minX + cap.maxX) * 0.5F;
		const float halfWidth = (cap.maxX - cap.minX) * 0.5F;
		const float pixel = 1.0F / pixelsPerMeter;
		// The band is cut against the cap's own triangles, which leaves slivers; one under a tenth of a square
		// millimetre is not drawn (section 7.3), so no triangle drawn is under half that.
		constexpr double kNoArea = 1.0e-7;

		// The end's band: the west side's triangles all reach down the wall.
		std::size_t endTriangles = 0;
		int			turned = 0;
		DrawnVertex apex{.color = {}, .x = 0.0F, .y = cap.minY};
		for (const std::array<DrawnVertex, 3>& triangle : trianglesIn(freeEnd, origin, highlightColor)) {
			const bool atTheEnd = std::all_of(triangle.begin(), triangle.end(), [&](const DrawnVertex& vertex) {
				return vertex.y < cap.minY + halfWidth + 0.005F;
			});
			if (!atTheEnd) {
				continue;
			}
			++endTriangles;
			const double area = doubledArea(triangle);
			EXPECT_GT(std::abs(area), kNoArea) << "a triangle with no area";
			turned += area > 0.0 ? 1 : -1;
			for (const DrawnVertex& vertex : triangle) {
				EXPECT_GE(vertex.x, cap.minX - 1.0e-4F);
				EXPECT_LE(vertex.x, cap.maxX + 1.0e-4F);
				EXPECT_GE(vertex.y, cap.minY - 1.0e-4F);
				if (vertex.y > apex.y) {
					apex = vertex;
				}
			}
		}
		ASSERT_GT(endTriangles, 0U);
		EXPECT_EQ(static_cast<std::size_t>(std::abs(turned)), endTriangles) << "a triangle is turned over";
		EXPECT_NEAR(apex.x, capCentre, 0.0015F);
		EXPECT_NEAR(apex.y - cap.minY, halfWidth, 0.0015F);
		EXPECT_NEAR(apex.color.a, highlightColor.a * (1.0F - (halfWidth - pixel * 0.5F) / pixel), 0.04F);

		world = construction::ConstructionWorld();
		wall({0, 0}, {3000, 0}, "Light");
		wall({0, 0}, {0, 3000}, "Light");
		const worldview::WallView joined = view();
		ASSERT_TRUE(joined.error.empty()) << joined.error;
		const Box joinedCap = boxOf(joined, wallColor);
		ASSERT_FALSE(joinedCap.empty());
		// On the diagonal in from the lit north-west corner: the line the band is whole up to, half a pixel in, and
		// its inner line a pixel further, clear.
		bool wholeOnTheDiagonal = false;
		bool innerOnTheDiagonal = false;
		for (const std::array<DrawnVertex, 3>& triangle : trianglesIn(joined, origin, highlightColor)) {
			EXPECT_GT(std::abs(doubledArea(triangle)), kNoArea) << "a triangle with no area";
			for (const DrawnVertex& vertex : triangle) {
				const float inX = vertex.x - joinedCap.minX;
				const float inY = vertex.y - joinedCap.minY;
				wholeOnTheDiagonal =
					wholeOnTheDiagonal || (std::abs(inX - pixel * 0.5F) < 0.0015F && std::abs(inY - pixel * 0.5F) < 0.0015F &&
										   std::abs(vertex.color.a - highlightColor.a) < 0.02F);
				innerOnTheDiagonal = innerOnTheDiagonal || (std::abs(inX - pixel * 1.5F) < 0.0015F &&
															std::abs(inY - pixel * 1.5F) < 0.0015F && vertex.color.a < 0.02F);
			}
		}
		EXPECT_TRUE(wholeOnTheDiagonal);
		EXPECT_TRUE(innerOnTheDiagonal);
	}

	/// The view's triangles in a colour at any tone, as far as they are whole: how much they cover, and the box of them.
	struct Filled {
		double area = 0.0;
		Box	   box;
	};

	Filled filledIn(const worldview::WallView& wallView, Vec2i64 origin, const cedar::Color& color) {
		Filled filled;
		eachStripTriangle(wallView, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) {
			for (const DrawnVertex& corner : corners) {
				if (!tonedFrom(corner.color, color) || corner.color.a < 0.99F) {
					return;
				}
			}
			filled.area += std::abs(doubledArea(corners)) * 0.5;
			for (const DrawnVertex& corner : corners) {
				const float x = corner.x + static_cast<float>(origin.x) * kMillimetre;
				const float y = corner.y + static_cast<float>(origin.y) * kMillimetre;
				filled.box.minX = std::min(filled.box.minX, x);
				filled.box.maxX = std::max(filled.box.maxX, x);
				filled.box.minY = std::min(filled.box.minY, y);
				filled.box.maxY = std::max(filled.box.maxY, y);
			}
		});
		return filled;
	}

	/// What a colour's lines cover, each weighed by its coverage: a feathered line's is its length times its width.
	double coverageOf(const worldview::WallView& wallView, const cedar::Color& color) {
		const ChunkTally tally = tallyOf(wallView);
		const auto		 found = tally.alphaByColor.find({color.r, color.g, color.b});
		return found != tally.alphaByColor.end() ? found->second / static_cast<double>(color.a) : 0.0;
	}

	// Sections 5.6 and 7.6: a wall stands at its region's steps of the whole height. Its foot is the whole footprint
	// from the first step, and its cap is raised and inset in proportion: a Standard wall's south face is 0.24 m on the
	// screen whole (FaceWidths), 0.06 m at a quarter. What stands covers more at each step, the last step is the built
	// wall, and a wall torn down to nothing draws nothing. A built wall running down has no wireframe.
	TEST_F(WallViewTest, PartialHeight) {
		fullHeightSteps = 4;
		const SegmentId			  segment = wall({0, 0}, {4000, 0});
		const worldview::WallView built = view();
		ASSERT_TRUE(built.error.empty()) << built.error;
		double coveredBelow = 0.0;
		for (const std::uint16_t steps : {1, 2, 3, 4}) {
			heightStepsOf = {{segment, steps}};
			const worldview::WallView drawn = view();
			ASSERT_TRUE(drawn.error.empty()) << steps << ": " << drawn.error;
			const float share = static_cast<float>(steps) / 4.0F;
			const Box	south = boxOf(drawn, faceColor(0.0F, 1.0F));
			ASSERT_FALSE(south.empty()) << steps;
			EXPECT_NEAR(south.maxY, 0.1F, 0.002F) << steps;
			EXPECT_NEAR(south.maxY - south.minY, 0.24F * share, 0.002F) << steps;
			const Box cap = boxOf(drawn, wallColor);
			ASSERT_FALSE(cap.empty()) << steps;
			EXPECT_NEAR(cap.minY, -0.1F - 0.16F * share, 0.002F) << steps;
			EXPECT_NEAR(cap.maxY, 0.1F - 0.24F * share, 0.002F) << steps;
			EXPECT_NEAR(cap.minX, 0.0F, 0.002F) << steps;
			EXPECT_NEAR(cap.maxX, 4.0F, 0.002F) << steps;
			EXPECT_TRUE(reachOf(drawn, blueprintLineColor).empty()) << steps;
			const double covered = filledIn(drawn, origin, wallColor).area;
			EXPECT_GT(covered, coveredBelow + 0.1) << steps;
			coveredBelow = covered;
			if (steps == 4) {
				EXPECT_EQ(tallyOf(drawn).triangles, tallyOf(built).triangles);
				EXPECT_EQ(drawn.vertexCount, built.vertexCount);
			}
		}
		heightStepsOf = {{segment, 0}};
		const worldview::WallView gone = view();
		EXPECT_TRUE(gone.error.empty()) << gone.error;
		EXPECT_EQ(gone.vertexCount, 0U);

		// A wall at an angle has its face's top on its cap's edge at every step, though the two are each on whole
		// millimetres: the silhouette runs round both as one, and is not half as long again at the steps where a face
		// a hair short of the cap would be outlined apart from it.
		world = construction::ConstructionWorld();
		fullHeightSteps = 50;
		const SegmentId angled = wall({2000, -1000}, {5536, 2536}, "Light");
		double			outlined = 0.0;
		for (const std::uint16_t steps : {18, 19, 20, 21, 22}) {
			heightStepsOf = {{angled, steps}};
			const worldview::WallView drawn = view();
			ASSERT_TRUE(drawn.error.empty()) << steps << ": " << drawn.error;
			const double outline = coverageOf(drawn, config.outlineColor);
			ASSERT_GT(outline, 0.0) << steps;
			if (outlined > 0.0) {
				EXPECT_NEAR(outline, outlined, outlined * 0.02) << steps;
			}
			outlined = outline;
		}

		// A line wall a fifth risen, 0.5 m, in the short-wall view: its built door, whose sill is the ground, breaks the
		// band, and its built window, whose sill is over what stands, draws nothing and leaves the band whole.
		world = construction::ConstructionWorld();
		heightStepsOf.clear();
		pixelsPerMeter = 16.0F;
		const SegmentId				  light = wall({0, 0}, {4000, 0}, "Light");
		const construction::OpeningId door = world.addOpening(light, 0.25F, "Door", "Wood", "Regular");
		ASSERT_TRUE(world.setOpeningState(door, FoundationState::Built));
		const construction::OpeningId window = world.addOpening(light, 0.75F, "Window", "Wood", "Regular");
		ASSERT_TRUE(world.setOpeningState(window, FoundationState::Built));
		EXPECT_EQ(piecesIn(view(), lineColor()), 3U) << "whole, both openings break the band";
		fullHeightSteps = 5;
		heightStepsOf = {{light, 1}};
		const worldview::WallView lowLine = view();
		ASSERT_TRUE(lowLine.error.empty()) << lowLine.error;
		const assets::StyleColor& glass = assets::ConstructionRegistry::Get().rendering().opening.glassColor;
		EXPECT_EQ(piecesIn(lowLine, lineColor()), 2U);
		EXPECT_FALSE(reachOf(lowLine, openingColor).empty());
		EXPECT_TRUE(reachOf(lowLine, cedar::Color{glass.r, glass.g, glass.b, glass.a}).empty());
	}

	// Section 7.8: a blueprint wall is the lines of the wall built, and nothing filled. An east to west wall's cap is
	// drawn from y -0.26 to -0.14 and its south face down to its foot at 0.1 (FaceWidths): the wireframe is the cap's
	// outline, the foot, and the face's two ends, and between the wall's ends no line lies anywhere else. Two blueprint
	// walls round a corner are one wireframe, whatever stands of either, and it reaches as far as the two built do. A
	// wall that is a line when built is one line along its centre, where the built line is. In the full-height view the
	// built line wall stands under its line (ALineWallStandsUnderItsLineAtFullHeight), so the blueprint has, with that
	// line at the finished lift, the outline of each face the built wall shows: the foot along the ground and the line
	// up each end, with no face filled. A line two faces share, up a mitred corner, is drawn once, and an end's face
	// too narrow for two lines is one line. Part built, the wall's own line and face stand as tall as the work, inside
	// the same lines.
	TEST_F(WallViewTest, BlueprintIsTheBuiltEdges) {
		const SegmentId	  west = wall({0, 0}, {4000, 0}, "Standard", FoundationState::Blueprint);
		const float		  reach = 1.0F / pixelsPerMeter; // half a line a pixel wide, and half a pixel of feather
		const auto		  linesOnly = [&](const worldview::WallView& drawn) {
			   const std::vector<DrawnVertex> vertices = verticesOf(drawn, origin);
			   return !vertices.empty() && std::all_of(vertices.begin(), vertices.end(), [&](const DrawnVertex& vertex) {
				   return sameTint(vertex.color, blueprintLineColor);
			   });
		};
		const worldview::WallView alone = view();
		ASSERT_TRUE(alone.error.empty()) << alone.error;
		EXPECT_TRUE(linesOnly(alone));
		const Box lines = reachOf(alone, blueprintLineColor);
		ASSERT_FALSE(lines.empty());
		EXPECT_NEAR(lines.minX, 0.0F - reach, 0.002F);
		EXPECT_NEAR(lines.maxX, 4.0F + reach, 0.002F);
		EXPECT_NEAR(lines.minY, -0.26F - reach, 0.002F);
		EXPECT_NEAR(lines.maxY, 0.1F + reach, 0.002F);
		std::array<bool, 3> drawn{};
		for (const DrawnVertex& vertex : verticesOf(alone, origin)) {
			if (vertex.x < 0.2F || vertex.x > 3.8F) {
				continue;
			}
			const std::array<float, 3> edges{-0.26F, -0.14F, 0.1F};
			bool					   onAnEdge = false;
			for (std::size_t edge = 0; edge < edges.size(); ++edge) {
				if (std::abs(vertex.y - edges[edge]) <= reach + 0.001F) {
					onAnEdge = true;
					drawn[edge] = true;
				}
			}
			EXPECT_TRUE(onAnEdge) << vertex.x << ", " << vertex.y;
		}
		// The wall is one strip, so its long lines have vertices only at their ends: the three are told by their length.
		const double length = coverageOf(alone, blueprintLineColor) / static_cast<double>(1.0F / pixelsPerMeter);
		// The cap's outline, 2 * (4 + 0.12); the foot, 4; and the face's two ends, 0.24 each.
		EXPECT_NEAR(length, 8.24 + 4.0 + 0.48, 0.1);

		fullHeightSteps = 4;
		const SegmentId			  south = wall({4000, 0}, {4000, 3000}, "Standard", FoundationState::Blueprint);
		const worldview::WallView corner = view();
		ASSERT_TRUE(corner.error.empty()) << corner.error;
		EXPECT_TRUE(linesOnly(corner));
		heightStepsOf = {{south, 2}};
		const worldview::WallView risen = view();
		ASSERT_TRUE(risen.error.empty()) << risen.error;
		EXPECT_FALSE(linesOnly(risen));
		EXPECT_NEAR(coverageOf(risen, blueprintLineColor), coverageOf(corner, blueprintLineColor), 1e-4);
		heightStepsOf.clear();
		ASSERT_TRUE(world.setSegmentState(west, FoundationState::Built));
		ASSERT_TRUE(world.setSegmentState(south, FoundationState::Built));
		const worldview::WallView built = view();
		ASSERT_TRUE(built.error.empty()) << built.error;
		const Box solid = filledIn(built, origin, wallColor).box;
		const Box wire = reachOf(corner, blueprintLineColor);
		EXPECT_NEAR(wire.minX, solid.minX - reach, 0.003F);
		EXPECT_NEAR(wire.maxX, solid.maxX + reach, 0.003F);
		EXPECT_NEAR(wire.minY, solid.minY - reach, 0.003F);
		EXPECT_NEAR(wire.maxY, solid.maxY + reach, 0.003F);

		// A Light wall at 8 px a metre is a line (ALineWallIsDrawnInItsOwnWallsStrip), drawn at its top, 0.2 m up.
		world = construction::ConstructionWorld();
		fullHeightSteps = 1;
		pixelsPerMeter = 8.0F;
		wall({0, 0}, {4000, 0}, "Light", FoundationState::Blueprint);
		const worldview::WallView line = view();
		ASSERT_TRUE(line.error.empty()) << line.error;
		EXPECT_TRUE(linesOnly(line));
		const Box centre = reachOf(line, blueprintLineColor);
		EXPECT_NEAR(centre.minY, -0.2F - 1.0F / pixelsPerMeter, 0.002F);
		EXPECT_NEAR(centre.maxY, -0.2F + 1.0F / pixelsPerMeter, 0.002F);
		EXPECT_NEAR(coverageOf(line, blueprintLineColor) * static_cast<double>(pixelsPerMeter), 4.0, 0.3);

		// The same wall in the full-height view, a 0.875 m lift: the line at the lift, the foot of its south face on the
		// ground edge, y 0.075, and the two ends between them.
		look = worldview::WallLook::FullHeight;
		const float				  pixel = 1.0F / pixelsPerMeter;
		const worldview::WallView tall = view();
		ASSERT_TRUE(tall.error.empty()) << tall.error;
		EXPECT_TRUE(linesOnly(tall));
		const Box outline = reachOf(tall, blueprintLineColor);
		EXPECT_NEAR(outline.minY, -0.875F - pixel, 0.002F);
		EXPECT_NEAR(outline.maxY, 0.075F + pixel, 0.002F);
		EXPECT_NEAR(outline.minX, 0.0F - pixel, 0.002F);
		EXPECT_NEAR(outline.maxX, 4.0F + pixel, 0.002F);
		const double tallLength = coverageOf(tall, blueprintLineColor) * static_cast<double>(pixelsPerMeter);
		EXPECT_NEAR(tallLength, 4.0 + 4.0 + 2.0 * 0.875, 0.35);

		// Half built: the wall's line at half the lift over its south face, and the blueprint's lines as they were.
		const SegmentId half = shape.segments.front();
		fullHeightSteps = 4;
		heightStepsOf = {{half, 2}};
		const worldview::WallView halfBuilt = view();
		ASSERT_TRUE(halfBuilt.error.empty()) << halfBuilt.error;
		EXPECT_NEAR(coverageOf(halfBuilt, blueprintLineColor) * static_cast<double>(pixelsPerMeter), tallLength, 0.01);
		const Box band = reachOf(halfBuilt, lineColor());
		ASSERT_FALSE(band.empty());
		EXPECT_NEAR((band.minY + band.maxY) * 0.5F, -0.4375F, 0.001F);
		const Box face = reachOf(halfBuilt, faceColor(0.0F, 1.0F));
		ASSERT_FALSE(face.empty());
		EXPECT_NEAR(face.maxY, 0.075F + pixel * 0.5F, 0.001F);
		EXPECT_GT(face.minY, -0.4375F - 0.075F - pixel);
		heightStepsOf.clear();
		fullHeightSteps = 1;

		// A wall running north to south has no long face: its line, and its south end's face. That face is as wide as
		// the wall's band, 0.15 m, under two of the blueprint's lines, so it is one line up its middle, on from the
		// wall's own line down to the ground.
		world = construction::ConstructionWorld();
		wall({0, 0}, {0, 4000}, "Light", FoundationState::Blueprint);
		const worldview::WallView northSouth = view();
		ASSERT_TRUE(northSouth.error.empty()) << northSouth.error;
		EXPECT_TRUE(linesOnly(northSouth));
		EXPECT_NEAR(coverageOf(northSouth, blueprintLineColor) * static_cast<double>(pixelsPerMeter), 4.0 + 0.875, 0.2);
		const Box upright = reachOf(northSouth, blueprintLineColor);
		EXPECT_NEAR(upright.minX, -pixel, 0.002F);
		EXPECT_NEAR(upright.maxX, pixel, 0.002F);
		EXPECT_NEAR(upright.maxY, 4.0F + pixel * 0.5F, 0.07F);

		// Two walls mitred at a corner, each with a long face: four long lines of 3.162 m, the line up each far end, and
		// one line up the corner.
		world = construction::ConstructionWorld();
		wall({0, 0}, {3000, 1000}, "Light", FoundationState::Blueprint);
		wall({3000, 1000}, {6000, 0}, "Light", FoundationState::Blueprint);
		const worldview::WallView mitred = view();
		ASSERT_TRUE(mitred.error.empty()) << mitred.error;
		EXPECT_TRUE(linesOnly(mitred));
		EXPECT_NEAR(coverageOf(mitred, blueprintLineColor) * static_cast<double>(pixelsPerMeter), 4.0 * std::sqrt(10.0) + 3.0 * 0.875, 0.35);
	}

	// Section 7.8: work on a blueprint wall raises the wall inside its wireframe. At every step the wireframe is the
	// one the untouched blueprint has, the solid is what a built wall at that height draws, it lies within the
	// wireframe's reach, and the lines are drawn after it. At the last step the wall draws as a built wall does, and the
	// wireframe is gone.
	TEST_F(WallViewTest, RisingWallInsideItsWireframe) {
		fullHeightSteps = 4;
		const auto drawnAs = [&](FoundationState state, std::uint16_t steps) {
			world = construction::ConstructionWorld();
			heightStepsOf = {{wall({0, 0}, {4000, 2000}, "Standard", state), steps}};
			worldview::WallView drawn = view();
			EXPECT_TRUE(drawn.error.empty()) << steps << ": " << drawn.error;
			return drawn;
		};
		const std::array<float, 3> lineKey{blueprintLineColor.r, blueprintLineColor.g, blueprintLineColor.b};
		const worldview::WallView  planned = drawnAs(FoundationState::Blueprint, 0);
		const double			   wireframe = coverageOf(planned, blueprintLineColor);
		ASSERT_GT(wireframe, 0.0);
		EXPECT_EQ(tallyOf(planned).areaByColor.size(), 1U) << "a blueprint with no work done is lines alone";
		const Box wire = reachOf(planned, blueprintLineColor);
		for (const std::uint16_t steps : {1, 2, 3, 4}) {
			const worldview::WallView rising = drawnAs(FoundationState::Blueprint, steps);
			const worldview::WallView standing = drawnAs(FoundationState::Built, steps);
			ChunkTally				  risingTally = tallyOf(rising);
			const ChunkTally		  standingTally = tallyOf(standing);
			if (steps == 4) {
				EXPECT_FALSE(risingTally.areaByColor.contains(lineKey));
				EXPECT_EQ(rising.vertexCount, standing.vertexCount);
			} else {
				EXPECT_NEAR(coverageOf(rising, blueprintLineColor), wireframe, 1e-3) << steps;
				risingTally.areaByColor.erase(lineKey);
			}
			ASSERT_EQ(risingTally.areaByColor.size(), standingTally.areaByColor.size()) << steps;
			for (const auto& [color, area] : standingTally.areaByColor) {
				ASSERT_TRUE(risingTally.areaByColor.contains(color)) << steps;
				EXPECT_NEAR(risingTally.areaByColor.at(color), area, 1e-4) << steps;
			}
			const Box solid = filledIn(rising, origin, wallColor).box;
			ASSERT_FALSE(solid.empty()) << steps;
			EXPECT_GE(solid.minX, wire.minX) << steps;
			EXPECT_LE(solid.maxX, wire.maxX) << steps;
			EXPECT_GE(solid.minY, wire.minY) << steps;
			EXPECT_LE(solid.maxY, wire.maxY) << steps;
			// In every strip the wireframe's triangles follow everything that stands.
			std::vector<char> lined(rising.strips.size(), 0);
			std::size_t		  afterALine = 0;
			eachStripTriangle(rising, [&](std::size_t strip, const std::array<DrawnVertex, 3>& corners) {
				if (sameTint(corners[0].color, blueprintLineColor)) {
					lined[strip] = 1;
				} else {
					afterALine += lined[strip] != 0 ? 1 : 0;
				}
			});
			EXPECT_EQ(afterALine, 0U) << steps;
		}
	}

	// Sections 5.6 and 8.2: where a taller wall meets a lower one, the taller draws a step face up from the lower
	// wall's height, and in every strip the lower wall is drawn whole before anything of the taller, so the step face
	// lies over the lower cap. A wall at an angle, half of it at half height: the step is the taller wall's section
	// over the lower, standing on the seam across the wall, 0.16 m wide at its foot as the lower cap is and 0.12 m at
	// its top, and the 0.1 m between the two lifts tall; it is cut on its bands' edges as every fill is, so no strip
	// draws over the part of it another holds, and it faces away, and is not drawn, when the lower half is the
	// northern one. A low wall running south from a tall one: the tall wall's face over the join, in the tall wall's
	// colour, starts at the low wall's cap, 0.1 m up, and not at the ground.
	TEST_F(WallViewTest, AStepFaceLiesOverTheLowerCap) {
		fullHeightSteps = 4;
		const cedar::Color tall{0.8F, 0.2F, 0.2F, 1.0F};
		const cedar::Color low{0.2F, 0.2F, 0.8F, 1.0F};
		// The strips that draw the two, and the triangles of the lower drawn after one of the taller in its strip.
		struct Painted {
			std::size_t stripsWithBoth = 0;
			std::size_t outOfOrder = 0;
		};
		const auto paintedIn = [&](const worldview::WallView& drawn) {
			std::vector<char> tallDrawn(drawn.strips.size(), 0);
			std::vector<char> lowDrawn(drawn.strips.size(), 0);
			Painted			  painted;
			eachStripTriangle(drawn, [&](std::size_t strip, const std::array<DrawnVertex, 3>& corners) {
				if (tonedFrom(corners[0].color, tall)) {
					tallDrawn[strip] = 1;
				} else if (tonedFrom(corners[0].color, low)) {
					lowDrawn[strip] = 1;
					painted.outOfOrder += tallDrawn[strip] != 0 ? 1 : 0;
				}
			});
			for (std::size_t strip = 0; strip < drawn.strips.size(); ++strip) {
				painted.stripsWithBoth += tallDrawn[strip] != 0 && lowDrawn[strip] != 0 ? 1 : 0;
			}
			return painted;
		};
		const auto toned = [](const cedar::Color& color, float tone) {
			return cedar::Color{color.r * tone, color.g * tone, color.b * tone, color.a};
		};
		const float along = 1.0F / std::sqrt(5.0F);
		const float stepTone = assets::faceTone({2.0F * along, along}, config);
		const float southTone = assets::faceTone({-along, 2.0F * along}, config);
		ASSERT_GT(std::abs(stepTone - southTone), 0.01F) << "the step face is told from the wall's south face by its tone";
		ASSERT_GT(std::abs(stepTone - 1.0F), 0.01F) << "and from the cap";

		const SegmentId northern = wall({0, 0}, {3000, 1500});
		const SegmentId southern = wall({3000, 1500}, {6000, 3000});
		segmentColor = {{northern, tall}, {southern, low}};
		heightStepsOf = {{southern, 2}};
		const worldview::WallView stepped = view();
		ASSERT_TRUE(stepped.error.empty()) << stepped.error;
		const cedar::Color stepColor = toned(tall, stepTone);
		const Box		   step = boxOf(stepped, stepColor);
		ASSERT_FALSE(step.empty());
		EXPECT_NEAR(step.minX, 3.0F - 0.08F * along, 0.002F);
		EXPECT_NEAR(step.maxX, 3.0F + 0.08F * along, 0.002F);
		EXPECT_NEAR(step.maxY - step.minY, (0.08F + 0.06F) * 2.0F * along + 0.1F, 0.003F);
		std::size_t stepTriangles = 0;
		eachStripTriangle(stepped, [&](std::size_t strip, const std::array<DrawnVertex, 3>& corners) {
			if (!sameColor(corners[0].color, stepColor) || !sameColor(corners[1].color, stepColor) || !sameColor(corners[2].color, stepColor)) {
				return;
			}
			++stepTriangles;
			for (const DrawnVertex& corner : corners) {
				EXPECT_GE(corner.x, cut->strips[strip].bandMinX) << strip;
				EXPECT_LE(corner.x, cut->strips[strip].bandMaxX) << strip;
			}
		});
		EXPECT_GT(stepTriangles, 0U);
		const Painted diagonal = paintedIn(stepped);
		EXPECT_GT(diagonal.stripsWithBoth, 0U);
		EXPECT_EQ(diagonal.outOfOrder, 0U);

		heightStepsOf = {{northern, 2}};
		segmentColor = {{northern, low}, {southern, tall}};
		const worldview::WallView hidden = view();
		ASSERT_TRUE(hidden.error.empty()) << hidden.error;
		EXPECT_TRUE(boxOf(hidden, toned(tall, assets::faceTone({-2.0F * along, -along}, config))).empty());
		EXPECT_EQ(paintedIn(hidden).outOfOrder, 0U);

		world = construction::ConstructionWorld();
		const SegmentId west = wall({0, 0}, {2000, 0});
		const SegmentId east = wall({2000, 0}, {4000, 0});
		const SegmentId stem = wall({2000, 0}, {2000, 2000});
		segmentColor = {{west, tall}, {east, tall}, {stem, low}};
		heightStepsOf = {{stem, 2}};
		const worldview::WallView tee = view();
		ASSERT_TRUE(tee.error.empty()) << tee.error;
		const Painted joined = paintedIn(tee);
		EXPECT_GT(joined.stripsWithBoth, 0U);
		EXPECT_EQ(joined.outOfOrder, 0U);
		// The tall wall's south face over the stem, between x 1.9 and 2.1: a face straight up from the stem's cap at
		// the tall wall's foot, y 0.1 less the stem's 0.1 m of lift, to the tall wall's own 0.2 m.
		const cedar::Color tallSouth = toned(tall, assets::faceTone({0.0F, 1.0F}, config));
		Box				   over;
		for (const std::array<DrawnVertex, 3>& triangle : trianglesIn(tee, origin, tallSouth)) {
			const bool whole = std::all_of(triangle.begin(), triangle.end(), [&](const DrawnVertex& corner) {
				return sameColor(corner.color, tallSouth) && corner.x > 1.899F && corner.x < 2.101F;
			});
			if (!whole) {
				continue;
			}
			for (const DrawnVertex& corner : triangle) {
				over.minY = std::min(over.minY, corner.y);
				over.maxY = std::max(over.maxY, corner.y);
			}
		}
		ASSERT_LE(over.minY, over.maxY);
		EXPECT_NEAR(over.maxY, 0.0F, 0.002F);
		EXPECT_NEAR(over.minY, -0.1F, 0.002F);
	}

	// Section 7.8: on a wall that is itself a blueprint an unbuilt opening is lines in the wall's wireframe, drawn with
	// it at the wall's whole height whatever stands of the wall, and no line of it twice. The wireframe has the cap's
	// edges and the face's foot already, so a door adds its two ends across the 0.12 m cap and its two sides up the
	// 0.24 m face, and a window those, from its sill up, and the sill.
	TEST_F(WallViewTest, BlueprintOpeningIsItsOutlineOnABlueprintWall) {
		config.walls.notchMinimumPixels = 2.0F; // no notch draws at 24 px a metre
		fullHeightSteps = 4;
		const SegmentId			  segment = wall({0, 0}, {6000, 0}, "Standard", FoundationState::Blueprint);
		const worldview::WallView bare = view();
		ASSERT_NE(world.addOpening(segment, 0.3F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
		const worldview::WallView doored = view();
		ASSERT_NE(world.addOpening(segment, 0.7F, "Window", "Wood", "Regular"), construction::kInvalidOpening);
		const worldview::WallView both = view();
		ASSERT_EQ(shape.notches.size(), 2U);
		const construction::WallNotchSpec& window = shape.notches[shape.notches[0].door ? 1 : 0];
		const double					   windowWidth = static_cast<double>(std::abs(window.to.x - window.from.x)) * 0.001;
		const double					   sill = static_cast<double>(window.sillMm) * 0.001 / 2.5;
		for (const worldview::WallView* drawn : {&bare, &doored, &both}) {
			ASSERT_TRUE(drawn->error.empty()) << drawn->error;
			EXPECT_EQ(tallyOf(*drawn).areaByColor.size(), 1U) << "lines alone";
			EXPECT_FALSE(reachOf(*drawn, blueprintLineColor).empty());
		}
		const double pixel = 1.0 / static_cast<double>(pixelsPerMeter);
		const double ofTheWall = coverageOf(bare, blueprintLineColor);
		const double withTheDoor = coverageOf(doored, blueprintLineColor);
		const double withBoth = coverageOf(both, blueprintLineColor);
		EXPECT_NEAR((withTheDoor - ofTheWall) / pixel, 2.0 * 0.12 + 2.0 * 0.24, 0.05);
		EXPECT_NEAR((withBoth - withTheDoor) / pixel, 2.0 * 0.12 + 2.0 * 0.24 * (1.0 - sill) + windowWidth, 0.05);

		heightStepsOf = {{segment, 2}};
		const worldview::WallView risen = view();
		ASSERT_TRUE(risen.error.empty()) << risen.error;
		EXPECT_NEAR(coverageOf(risen, blueprintLineColor), withBoth, 1e-3);
		EXPECT_TRUE(reachOf(risen, openingColor).empty());
		EXPECT_FALSE(boxOf(risen, wallColor).empty());
	}

	/// The last whole fill drawn over a point in plan metres, and whether anything toned from `under` is drawn there too.
	struct TopFill {
		std::optional<cedar::Color> color;
		bool						overUnder = false;
	};
	TopFill topFillAt(const worldview::WallView& drawn, Vec2i64 origin, glm::dvec2 point, const cedar::Color& under) {
		const auto x = static_cast<float>(point.x - static_cast<double>(origin.x) * 0.001);
		const auto y = static_cast<float>(point.y - static_cast<double>(origin.y) * 0.001);
		TopFill	   top;
		eachStripTriangle(drawn, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) {
			const bool whole = std::all_of(corners.begin(), corners.end(), [](const DrawnVertex& corner) { return corner.color.a > 0.99F; });
			if (whole && holdsWithin(corners, x, y)) {
				top.color = corners[0].color;
				top.overUnder = top.overUnder || tonedFrom(corners[0].color, under);
			}
		});
		return top;
	}

	// Sections 7.1 and 8.4: what is nearer the viewer is over what is farther, whatever their heights. A U whose north
	// bar stands whole and whose south bar is a quarter built, the bars 0.02 m (nearer than the outline is wide), 0.1 m,
	// 0.25 m, and 0.5 m apart, square to the screen and turned, in both views, the wall that joins them at either
	// height: over the middle of the south bar's cap, which the full-height view lifts onto the north bar's face, the
	// last fill drawn is the south bar's. And three walls in one line north to south, the middle one short and the
	// lowest: the southern wall's cap, lifted past the middle wall onto the northern wall's step face, is over it.
	TEST_F(WallViewTest, ANearerWallIsOverAFartherOne) {
		fullHeightSteps = 50;
		const cedar::Color far{0.8F, 0.2F, 0.2F, 1.0F};
		const cedar::Color near{0.2F, 0.2F, 0.8F, 1.0F};
		const cedar::Color between{0.2F, 0.7F, 0.2F, 1.0F};
		const double	   wallHeight = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		std::size_t overlapped = 0;
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = wallLook;
			const double liftOf = wallHeight * static_cast<double>(worldview::wallLiftFor(look, config)) / 50.0;
			for (const float density : {24.0F, 96.0F}) {
				pixelsPerMeter = density;
				for (const double degrees : {0.0, 20.0, 301.3}) {
					const double radians = degrees * std::numbers::pi / 180.0;
					const auto	 at = [&](double along, double across) {
						  return Vec2i64{
							  std::llround(along * std::cos(radians) - across * std::sin(radians)),
							  std::llround(along * std::sin(radians) + across * std::cos(radians)),
						  };
					};
					for (const double gap : {20.0, 100.0, 250.0, 500.0}) {
						for (const bool joinerWhole : {false, true}) {
							world = construction::ConstructionWorld();
							const SegmentId north = wall(at(0.0, 0.0), at(4000.0, 0.0));
							const SegmentId joiner = wall(at(0.0, 0.0), at(0.0, gap + 200.0));
							const SegmentId south = wall(at(0.0, gap + 200.0), at(4000.0, gap + 200.0));
							segmentColor = {{north, far}, {joiner, joinerWhole ? far : near}, {south, near}};
							heightStepsOf = {{south, 13}};
							if (!joinerWhole) {
								heightStepsOf[joiner] = 13;
							}
							const worldview::WallView drawn = view();
							ASSERT_TRUE(drawn.error.empty()) << drawn.error;
							for (const double along : {1000.0, 2000.0, 3000.0}) {
								const Vec2i64	 ground = at(along, gap + 200.0);
								const glm::dvec2 onTheCap{static_cast<double>(ground.x) * 0.001, static_cast<double>(ground.y) * 0.001 - 13.0 * liftOf};
								const TopFill	 top = topFillAt(drawn, origin, onTheCap, far);
								ASSERT_TRUE(top.color.has_value()) << degrees << " degrees, " << gap << " mm, " << density << " px a metre";
								EXPECT_TRUE(sameColor(*top.color, near))
									<< "the far wall is drawn over the near one's cap: " << worldview::wallViewName(look) << ", " << degrees << " degrees, " << gap
									<< " mm apart, " << density << " px a metre, the joining wall " << (joinerWhole ? "whole" : "a quarter built") << ", "
									<< along << " mm along";
								overlapped += top.overUnder ? 1 : 0;
							}
						}
					}
				}
				// Three walls in one line, north to south: whole, a tenth built and 0.3 m long, and two thirds built.
				world = construction::ConstructionWorld();
				const SegmentId northern = wall({0, 0}, {0, 2000});
				const SegmentId middle = wall({0, 2000}, {0, 2300});
				const SegmentId southern = wall({0, 2300}, {0, 4300});
				segmentColor = {{northern, far}, {middle, between}, {southern, near}};
				heightStepsOf = {{middle, 5}, {southern, 34}};
				const worldview::WallView inLine = view();
				ASSERT_TRUE(inLine.error.empty()) << inLine.error;
				for (const double south : {2350.0, 2400.0, 3000.0}) {
					const TopFill top = topFillAt(inLine, origin, {0.0, south * 0.001 - 34.0 * liftOf}, far);
					ASSERT_TRUE(top.color.has_value()) << south;
					EXPECT_TRUE(sameColor(*top.color, near))
						<< "the northern wall is drawn over the southern one's cap: " << worldview::wallViewName(look) << ", " << density << " px a metre, " << south;
					overlapped += top.overUnder ? 1 : 0;
				}
			}
		}
		EXPECT_GT(overlapped, 0U) << "no sample lay over the far wall, so nothing was tested";
	}

	// Section 8.4: where the two rules of a strip's order contradict each other, nearer over farther still holds, in
	// the ring of regions that contradict and beside it. Walls in one line north to south, in both views, square to
	// the screen and turned, each wall its own colour: over a nearer wall's cap the last fill drawn is that wall's.
	// The chain: whole, two thirds built, a tenth built, heights falling toward the viewer, which contradicts
	// nothing, since a low near wall's cap lifts onto nothing of a far one. The ring: whole, a short low wall, and a
	// wall two thirds built, with a wall four fifths built round the side from the first joint to the third, so the
	// far wall is before the near one it is behind, the near one before the side wall it meets, and the side wall
	// before the far wall it meets. South of either, in the same strip and no part of the ring, a second pair: a wall
	// nine tenths built, a low wall 0.1 m long, shorter than a stroke's mitre reaches, and a wall three fifths
	// built, whose cap lifts onto the taller wall's step face. And a U 0.02, 0.05, and 0.3 m across, the far bar
	// whole, the side wall lower and the near bar lower still, open and closed: closed, the far bar and the second
	// side wall are one whole region that meets the near bar at the U's far end, and the first side wall is low, so
	// in the strip the three share the near bar's corner is over the far bar's step face.
	TEST_F(WallViewTest, NearerOverFartherHoldsWhereTheRulesContradict) {
		fullHeightSteps = 50;
		const cedar::Color far{0.8F, 0.2F, 0.2F, 1.0F};
		const cedar::Color low{0.2F, 0.7F, 0.2F, 1.0F};
		const cedar::Color near{0.2F, 0.2F, 0.8F, 1.0F};
		const cedar::Color side{0.8F, 0.8F, 0.1F, 1.0F};
		const cedar::Color tall{0.7F, 0.1F, 0.7F, 1.0F};
		const cedar::Color stub{0.4F, 0.5F, 0.6F, 1.0F};
		const cedar::Color last{0.1F, 0.7F, 0.8F, 1.0F};
		const double	   wallHeight = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		// A cap's own fill: its colour, or its highlight, the colour lightened alike in every channel.
		const auto capOf = [](const cedar::Color& drawn, const cedar::Color& color) {
			const float lightened = (drawn.r - color.r) / (1.0F - color.r);
			return lightened > -1e-3F && lightened < 0.5F && std::abs(drawn.g - (color.g + (1.0F - color.g) * lightened)) < 1e-3F &&
				   std::abs(drawn.b - (color.b + (1.0F - color.b) * lightened)) < 1e-3F;
		};
		const auto		   nameOf = [&](const cedar::Color& drawn) {
			for (const auto& [color, name] : std::initializer_list<std::pair<cedar::Color, const char*>>{
					 {far, "far"}, {low, "low"}, {near, "near"}, {side, "side"}, {tall, "tall"}, {stub, "stub"}, {last, "last"}}) {
				if (tonedFrom(drawn, color)) {
					return std::string(name) + (sameColor(drawn, color) ? " wall's cap" : " wall's face");
				}
			}
			return std::string("outline");
		};
		std::size_t		   overTheFarWall = 0;
		std::size_t		   overTheTallWall = 0;
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = wallLook;
			const double liftOf = wallHeight * static_cast<double>(worldview::wallLiftFor(look, config)) / 50.0;
			for (const float density : {24.0F, 96.0F}) {
				pixelsPerMeter = density;
				for (const double degrees : {0.0, 20.0, 45.0, 301.3}) {
					const double radians = degrees * std::numbers::pi / 180.0;
					const auto	 at = [&](double east, double south) {
						  return Vec2i64{
							  std::llround(east * std::cos(radians) - south * std::sin(radians)),
							  std::llround(east * std::sin(radians) + south * std::cos(radians)),
						  };
					};
					// The last fill over a wall's cap, `steps` up from a point of its ground.
					const auto overTheCap = [&](const worldview::WallView& drawn, double east, double south, double steps, const cedar::Color& under) {
						const Vec2i64 ground = at(east, south);
						return topFillAt(
							drawn, origin, {static_cast<double>(ground.x) * 0.001, static_cast<double>(ground.y) * 0.001 - steps * liftOf}, under
						);
					};
					const auto where = [&](const char* plan, double length, double from) {
						return std::string(plan) + ": " + worldview::wallViewName(look) + ", " + std::to_string(degrees) + " degrees, " +
							   std::to_string(density) + " px a metre, the low wall " + std::to_string(length) + " mm, " + std::to_string(from) + " mm in";
					};
					for (const bool ringed : {false, true}) {
						// A wall that leaves the first joint at a slant trims the low wall past 100 mm of it.
						for (const double lowLength : {ringed ? 250.0 : 100.0, ringed ? 400.0 : 300.0}) {
							world = construction::ConstructionWorld();
							const double	firstJoint = 2000.0;
							const double	secondJoint = firstJoint + lowLength;
							const double	thirdJoint = secondJoint + 2000.0;
							const double	fourthJoint = thirdJoint + 2000.0;
							const double	fifthJoint = fourthJoint + 100.0;
							const SegmentId northern = wall(at(0.0, 0.0), at(0.0, firstJoint));
							const SegmentId between = wall(at(0.0, firstJoint), at(0.0, secondJoint));
							const SegmentId southern = wall(at(0.0, secondJoint), at(0.0, thirdJoint));
							const SegmentId taller = wall(at(0.0, thirdJoint), at(0.0, fourthJoint));
							const SegmentId shortStub = wall(at(0.0, fourthJoint), at(0.0, fifthJoint));
							const SegmentId southernmost = wall(at(0.0, fifthJoint), at(0.0, fifthJoint + 2000.0));
							segmentColor = {{northern, far}, {between, low}, {southern, near}, {taller, tall}, {shortStub, stub}, {southernmost, last}};
							heightStepsOf = {{taller, 45}, {shortStub, 3}, {southernmost, 30}};
							const double nearSteps = ringed ? 34.0 : 5.0;
							if (ringed) {
								const SegmentId out = wall(at(0.0, firstJoint), at(2000.0, (firstJoint + thirdJoint) * 0.5));
								const SegmentId back = wall(at(2000.0, (firstJoint + thirdJoint) * 0.5), at(0.0, thirdJoint));
								segmentColor[out] = side;
								segmentColor[back] = side;
								heightStepsOf[out] = 40;
								heightStepsOf[back] = 40;
								heightStepsOf[between] = 5;
								heightStepsOf[southern] = 34;
							} else {
								heightStepsOf[between] = 34;
								heightStepsOf[southern] = 5;
							}
							const worldview::WallView drawn = view();
							ASSERT_TRUE(drawn.error.empty()) << drawn.error;
							for (const double from : {150.0, 250.0, 400.0}) {
								const TopFill onTheNear = overTheCap(drawn, 23.0, secondJoint + from, nearSteps, far);
								ASSERT_TRUE(onTheNear.color.has_value()) << where(ringed ? "ring" : "chain", lowLength, from);
								EXPECT_TRUE(capOf(*onTheNear.color, near))
									<< "the " << nameOf(*onTheNear.color) << " is drawn over the near wall's cap, " << where(ringed ? "ring" : "chain", lowLength, from);
								overTheFarWall += onTheNear.overUnder ? 1 : 0;
								const TopFill onTheLast = overTheCap(drawn, 23.0, fifthJoint + from, 30.0, tall);
								ASSERT_TRUE(onTheLast.color.has_value()) << where(ringed ? "ring" : "chain", lowLength, from);
								EXPECT_TRUE(capOf(*onTheLast.color, last))
									<< "the " << nameOf(*onTheLast.color) << " is drawn over the last wall's cap, " << where(ringed ? "ring" : "chain", lowLength, from);
								overTheTallWall += onTheLast.overUnder ? 1 : 0;
							}
						}
					}
					for (const bool closed : {false, true}) {
						for (const double gap : {20.0, 50.0, 300.0}) {
							for (const std::uint16_t nearSteps : {std::uint16_t{5}, std::uint16_t{13}}) {
								world = construction::ConstructionWorld();
								const double	southBar = gap + 200.0;
								const SegmentId north = wall(at(0.0, 0.0), at(3000.0, 0.0));
								const SegmentId west = wall(at(0.0, 0.0), at(0.0, southBar));
								const SegmentId south = wall(at(0.0, southBar), at(3000.0, southBar));
								segmentColor = {{north, far}, {west, side}, {south, near}};
								heightStepsOf = {{west, 34}, {south, nearSteps}};
								if (closed) {
									const SegmentId east = wall(at(3000.0, 0.0), at(3000.0, southBar));
									segmentColor[east] = far;
									heightStepsOf[west] = 3;
								}
								const worldview::WallView drawn = view();
								ASSERT_TRUE(drawn.error.empty()) << drawn.error;
								if (closed && degrees == 0.0) {
									// In the strip the three walls share, the near bar's corner past the low side wall.
									const TopFill top = overTheCap(drawn, 23.0, southBar + 50.0, static_cast<double>(nearSteps), far);
									ASSERT_TRUE(top.color.has_value()) << where("closed U", gap, 23.0);
									EXPECT_TRUE(capOf(*top.color, near))
										<< "the " << nameOf(*top.color) << " is drawn over the near bar's corner, " << where("closed U", gap, 23.0)
										<< ", the near bar " << nearSteps << " steps";
									overTheFarWall += top.overUnder ? 1 : 0;
								}
								// Turned, the side wall's end is nearer than the near bar beside it and rightly over it there.
								for (const double east : {150.0, 250.0, 1000.0, 2000.0}) {
									if (degrees != 0.0 && east < 1000.0) {
										continue;
									}
									for (const double across : {-60.0, 7.0, 60.0}) {
										const TopFill top = overTheCap(drawn, east, southBar + across, static_cast<double>(nearSteps), far);
										ASSERT_TRUE(top.color.has_value()) << where(closed ? "closed U" : "U", gap, east);
										EXPECT_TRUE(capOf(*top.color, near))
											<< "the " << nameOf(*top.color) << " is drawn over the near bar's cap, " << where(closed ? "closed U" : "U", gap, east) << ", "
											<< across << " mm across, the near bar " << nearSteps << " steps";
										overTheFarWall += top.overUnder ? 1 : 0;
									}
								}
							}
						}
					}
				}
			}
		}
		EXPECT_GT(overTheFarWall, 0U) << "no sample lay over the far wall, so nothing was tested";
		EXPECT_GT(overTheTallWall, 0U) << "no sample lay over the taller wall, so nothing was tested";
	}

	// Sections 7.1 and 8.2: a wireframe's lines are over the wall rising inside them wherever the two cross, in every
	// strip, so a line is one tone along its whole length and never under the wall's dark stroke in one strip and over
	// it in the next. Walls at an angle, half built, alone and with a door and a window, in both views: no fill or
	// stroke of what stands is drawn after a piece of the line it lies over.
	TEST_F(WallViewTest, AWireframeIsOverItsRisingWall) {
		fullHeightSteps = 50;
		struct Drawn {
			std::array<DrawnVertex, 3> corners;
			bool					   line = false;
		};
		std::size_t lines = 0;
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			for (const float density : {24.0F, 48.0F, 96.0F}) {
				for (const double degrees : {45.0, 301.3, 100.0}) {
					for (const bool openings : {false, true}) {
						look = wallLook;
						pixelsPerMeter = density;
						world = construction::ConstructionWorld();
						const double	radians = degrees * std::numbers::pi / 180.0;
						const SegmentId segment = wall(
							{0, 0}, {std::llround(5000.0 * std::cos(radians)), std::llround(5000.0 * std::sin(radians))}, "Standard", FoundationState::Blueprint
						);
						if (openings) {
							ASSERT_NE(world.addOpening(segment, 0.3F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
							ASSERT_NE(world.addOpening(segment, 0.7F, "Window", "Wood", "Regular"), construction::kInvalidOpening);
						}
						heightStepsOf = {{segment, 25}};
						const worldview::WallView drawn = view();
						ASSERT_TRUE(drawn.error.empty()) << drawn.error;
						std::vector<Drawn> inOrder;
						eachStripTriangle(drawn, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) {
							inOrder.push_back({.corners = corners, .line = sameTint(corners[0].color, blueprintLineColor)});
						});
						std::size_t under = 0;
						for (std::size_t index = 0; index < inOrder.size(); ++index) {
							const std::array<DrawnVertex, 3>& piece = inOrder[index].corners;
							// The line's core: its feather thins to nothing and says nothing of what is over it.
							if (!inOrder[index].line ||
								!std::all_of(piece.begin(), piece.end(), [&](const DrawnVertex& corner) { return corner.color.a > blueprintLineColor.a - 0.01F; })) {
								continue;
							}
							++lines;
							const float x = (piece[0].x + piece[1].x + piece[2].x) / 3.0F;
							const float y = (piece[0].y + piece[1].y + piece[2].y) / 3.0F;
							for (std::size_t later = index + 1; later < inOrder.size(); ++later) {
								const std::array<DrawnVertex, 3>& over = inOrder[later].corners;
								if (!inOrder[later].line &&
									std::all_of(over.begin(), over.end(), [](const DrawnVertex& corner) { return corner.color.a > 0.5F; }) &&
									holdsWithin(over, x, y)) {
									++under;
									break;
								}
							}
						}
						EXPECT_EQ(under, 0U) << "pieces of the line under the wall: " << worldview::wallViewName(look) << ", " << density << " px a metre, "
											 << degrees << " degrees" << (openings ? ", with openings" : "");
					}
				}
			}
		}
		EXPECT_GT(lines, 0U);
	}

	// Section 8.1: a rising wall some millimetres off north to south shows its wireframe whole, though its side stands in
	// strips a millimetre or two wide. Across the wall each quarter millimetre, no fill or stroke is over a line.
	TEST_F(WallViewTest, AWallRisingAHairOffSquareShowsItsWireframe) {
		fullHeightSteps = 50;
		pixelsPerMeter = 160.0F;
		for (const std::int64_t lean : {-6, -3, 0, 2, 7}) {
			world = {};
			heightStepsOf = {{wall({0, 0}, {lean, 9000}, "Standard", FoundationState::Blueprint), 25}};
			const worldview::WallView drawn = view();
			ASSERT_TRUE(drawn.error.empty()) << drawn.error;
			const float y = 4.5F - static_cast<float>(origin.y) * kMillimetre;
			int			lines = 0;
			int			hidden = 0;
			for (int step = -640; step <= 640; ++step) {
				const float x = (static_cast<float>(step) * 0.25F + 0.1F - static_cast<float>(origin.x)) * kMillimetre;
				bool		line = false;
				bool		covered = false;
				eachStripTriangle(drawn, [&](std::size_t, const std::array<DrawnVertex, 3>& piece) {
					if (!holdsWithin(piece, x, y)) {
						return;
					}
					if (sameTint(piece[0].color, blueprintLineColor)) {
						line = true;
						covered = false;
					} else if (std::all_of(piece.begin(), piece.end(), [](const DrawnVertex& corner) { return corner.color.a > 0.5F; })) {
						covered = line;
					}
				});
				lines += line ? 1 : 0;
				hidden += covered ? 1 : 0;
			}
			EXPECT_GT(lines, 100) << lean << " mm";
			EXPECT_EQ(hidden, 0) << lean << " mm";
		}
	}

	// Section 7.8: where blueprint walls that are lines meet, the joint is the line's own tone. The line is not
	// opaque, so one band run on over another would show as a darker patch. A corner, a tee, a crossing, a closed room,
	// a corner of two thicknesses, a tee at an angle, and a wall drawn onto the middle of another (which splits it
	// there, so the two are one wireframe), far out: no pixel is under more of the line than the line's own opacity,
	// over the whole drawing in the short-wall view, where a line wall's wireframe is its line alone, and round each
	// joint at the lift in the full-height view, where lines of other edges cross elsewhere.
	TEST_F(WallViewTest, BlueprintLinesMeetAtTheLinesOwnTone) {
		pixelsPerMeter = 8.0F;
		enum class Plan : std::uint8_t { Corner, Tee, Crossing, Room, UnlikeCorner, SlantedTee, OntoTheMiddle };
		const double wallHeight = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = wallLook;
			const double lift = wallHeight * static_cast<double>(worldview::wallLiftFor(look, config));
			for (const Plan plan : {Plan::Corner, Plan::Tee, Plan::Crossing, Plan::Room, Plan::UnlikeCorner, Plan::SlantedTee, Plan::OntoTheMiddle}) {
				world = construction::ConstructionWorld();
				const auto blueprint = [&](Vec2i64 from, Vec2i64 to, const char* thickness = "Standard") {
					return wall(from, to, thickness, FoundationState::Blueprint);
				};
				std::vector<glm::dvec2> joints{{2.0, 0.0}};
				switch (plan) {
					case Plan::Corner:
						blueprint({0, 0}, {4000, 0});
						blueprint({4000, 0}, {4000, 3000});
						joints = {{4.0, 0.0}};
						break;
					case Plan::Tee:
						blueprint({0, 0}, {2000, 0});
						blueprint({2000, 0}, {4000, 0});
						blueprint({2000, 0}, {2000, 3000});
						break;
					case Plan::Crossing:
						blueprint({0, 0}, {2000, 0});
						blueprint({2000, 0}, {4000, 0});
						blueprint({2000, 0}, {2000, 3000});
						blueprint({2000, 0}, {2000, -3000});
						break;
					case Plan::Room:
						blueprint({0, 0}, {4000, 0});
						blueprint({4000, 0}, {4000, 3000});
						blueprint({4000, 3000}, {0, 3000});
						blueprint({0, 3000}, {0, 0});
						joints = {{0.0, 0.0}, {4.0, 0.0}, {4.0, 3.0}, {0.0, 3.0}};
						break;
					case Plan::UnlikeCorner:
						blueprint({0, 0}, {4000, 0}, "Light");
						blueprint({4000, 0}, {4000, 3000});
						joints = {{4.0, 0.0}};
						break;
					case Plan::SlantedTee:
						blueprint({0, 0}, {2000, 0});
						blueprint({2000, 0}, {4000, 0});
						blueprint({2000, 0}, {3500, 2600});
						break;
					case Plan::OntoTheMiddle:
						blueprint({0, 0}, {4000, 0});
						blueprint({2000, 0}, {2000, 3000});
						break;
				}
				const worldview::WallView drawn = view();
				ASSERT_TRUE(drawn.error.empty()) << drawn.error;
				if (plan == Plan::OntoTheMiddle) {
					EXPECT_EQ(shape.segments.size(), 3U) << "the wall drawn onto is two walls that meet the third at its end";
				}
				const float originX = static_cast<float>(origin.x) * kMillimetre;
				const float originY = static_cast<float>(origin.y) * kMillimetre;
				// The line's coverage at each point of a grid, eight points to a pixel's side, over the plan and the lift.
				constexpr int	   kPerPixel = 8;
				const float		   step = 1.0F / pixelsPerMeter / kPerPixel;
				constexpr float	   kWest = -0.5F;
				constexpr float	   kNorth = -3.5F;
				const int		   columns = static_cast<int>(std::ceil(5.0F / step));
				const int		   rows = static_cast<int>(std::ceil(7.0F / step));
				std::vector<float> coverage(static_cast<std::size_t>(columns) * rows, 0.0F);
				eachStripTriangle(drawn, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) {
					if (!sameTint(corners[0].color, blueprintLineColor)) {
						return;
					}
					const glm::dvec2 first{corners[0].x + originX, corners[0].y + originY};
					const glm::dvec2 second{corners[1].x + originX, corners[1].y + originY};
					const glm::dvec2 third{corners[2].x + originX, corners[2].y + originY};
					const double	 doubled = (second.x - first.x) * (third.y - first.y) - (second.y - first.y) * (third.x - first.x);
					if (std::abs(doubled) < 1e-12) {
						return;
					}
					const auto column = [&](double x) { return std::clamp(static_cast<int>(std::floor((x - kWest) / step)), 0, columns - 1); };
					const auto row = [&](double y) { return std::clamp(static_cast<int>(std::floor((y - kNorth) / step)), 0, rows - 1); };
					for (int down = row(std::min({first.y, second.y, third.y})); down <= row(std::max({first.y, second.y, third.y})); ++down) {
						for (int across = column(std::min({first.x, second.x, third.x})); across <= column(std::max({first.x, second.x, third.x})); ++across) {
							const glm::dvec2 point{kWest + (across + 0.5) * step, kNorth + (down + 0.5) * step};
							const double	 toSecond = ((point.x - first.x) * (third.y - first.y) - (point.y - first.y) * (third.x - first.x)) / doubled;
							const double	 toThird = ((second.x - first.x) * (point.y - first.y) - (second.y - first.y) * (point.x - first.x)) / doubled;
							if (toSecond < 0.0 || toThird < 0.0 || toSecond + toThird > 1.0) {
								continue;
							}
							const double alpha =
								corners[0].color.a * (1.0 - toSecond - toThird) + corners[1].color.a * toSecond + corners[2].color.a * toThird;
							coverage[static_cast<std::size_t>(down) * columns + across] += static_cast<float>(alpha);
						}
					}
				});
				// The most of the line over any pixel: the mean over a pixel's box, wherever the box lies.
				const auto mostOver = [&](float west, float north, float east, float south) {
					float	   most = 0.0F;
					glm::dvec2 where{};
					for (int down = 0; down + kPerPixel <= rows; ++down) {
						for (int across = 0; across + kPerPixel <= columns; ++across) {
							const float x = kWest + (static_cast<float>(across) + kPerPixel * 0.5F) * step;
							const float y = kNorth + (static_cast<float>(down) + kPerPixel * 0.5F) * step;
							if (x < west || x > east || y < north || y > south) {
								continue;
							}
							float sum = 0.0F;
							for (int inDown = 0; inDown < kPerPixel; ++inDown) {
								for (int inAcross = 0; inAcross < kPerPixel; ++inAcross) {
									sum += coverage[static_cast<std::size_t>(down + inDown) * columns + across + inAcross];
								}
							}
							if (sum / (kPerPixel * kPerPixel) > most) {
								most = sum / (kPerPixel * kPerPixel);
								where = {x, y};
							}
						}
					}
					return std::pair{most, where};
				};
				EXPECT_GT(mostOver(-1e9F, -1e9F, 1e9F, 1e9F).first, 0.5F * blueprintLineColor.a);
				const float limit = blueprintLineColor.a * 1.03F;
				if (look == worldview::WallLook::ShortWalls) {
					const auto [most, where] = mostOver(-1e9F, -1e9F, 1e9F, 1e9F);
					EXPECT_LE(most, limit) << "short, plan " << static_cast<int>(plan) << ", at " << where.x << ", " << where.y;
				} else {
					for (const glm::dvec2 joint : joints) {
						const auto x = static_cast<float>(joint.x);
						const auto y = static_cast<float>(joint.y - lift);
						const auto [most, where] = mostOver(x - 0.3F, y - 0.3F, x + 0.3F, y + 0.3F);
						EXPECT_LE(most, limit) << "full, plan " << static_cast<int>(plan) << ", the joint at " << joint.x << ", " << joint.y << ", at "
											   << where.x << ", " << where.y;
					}
				}
			}
		}
	}

	// Sections 5.6, 7.8, and 8.2 as work goes on, on walls at an angle, in both views, at a level that cuts notches.
	// Walls under work round a corner, at a crossing, and in line at two thicknesses, the joining walls half as far
	// along; three in one line, the middle one short, and a U whose bars stand 0.05 m apart, each wall lower than the
	// one before, the last a tenth as far along; a wall under work with a door and a window; and a built wall with
	// both being torn down. At each step, two
	// of them neighbours: the view builds, the strips tile every chunk and cover what the uncut view covers in each
	// colour, and what stands measures no less than at the step before but for 5.6's bound a metre of outline. A
	// blueprint with no work done is its wireframe alone, and the wireframe is the same at every step after; at the
	// last step it draws what the walls built draw. A wall torn down draws no wireframe, and nothing at step 0. The
	// lists below are a part of the whole, which is too many views for this suite and is run by widening them when
	// this code changes: every step, 0, 20, 45, 90, and 301.3 degrees, the three thicknesses, 8, 16, 24, 48, and 96
	// px a metre, and every plan. The whole asserts what the part does.
	TEST_F(WallViewTest, AWallRisesAndFallsInItsStrips) {
		static constexpr std::array kSteps{0, 1, 18, 19, 50};
		static constexpr std::array kDegrees{301.3};
		static constexpr std::array kThicknesses{"Standard"};
		static constexpr std::array kDensities{48.0F};
		enum class Plan : std::uint8_t {
			Alone,
			Corner,
			Tee,
			Crossing,
			InLineUnlike,
			DescendingChain,
			NarrowU,
			Openings,
			TornDown,
			TornDownOpenings,
			AcrossASeam
		};
		static constexpr std::array kPlans{Plan::Corner,  Plan::Crossing,		  Plan::InLineUnlike, Plan::DescendingChain,
										   Plan::NarrowU, Plan::Openings, Plan::TornDownOpenings, Plan::AcrossASeam};
		fullHeightSteps = 50;
		const assets::StyleColor& glassStyle = assets::ConstructionRegistry::Get().rendering().opening.glassColor;
		const cedar::Color		  glass{glassStyle.r, glassStyle.g, glassStyle.b, glassStyle.a};
		const std::array<float, 3> lineKey{blueprintLineColor.r, blueprintLineColor.g, blueprintLineColor.b};

		struct Laid {
			std::vector<SegmentId> leading; // at the step
			std::vector<SegmentId> joining; // half as far along
			std::vector<SegmentId> trailing; // a tenth as far along
		};
		const auto lay = [&](Plan plan, double degrees, const std::string& thickness, FoundationState state) {
			world = construction::ConstructionWorld();
			const double radians = degrees * std::numbers::pi / 180.0;
			const auto	 at = [&](double along, double across) {
				  return Vec2i64{
					  2000 + std::llround(along * std::cos(radians) - across * std::sin(radians)),
					  -1000 + std::llround(along * std::sin(radians) + across * std::cos(radians)),
				  };
			};
			Laid laid;
			if (plan == Plan::AcrossASeam) {
				// Section 5.7: two walls in one line on two foundations, their ends a seam closure apart.
				const double inset = static_cast<double>(assets::ConstructionRegistry::Get().getThicknessPreset("Wood", thickness)->halfThicknessMm + 2);
				const construction::FoundationId first = foundation({at(0.0, -1500.0), at(2600.0, -1500.0), at(2600.0, 1500.0), at(0.0, 1500.0)});
				const construction::FoundationId second = foundation({at(2600.0, -1500.0), at(5200.0, -1500.0), at(5200.0, 1500.0), at(2600.0, 1500.0)});
				laid.leading = {wallOn(first, at(400.0, 0.0), at(2600.0 - inset, 0.0), thickness, state)};
				laid.joining = {wallOn(second, at(2600.0 + inset, 0.0), at(4800.0, 0.0), thickness, state)};
				return laid;
			}
			if (plan == Plan::Tee || plan == Plan::Crossing) {
				laid.leading = {wall(at(0.0, 0.0), at(2500.0, 0.0), thickness, state), wall(at(2500.0, 0.0), at(5000.0, 0.0), thickness, state)};
				laid.joining = {wall(at(2500.0, 0.0), at(2500.0, 3000.0), thickness, state)};
				if (plan == Plan::Crossing) {
					laid.joining.push_back(wall(at(2500.0, 0.0), at(2500.0, -3000.0), thickness, state));
				}
				return laid;
			}
			if (plan == Plan::InLineUnlike) {
				// Two walls in one line, of two thicknesses and two heights.
				const std::string other = thickness == "Standard" ? "Heavy" : thickness == "Heavy" ? "Light" : "Standard";
				laid.leading = {wall(at(0.0, 0.0), at(2500.0, 0.0), thickness, state)};
				laid.joining = {wall(at(2500.0, 0.0), at(5000.0, 0.0), other, state)};
				return laid;
			}
			if (plan == Plan::DescendingChain) {
				laid.leading = {wall(at(0.0, 0.0), at(2500.0, 0.0), thickness, state)};
				laid.joining = {wall(at(2500.0, 0.0), at(2800.0, 0.0), thickness, state)};
				laid.trailing = {wall(at(2800.0, 0.0), at(5300.0, 0.0), thickness, state)};
				return laid;
			}
			laid.leading = {wall(at(0.0, 0.0), at(5000.0, 0.0), thickness, state)};
			if (plan == Plan::NarrowU) {
				const double apart =
					static_cast<double>(construction::wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), config.walls.taperFraction).front().geometrySegments.front().halfThicknessMm) * 2.0 +
					50.0;
				laid.joining = {wall(at(0.0, 0.0), at(0.0, apart), thickness, state)};
				laid.trailing = {wall(at(0.0, apart), at(5000.0, apart), thickness, state)};
			}
			if (plan == Plan::Corner) {
				laid.joining = {wall(at(5000.0, 0.0), at(5000.0, 3000.0), thickness, state)};
			}
			if (plan == Plan::Openings || plan == Plan::TornDownOpenings) {
				for (const auto& [share, type] : {std::pair{0.3F, "Door"}, std::pair{0.7F, "Window"}}) {
					const construction::OpeningId opening = world.addOpening(laid.leading.front(), share, type, "Wood", "Regular");
					EXPECT_NE(opening, construction::kInvalidOpening);
					if (plan == Plan::TornDownOpenings) {
						EXPECT_TRUE(world.setOpeningState(opening, FoundationState::Built));
					}
				}
			}
			return laid;
		};
		// What stands: the whole triangles in a wall's, an opening's, or the glass's colour at any tone, or in a line
		// wall's colour, whole being the colour's own opacity (the glass is not opaque). Whether any of it is a line
		// wall's.
		struct Standing {
			double area = 0.0;
			bool   lines = false;
		};
		const auto standingIn = [&](const worldview::WallView& drawn) {
			Standing standing;
			eachStripTriangle(drawn, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) {
				bool line = true;
				for (const DrawnVertex& corner : corners) {
					line = line && sameTint(corner.color, lineColor());
					const float whole = tonedFrom(corner.color, glass) ? glass.a : 1.0F;
					if (corner.color.a < 0.99F * whole || sameTint(corner.color, blueprintLineColor) ||
						!(line || tonedFrom(corner.color, wallColor) || tonedFrom(corner.color, openingColor) || tonedFrom(corner.color, glass))) {
						return;
					}
				}
				standing.area += std::abs(doubledArea(corners)) * 0.5;
				standing.lines = standing.lines || line;
			});
			return standing;
		};
		// Section 5.6: what stands measures no less at a step than at the one before, but for the whole millimetres its
		// inset is held to: under a millimetre along the outline.
		constexpr double kShrinkMetersOfOutline = 0.001;
		struct Counts {
			std::size_t views = 0;
			std::size_t failed = 0;
			std::size_t notTiled = 0;
			std::size_t notCoveredOnce = 0;
			double		largestShrinkOfOutline = 0.0; // square metres a metre of the graph's outline
			std::size_t shrankPastTheLines = 0;
			std::size_t filledWithNoWork = 0;
			std::size_t wireframeMoved = 0;
			std::size_t wireframeOnATeardown = 0;
			std::size_t lastStepNotBuilt = 0;
		};
		Counts counts;
		for (const Plan plan : kPlans) {
			const bool tornDown = plan == Plan::TornDown || plan == Plan::TornDownOpenings;
			for (const double degrees : kDegrees) {
				for (const char* const thickness : kThicknesses) {
					for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
						for (const float density : kDensities) {
							look = wallLook;
							pixelsPerMeter = density;
							heightStepsOf.clear();
							lay(plan, degrees, thickness, FoundationState::Built);
							const worldview::WallView built = view();
							const ChunkTally		  builtTally = tallyOf(built);
							const Laid				  laid = lay(plan, degrees, thickness, tornDown ? FoundationState::Built : FoundationState::Blueprint);
							Standing				  standingBelow;
							double					  wireframe = 0.0;
							// The outline is no shorter than twice each wall's length and thickness.
							double outlineMeters = 0.0;
							double widestLine = 0.0;
							for (const geometry::WallSegment& segment : shape.geometrySegments) {
								const double thicknessMeters = static_cast<double>(segment.halfThicknessMm) * 0.002;
								const glm::dvec2 run{static_cast<double>(segment.b.x - segment.a.x), static_cast<double>(segment.b.y - segment.a.y)};
								outlineMeters += 2.0 * (glm::length(run) * 0.001 + thicknessMeters);
								widestLine = std::max({widestLine, thicknessMeters, static_cast<double>(config.outlineMinimumPixels / density) + 0.001});
							}
							for (const int steps : kSteps) {
								for (const SegmentId segment : laid.leading) {
									heightStepsOf[segment] = static_cast<std::uint16_t>(steps);
								}
								for (const SegmentId segment : laid.joining) {
									heightStepsOf[segment] = static_cast<std::uint16_t>(steps == 50 ? 50 : steps / 2);
								}
								for (const SegmentId segment : laid.trailing) {
									heightStepsOf[segment] = static_cast<std::uint16_t>(steps == 50 ? 50 : steps / 10);
								}
								asOneStrip = true;
								const worldview::WallView whole = view();
								asOneStrip = false;
								const worldview::WallView strips = view();
								++counts.views;
								if (!whole.error.empty() || !strips.error.empty()) {
									++counts.failed;
									continue;
								}
								std::vector<std::uint32_t> held(strips.chunks.size(), 0);
								bool					   tiled = true;
								for (const worldview::WallViewStrip& strip : strips.strips) {
									tiled = tiled && (strip.range.indexCount == 0 || (strip.chunk < held.size() && strip.range.firstIndex == held[strip.chunk]));
									if (strip.chunk < held.size()) {
										held[strip.chunk] += strip.range.indexCount;
									}
								}
								for (std::size_t chunk = 0; chunk < held.size(); ++chunk) {
									tiled = tiled && held[chunk] == strips.chunks[chunk].mesh.indices.size();
								}
								counts.notTiled += tiled ? 0 : 1;
								const ChunkTally wholeTally = tallyOf(whole);
								const ChunkTally stripsTally = tallyOf(strips);
								bool			 once = wholeTally.areaByColor.size() == stripsTally.areaByColor.size();
								for (const auto& [color, area] : wholeTally.areaByColor) {
									const auto found = stripsTally.areaByColor.find(color);
									once = once && found != stripsTally.areaByColor.end() && std::abs(found->second - area) <= 1e-4 &&
										   std::abs(stripsTally.alphaByColor.at(color) - wholeTally.alphaByColor.at(color)) <= 1e-4;
								}
								counts.notCoveredOnce += once ? 0 : 1;
								const Standing standing = standingIn(strips);
								const double   shrink = standingBelow.area - standing.area;
								if (!standingBelow.lines) {
									counts.largestShrinkOfOutline = std::max(counts.largestShrinkOfOutline, shrink / outlineMeters);
								} else {
									// Lines of two heights are cut square across each other where they meet, and at the last
									// step, at one height, are cut to each other: each meeting gives up what was drawn twice,
									// under a line's width squared.
									const double twice = steps == 50 ? static_cast<double>(shape.geometrySegments.size()) * widestLine * widestLine : 0.0;
									counts.shrankPastTheLines += shrink > kShrinkMetersOfOutline * outlineMeters + twice ? 1 : 0;
								}
								standingBelow = standing;
								const double lines = coverageOf(strips, blueprintLineColor);
								if (tornDown) {
									counts.wireframeOnATeardown += lines > 0.0 ? 1 : 0;
									counts.filledWithNoWork += steps == 0 && strips.vertexCount != 0 ? 1 : 0;
								} else if (steps == 0) {
									wireframe = lines;
									counts.filledWithNoWork += standing.area > 0.0 || !(lines > 0.0) ? 1 : 0;
								} else if (steps < 50) {
									counts.wireframeMoved += std::abs(lines - wireframe) > 1e-3 ? 1 : 0;
								}
								if (steps == 50) {
									// With an opening not yet built, a built wall draws the opening's lines too.
									bool same = strips.vertexCount == built.vertexCount && stripsTally.triangles == builtTally.triangles;
									for (const auto& [color, area] : builtTally.areaByColor) {
										const auto found = stripsTally.areaByColor.find(color);
										same = same && found != stripsTally.areaByColor.end() && std::abs(found->second - area) <= 1e-4;
									}
									same = same && (plan == Plan::Openings || !stripsTally.areaByColor.contains(lineKey));
									counts.lastStepNotBuilt += same ? 0 : 1;
								}
							}
						}
					}
				}
			}
		}
		EXPECT_EQ(counts.views, kPlans.size() * kDegrees.size() * kThicknesses.size() * 2 * kDensities.size() * kSteps.size());
		EXPECT_EQ(counts.failed, 0U);
		EXPECT_EQ(counts.notTiled, 0U);
		EXPECT_EQ(counts.notCoveredOnce, 0U);
		EXPECT_LE(counts.largestShrinkOfOutline, kShrinkMetersOfOutline);
		EXPECT_EQ(counts.shrankPastTheLines, 0U);
		EXPECT_EQ(counts.filledWithNoWork, 0U);
		EXPECT_EQ(counts.wireframeMoved, 0U);
		EXPECT_EQ(counts.wireframeOnATeardown, 0U);
		EXPECT_EQ(counts.lastStepNotBuilt, 0U);
	}

	// Section 5.7: 4 m square foundations in a frame turned about its origin, each walled flush on the sides named
	// (0 south, 1 east, 2 north, 3 west, in the frame): a wall's centre line a half thickness and 2 mm in from the edge.
	class WallSeamViewTest : public WallViewTest {
	  protected:
		static constexpr double kSide = 4000.0;
		static constexpr double kInset = 102.0; // a Standard wall's

		[[nodiscard]] Vec2i64 at(double along, double across) const {
			const double radians = degrees * std::numbers::pi / 180.0;
			return {
				std::llround(10000.0 + along * std::cos(radians) - across * std::sin(radians)),
				std::llround(10000.0 + along * std::sin(radians) + across * std::cos(radians))
			};
		}

		construction::FoundationId floored(double left, double bottom) {
			return foundation({at(left, bottom), at(left + kSide, bottom), at(left + kSide, bottom + kSide), at(left, bottom + kSide)});
		}

		std::vector<SegmentId> walled(
			double left, double bottom, std::initializer_list<int> sides, FoundationState state = FoundationState::Built, const std::string& thickness = "Standard"
		) {
			const construction::FoundationId host = floored(left, bottom);
			const double inset = static_cast<double>(assets::ConstructionRegistry::Get().getThicknessPreset("Wood", thickness)->halfThicknessMm + 2);
			const std::array<Vec2i64, 4> corners{
				at(left + inset, bottom + inset),
				at(left + kSide - inset, bottom + inset),
				at(left + kSide - inset, bottom + kSide - inset),
				at(left + inset, bottom + kSide - inset)
			};
			std::vector<SegmentId> made;
			for (const int side : sides) {
				made.push_back(wallOn(host, corners[static_cast<std::size_t>(side)], corners[static_cast<std::size_t>(side + 1) % 4], thickness, state));
			}
			return made;
		}

		/// How high a wall of `steps` is drawn, in metres up the screen.
		[[nodiscard]] double liftOf(std::uint16_t steps) const {
			return static_cast<double>(worldview::wallLiftFor(look, config)) *
				   static_cast<double>(assets::ConstructionRegistry::Get().constraints().wallHeightMeters) * static_cast<double>(steps) /
				   static_cast<double>(fullHeightSteps);
		}

		/// The frame's point at `liftMeters` up, in the view's own metres.
		[[nodiscard]] glm::dvec2 drawnAt(double along, double across, double liftMeters) const {
			const double radians = degrees * std::numbers::pi / 180.0;
			return {
				(10000.0 + along * std::cos(radians) - across * std::sin(radians) - static_cast<double>(origin.x)) * 0.001,
				(10000.0 + along * std::sin(radians) + across * std::cos(radians) - static_cast<double>(origin.y)) * 0.001 - liftMeters
			};
		}

		/// What is drawn over the frame's point at `liftMeters` up: whether a cap is (a triangle in the wall's own
		/// colour), and whether a line of the outline is. Five points within 4 mm are read, since one may lie on the
		/// edge two triangles share, which holds for neither: the cap is over four of them, an outline over any.
		struct Over {
			bool cap = false;
			bool outline = false;
			bool line = false; // a wall drawn as a line is over four of them
			bool wire = false; // a blueprint's line is over four of them
		};
		[[nodiscard]] Over overPoint(const worldview::WallView& drawn, double along, double across, double liftMeters) const {
			static constexpr std::array<std::array<double, 2>, 5> kProbes{{{0.0, 0.0}, {3.1, 2.3}, {-2.3, 3.1}, {2.3, -3.1}, {-3.1, -2.3}}};
			std::array<bool, 5> capped{};
			std::array<bool, 5> lined{};
			std::array<bool, 5> wired{};
			Over				over;
			eachStripTriangle(drawn, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) {
				const auto all = [&](const cedar::Color& color) {
					return std::all_of(corners.begin(), corners.end(), [&](const DrawnVertex& corner) { return sameTint(corner.color, color); });
				};
				const bool cap = all(wallColor) && corners[0].color.a > 0.99F;
				const bool outline = all(config.outlineColor) || all(config.outlineTopColor);
				const bool line = all(lineColor()) && corners[0].color.a > 0.99F;
				const bool wire = all(blueprintLineColor);
				if (!cap && !outline && !line && !wire) {
					return;
				}
				for (std::size_t probe = 0; probe < kProbes.size(); ++probe) {
					const glm::dvec2 point = drawnAt(along + kProbes[probe][0], across + kProbes[probe][1], liftMeters);
					if (holdsWithin(corners, static_cast<float>(point.x), static_cast<float>(point.y))) {
						capped[probe] = capped[probe] || cap;
						lined[probe] = lined[probe] || line;
						wired[probe] = wired[probe] || wire;
						over.outline = over.outline || outline;
					}
				}
			});
			over.cap = std::count(capped.begin(), capped.end(), true) >= 4;
			over.line = std::count(lined.begin(), lined.end(), true) >= 4;
			over.wire = std::count(wired.begin(), wired.end(), true) >= 4;
			return over;
		}

		double degrees = 0.0;
	};

	// Two foundations side by side, each walled on its three sides away from the seam: the south walls end 204 mm
	// apart across it. The ground between the ends is cap as the walls are, with no line of the outline across it.
	TEST_F(WallSeamViewTest, WallsEndToEndAcrossASeamAreOneWall) {
		walled(0.0, 0.0, {3, 0, 2});
		walled(kSide, 0.0, {0, 1, 2});
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = wallLook;
			const worldview::WallView drawn = view();
			ASSERT_TRUE(drawn.error.empty()) << drawn.error;
			EXPECT_EQ(shape.segments.size(), 6U) << "the walls of both foundations are one graph";
			for (const double along : {kSide - 60.0, kSide, kSide + 60.0}) {
				const Over over = overPoint(drawn, along, kInset, liftOf(1));
				EXPECT_TRUE(over.cap) << along;
				EXPECT_FALSE(over.outline) << along;
			}
			pixelsPerMeter = 8.0F;
			const worldview::WallView farOut = view();
			ASSERT_TRUE(farOut.error.empty()) << farOut.error;
			for (const double along : {kSide - 60.0, kSide, kSide + 60.0}) {
				EXPECT_TRUE(overPoint(farOut, along, kInset, liftOf(1)).line) << along << ": far out the two lines are one";
			}
			pixelsPerMeter = 24.0F;
		}
	}

	// The left foundation walled all round, the right on its three other sides: the right's south wall ends 104 mm
	// short of the face of the left's east wall. That ground is cap, with no line across it or along the face there.
	// Far out, where the walls are lines, the south wall's line runs on over that ground to the east wall's, which is
	// the older wall and has no end there to draw it from.
	TEST_F(WallSeamViewTest, AWallEndingAgainstAWallAcrossASeamJoinsIt) {
		walled(0.0, 0.0, {0, 1, 2, 3});
		walled(kSide, 0.0, {0, 1, 2});
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = wallLook;
			pixelsPerMeter = 24.0F;
			const worldview::WallView drawn = view();
			ASSERT_TRUE(drawn.error.empty()) << drawn.error;
			EXPECT_EQ(shape.segments.size(), 7U);
			for (const double along : {kSide - 10.0, kSide + 50.0, kSide + 95.0}) {
				const Over over = overPoint(drawn, along, kInset, liftOf(1));
				EXPECT_TRUE(over.cap) << along;
				EXPECT_FALSE(over.outline) << along;
			}
			pixelsPerMeter = 8.0F;
			const worldview::WallView farOut = view();
			ASSERT_TRUE(farOut.error.empty()) << farOut.error;
			for (const double along : {kSide + 20.0, kSide + 50.0, kSide + 80.0}) {
				EXPECT_TRUE(overPoint(farOut, along, kInset, liftOf(1)).line) << along;
			}
		}
	}

	// Both walled all round: their walls on the seam stand back to back, 4 mm apart. One cap runs over the two, with no
	// line down the seam between them.
	TEST_F(WallSeamViewTest, WallsBackToBackAcrossASeamAreOneWall) {
		walled(0.0, 0.0, {0, 1, 2, 3});
		walled(kSide, 0.0, {0, 1, 2, 3});
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = wallLook;
			const worldview::WallView drawn = view();
			ASSERT_TRUE(drawn.error.empty()) << drawn.error;
			EXPECT_EQ(shape.segments.size(), 8U);
			for (const double across : {1000.0, 2000.0, 3000.0}) {
				for (const double along : {kSide - 30.0, kSide, kSide + 30.0}) {
					const Over over = overPoint(drawn, along, across, liftOf(1));
					EXPECT_TRUE(over.cap) << along << ", " << across;
					EXPECT_FALSE(over.outline) << along << ", " << across;
				}
			}
		}
	}

	// Line walls of one region that share no end, far out in the full-height view: two sets of lines, which are
	// painted nearer over farther where their drawings overlap, as two walls are.
	//
	// A seam closure makes two such sets: two rooms back to back at an angle, their walls lines. The two walls on the
	// seam share a depth strip along their whole length: between the two lines nothing of the farther room is painted
	// after the nearer wall's band, and nothing of it over the nearer room's south face beside the seam. Painted in
	// the order of the walls' indices, the face colour under the farther wall's band lay over the nearer band's edge,
	// a ladder of dark pixels down the divider, and the farther wall's face lay over the nearer room's front face.
	//
	// So does a standing wall with no seam anywhere: two Light walls 0.6 m apart joined at one end by a Heavy one, at
	// 16 px a metre, where a Light wall is a line and the Heavy one stands between them. Those two sets share no
	// strip where they overlap on the screen: with no fill between them each Light wall is an interval of its own in
	// every band beside the Heavy wall, and the strips' own order, by anchor, puts the nearer over the farther as it
	// did before there were sets. The nearer line and its face are over the farther wall's face whichever of the two
	// was built first, there and at 2, 4, and 8 px a metre, where the Heavy wall is a line too and the three are one
	// set.
	TEST_F(WallSeamViewTest, LinesThatShareNoEndArePaintedNearerOverFarther) {
		look = worldview::WallLook::FullHeight;
		const cedar::Color leftColor{0.70F, 0.50F, 0.30F, 1.0F};
		const cedar::Color rightColor{0.30F, 0.50F, 0.70F, 1.0F};
		const auto		   ofRoom = [&](const cedar::Color& drawn, const cedar::Color& room) {
			const float		   mix = config.walls.lineOutlineMix;
			const cedar::Color line{
				room.r + (config.outlineColor.r - room.r) * mix, room.g + (config.outlineColor.g - room.g) * mix,
				room.b + (config.outlineColor.b - room.b) * mix, room.a
			};
			return sameTint(drawn, line, 1e-3F) || tonedFrom(drawn, room);
		};
		// How opaque a triangle is over a point, none where it does not hold the point.
		const auto alphaOver = [](const std::array<DrawnVertex, 3>& corners, glm::dvec2 point) -> std::optional<double> {
			const glm::dvec2 first{corners[0].x, corners[0].y};
			const glm::dvec2 second{corners[1].x, corners[1].y};
			const glm::dvec2 third{corners[2].x, corners[2].y};
			const double	 doubled = (second.x - first.x) * (third.y - first.y) - (second.y - first.y) * (third.x - first.x);
			if (std::abs(doubled) < 1e-12) {
				return std::nullopt;
			}
			const double toSecond = ((point.x - first.x) * (third.y - first.y) - (point.y - first.y) * (third.x - first.x)) / doubled;
			const double toThird = ((second.x - first.x) * (point.y - first.y) - (second.y - first.y) * (point.x - first.x)) / doubled;
			if (toSecond < 0.0 || toThird < 0.0 || toSecond + toThird > 1.0) {
				return std::nullopt;
			}
			return corners[0].color.a * (1.0 - toSecond - toThird) + corners[1].color.a * toSecond + corners[2].color.a * toThird;
		};
		// Over each point, whether the nearer colour's walls paint it, whether the farther's do, and whether the
		// farther's do after the nearer's have; and how many points both paint within one strip.
		struct Painted {
			std::vector<std::uint8_t> nearer;
			std::vector<std::uint8_t> farther;
			std::string				  fartherOver; // the points, by index
			std::size_t				  inOneStrip = 0;
		};
		const auto paintedOver = [&](const worldview::WallView& drawn, const std::vector<glm::dvec2>& points, const cedar::Color& nearer, const cedar::Color& farther) {
			static constexpr double kSeen = 0.05; // less of a ramp than this over a point is not seen there
			Painted painted{.nearer = std::vector<std::uint8_t>(points.size(), 0), .farther = std::vector<std::uint8_t>(points.size(), 0)};
			std::vector<std::uint8_t>		   over(points.size(), 0);
			std::vector<std::set<std::size_t>> nearerStrips(points.size());
			std::vector<std::set<std::size_t>> fartherStrips(points.size());
			eachStripTriangle(drawn, [&](std::size_t strip, const std::array<DrawnVertex, 3>& corners) {
				const bool ofNearer = ofRoom(corners[0].color, nearer);
				if (!ofNearer && !ofRoom(corners[0].color, farther)) {
					return;
				}
				for (std::size_t index = 0; index < points.size(); ++index) {
					const std::optional<double> alpha = alphaOver(corners, points[index]);
					if (!alpha.has_value() || *alpha <= kSeen) {
						continue;
					}
					(ofNearer ? nearerStrips : fartherStrips)[index].insert(strip);
					if (ofNearer) {
						painted.nearer[index] = 1;
					} else {
						painted.farther[index] = 1;
						over[index] = painted.nearer[index];
					}
				}
			});
			for (std::size_t index = 0; index < points.size(); ++index) {
				if (over[index] != 0) {
					painted.fartherOver += " " + std::to_string(index);
				}
				painted.inOneStrip += std::any_of(nearerStrips[index].begin(), nearerStrips[index].end(), [&](std::size_t strip) {
					return fartherStrips[index].contains(strip);
				}) ? 1 : 0;
			}
			return painted;
		};
		const auto bothOver = [](const Painted& painted, std::size_t from, std::size_t to) {
			std::size_t both = 0;
			for (std::size_t index = from; index < to; ++index) {
				both += painted.nearer[index] != 0 && painted.farther[index] != 0 ? 1 : 0;
			}
			return both;
		};

		for (const double turned : {-61.3, -28.7, -10.0, 10.0, 28.7, 61.3}) {
			for (const float density : {2.0F, 4.0F, 8.0F}) { // the levels a Standard wall is a line at
				SCOPED_TRACE(testing::Message() << "back to back, " << turned << " degrees, " << density << " px a metre");
				degrees = turned;
				pixelsPerMeter = density;
				world = construction::ConstructionWorld();
				segmentColor.clear();
				for (const SegmentId wall : walled(0.0, 0.0, {0, 1, 2, 3})) {
					segmentColor[wall] = leftColor;
				}
				for (const SegmentId wall : walled(kSide, 0.0, {0, 1, 2, 3})) {
					segmentColor[wall] = rightColor;
				}
				const worldview::WallView drawn = view();
				ASSERT_TRUE(drawn.error.empty()) << drawn.error;
				ASSERT_EQ(shape.segments.size(), 8U);
				// The right room is along the frame's first axis from the left, and nearer where that axis runs down the screen.
				const bool			rightIsNearer = std::sin(turned * std::numbers::pi / 180.0) > 0.0;
				std::vector<glm::dvec2> points;
				// Between the two lines, at the height their bands are drawn.
				for (const double across : {800.0, 1400.0, 2000.0, 2600.0, 3200.0}) {
					for (const double along : {-60.0, -30.0, 0.0, 30.0, 60.0}) {
						points.push_back(drawnAt(kSide + along, across, liftOf(1)));
					}
				}
				const std::size_t betweenTheLines = points.size();
				// On the nearer room's south face beside the seam, part of the way up it.
				for (const double beside : {60.0, 150.0, 240.0}) {
					for (const double share : {0.25, 0.5, 0.75}) {
						points.push_back(drawnAt(rightIsNearer ? kSide + 2.0 + beside : kSide - 2.0 - beside, kSide - 2.0, liftOf(1) * share));
					}
				}
				const Painted painted = paintedOver(drawn, points, rightIsNearer ? rightColor : leftColor, rightIsNearer ? leftColor : rightColor);
				EXPECT_GE(bothOver(painted, 0, betweenTheLines), betweenTheLines / 2) << "points between the lines that both rooms paint";
				EXPECT_GE(painted.inOneStrip, betweenTheLines / 2) << "points both rooms paint within one strip";
				EXPECT_EQ(std::count(painted.nearer.begin() + static_cast<std::ptrdiff_t>(betweenTheLines), painted.nearer.end(), 1), 9)
					<< "points on the nearer room's south face";
				EXPECT_EQ(painted.fartherOver, "") << "points with the farther room painted over the nearer";
			}
		}

		// No seam: one foundation, a Light wall, a Heavy wall 0.6 m long from its east end, and a Light wall back from
		// there, the second Light wall the nearer. Either Light wall is built first.
		const cedar::Color heavyColor{0.40F, 0.70F, 0.40F, 1.0F};
		for (const double turned : {-28.7, 0.0, 28.7}) {
			for (const float density : {2.0F, 4.0F, 8.0F, 16.0F}) {
				for (const bool nearerFirst : {false, true}) {
					SCOPED_TRACE(
						testing::Message() << "no seam, " << turned << " degrees, " << density << " px a metre, the " << (nearerFirst ? "nearer" : "farther")
										   << " wall built first"
					);
					static constexpr double kFarther = 1500.0;
					static constexpr double kNearer = 2100.0;
					degrees = turned;
					pixelsPerMeter = density;
					world = construction::ConstructionWorld();
					segmentColor.clear();
					const construction::FoundationId host = floored(0.0, 0.0);
					const double					 first = nearerFirst ? kNearer : kFarther;
					const double					 second = nearerFirst ? kFarther : kNearer;
					const SegmentId					 firstWall = wallOn(host, at(500.0, first), at(3000.0, first), "Light");
					const SegmentId					 joining = wallOn(host, at(3000.0, first), at(3000.0, second), "Heavy");
					const SegmentId					 secondWall = wallOn(host, at(3000.0, second), at(500.0, second), "Light");
					const cedar::Color& nearer = leftColor;
					const cedar::Color& farther = rightColor;
					segmentColor = {{firstWall, nearerFirst ? nearer : farther}, {joining, heavyColor}, {secondWall, nearerFirst ? farther : nearer}};
					const worldview::WallView drawn = view();
					ASSERT_TRUE(drawn.error.empty()) << drawn.error;
					ASSERT_EQ(shape.segments.size(), 3U);
					ASSERT_TRUE(shape.fills.empty());
					// The Heavy wall stands at 16 px a metre and is a line below: only a wall that stands has a cap, whole
					// triangles in its own colour untoned.
					std::size_t capTriangles = 0;
					eachStripTriangle(drawn, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) {
						capTriangles += std::all_of(corners.begin(), corners.end(), [&](const DrawnVertex& corner) {
							return sameTint(corner.color, heavyColor) && corner.color.a > 0.99F;
						}) ? 1 : 0;
					});
					const bool heavyStands = density >= 16.0F;
					ASSERT_EQ(capTriangles > 0, heavyStands);
					std::vector<glm::dvec2> points;
					// On the nearer wall's line, which is drawn over the farther wall's face.
					for (const double along : {900.0, 1400.0, 1900.0, 2400.0}) {
						for (const double across : {-40.0, 0.0, 40.0}) {
							points.push_back(drawnAt(along, kNearer + across, liftOf(1)));
						}
					}
					const std::size_t onTheLine = points.size();
					// On the nearer wall's face under its line, where the farther wall's face is behind it.
					for (const double along : {900.0, 1400.0, 1900.0, 2400.0}) {
						for (const double share : {0.85, 0.95}) {
							points.push_back(drawnAt(along, kNearer + 75.0, liftOf(1) * share));
						}
					}
					const Painted painted = paintedOver(drawn, points, nearer, farther);
					EXPECT_EQ(painted.inOneStrip, 0U) << "points both walls paint within one strip";
					EXPECT_EQ(bothOver(painted, 0, onTheLine), onTheLine) << "points on the nearer line that both walls paint";
					EXPECT_EQ(bothOver(painted, onTheLine, points.size()), points.size() - onTheLine) << "points on the nearer face that both walls paint";
					EXPECT_EQ(painted.fartherOver, "") << "points with the farther wall painted over the nearer";
				}
			}
		}
	}

	// A seam end whose point to run on to lies behind its wall's own end and off its line, which no closure gives today.
	// The turn back to it is past what a mitre allows, so the line makes none and ends at its wall's end: nothing is
	// drawn further out than with the seam ends as the sim gave them. A turn the limit allows is made, and its corner
	// stays as near. Mitred with no limit, the corner of the face at a turn a hair short of a half turn stood hundreds
	// of half widths out.
	TEST_F(WallSeamViewTest, ALineMakesNoTurnPastTheMitreLimit) {
		walled(0.0, 0.0, {0, 1, 2, 3});
		walled(kSide, 0.0, {0, 1, 2});
		pixelsPerMeter = 8.0F;
		struct Box {
			float minX = std::numeric_limits<float>::max();
			float maxX = std::numeric_limits<float>::lowest();
			float minY = std::numeric_limits<float>::max();
			float maxY = std::numeric_limits<float>::lowest();
		};
		const auto boxOf = [](const worldview::WallView& drawn) {
			Box box;
			eachStripTriangle(drawn, [&](std::size_t, const std::array<DrawnVertex, 3>& corners) {
				for (const DrawnVertex& corner : corners) {
					box.minX = std::min(box.minX, corner.x);
					box.maxX = std::max(box.maxX, corner.x);
					box.minY = std::min(box.minY, corner.y);
					box.maxY = std::max(box.maxY, corner.y);
				}
			});
			return box;
		};
		// How far behind the end along the wall, and how far off its line, in millimetres.
		static constexpr std::array<std::array<double, 2>, 5> kBehind{{{1000.0, 3.0}, {1000.0, -3.0}, {1.0e6, 2.5}, {0.0, 30.0}, {40.0, 30.0}}};
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = wallLook;
			reshape = nullptr;
			const worldview::WallView asGiven = view();
			ASSERT_TRUE(asGiven.error.empty()) << asGiven.error;
			ASSERT_EQ(shape.seamEnds.size(), 2U);
			const Box given = boxOf(asGiven);
			for (const std::array<double, 2>& behind : kBehind) {
				SCOPED_TRACE(testing::Message() << behind[0] << " mm behind, " << behind[1] << " mm off the line");
				reshape = [&](construction::WallGraphShape& changed) {
					for (construction::WallSeamEnd& end : changed.seamEnds) {
						const geometry::WallSegment& wall = changed.geometrySegments[end.segment];
						const Vec2i64				 from = end.atB ? wall.b : wall.a;
						const Vec2i64				 other = end.atB ? wall.a : wall.b;
						const glm::dvec2 back = glm::normalize(glm::dvec2{static_cast<double>(other.x - from.x), static_cast<double>(other.y - from.y)});
						end.reachTo = {
							from.x + std::llround(back.x * behind[0] - back.y * behind[1]), from.y + std::llround(back.y * behind[0] + back.x * behind[1])
						};
					}
				};
				const worldview::WallView drawn = view();
				ASSERT_TRUE(drawn.error.empty()) << drawn.error;
				const Box box = boxOf(drawn);
				static constexpr float kWithin = 0.001F;
				EXPECT_GE(box.minX, given.minX - kWithin);
				EXPECT_LE(box.maxX, given.maxX + kWithin);
				EXPECT_GE(box.minY, given.minY - kWithin);
				EXPECT_LE(box.maxY, given.maxY + kWithin);
			}
		}
		reshape = nullptr;
	}

	// Two foundations that touch at one corner, both walled all round: the ground between the two rooms' corners is cap,
	// at a level whose outline is thinner than that ground is wide.
	TEST_F(WallSeamViewTest, WallsCornerToCornerAcrossASeamAreJoined) {
		pixelsPerMeter = 160.0F;
		walled(0.0, 0.0, {0, 1, 2, 3});
		walled(kSide, kSide, {0, 1, 2, 3});
		for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
			look = wallLook;
			const worldview::WallView drawn = view();
			ASSERT_TRUE(drawn.error.empty()) << drawn.error;
			EXPECT_EQ(shape.segments.size(), 8U);
			const Over over = overPoint(drawn, kSide, kSide, liftOf(1));
			EXPECT_TRUE(over.cap);
			EXPECT_FALSE(over.outline);
		}
	}

	// A seam at 28.7 degrees, where the corners of two foundations round to different millimetres: the three joins
	// along a shared edge are cap with no line across, at every level a Standard wall stands at, in both views; and
	// every level builds, the two where walls are lines among them.
	TEST_F(WallSeamViewTest, ASeamAtAnAngleIsDrawnWhole) {
		degrees = 28.7;
		struct Join {
			bool   leftClosed = false;
			bool   rightClosed = false;
			double along = 0.0;
			double across = 0.0;
		};
		for (const Join& join : {Join{false, false, kSide, kInset}, Join{true, false, kSide + 50.0, kInset}, Join{true, true, kSide, 2000.0}}) {
			world = construction::ConstructionWorld();
			if (join.leftClosed) {
				walled(0.0, 0.0, {0, 1, 2, 3});
			} else {
				walled(0.0, 0.0, {3, 0, 2});
			}
			if (join.rightClosed) {
				walled(kSide, 0.0, {0, 1, 2, 3});
			} else {
				walled(kSide, 0.0, {0, 1, 2});
			}
			for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
				for (const float density : {8.0F, 16.0F, 24.0F, 48.0F, 96.0F, 160.0F}) {
					SCOPED_TRACE(testing::Message() << "join at " << join.along << ", " << join.across << ", " << density << " px a metre");
					look = wallLook;
					pixelsPerMeter = density;
					const worldview::WallView drawn = view();
					ASSERT_TRUE(drawn.error.empty()) << drawn.error;
					if (density >= 24.0F) {
						const Over over = overPoint(drawn, join.along, join.across, liftOf(1));
						EXPECT_TRUE(over.cap);
						EXPECT_FALSE(over.outline);
					}
				}
			}
		}
	}

	// Walls end to end across a seam at two heights. The ground between them is wall as high as the lower one: under a
	// built wall and one half built, cap at half height and none at the full one. With the second wall not started, no
	// cap is there at all, and its wireframe runs across the ground to the built wall's end.
	TEST_F(WallSeamViewTest, TheGroundBetweenWallsOfTwoHeightsIsTheLowerWalls) {
		fullHeightSteps = 4;
		walled(0.0, 0.0, {0});
		const std::vector<SegmentId> planned = walled(kSide, 0.0, {0}, FoundationState::Blueprint);

		heightStepsOf[planned.front()] = 2;
		worldview::WallView drawn = view();
		ASSERT_TRUE(drawn.error.empty()) << drawn.error;
		EXPECT_TRUE(overPoint(drawn, kSide, kInset, liftOf(2)).cap);
		EXPECT_FALSE(overPoint(drawn, kSide, kInset, liftOf(4)).cap);
		EXPECT_TRUE(overPoint(drawn, kSide - 300.0, kInset, liftOf(4)).cap) << "the built wall's own cap";

		heightStepsOf[planned.front()] = 0;
		drawn = view();
		ASSERT_TRUE(drawn.error.empty()) << drawn.error;
		for (const std::uint16_t steps : {std::uint16_t{0}, std::uint16_t{2}, std::uint16_t{4}}) {
			EXPECT_FALSE(overPoint(drawn, kSide, kInset, liftOf(steps)).cap) << steps;
		}
		// The built wall ends 102 mm before the seam and the blueprint starts 102 mm after it. A line at this level is
		// a pixel wide, 0.042 m, and feathered a pixel more.
		const float builtEnd = static_cast<float>(10000.0 + kSide - kInset) * 0.001F;
		EXPECT_LT(reachOf(drawn, blueprintLineColor).minX, builtEnd + 0.03F);
		EXPECT_GT(reachOf(drawn, blueprintLineColor).minX, builtEnd - 0.07F);
	}

	// Two blueprints end to end across a seam, far out in the full-height view, where each is the lines of a box as
	// tall as the wall will be: the two are one box. A line stands up its west end, and none where the walls meet.
	TEST_F(WallSeamViewTest, BlueprintsAcrossASeamAreOneWireframe) {
		look = worldview::WallLook::FullHeight;
		pixelsPerMeter = 8.0F;
		walled(0.0, 0.0, {0}, FoundationState::Blueprint);
		walled(kSide, 0.0, {0}, FoundationState::Blueprint);
		const worldview::WallView drawn = view();
		ASSERT_TRUE(drawn.error.empty()) << drawn.error;
		const double halfway = liftOf(fullHeightSteps) * 0.5;
		EXPECT_TRUE(overPoint(drawn, kInset, kInset + 100.0, halfway).wire);
		for (const double along : {kSide - kInset, kSide, kSide + kInset}) {
			EXPECT_FALSE(overPoint(drawn, along, kInset + 100.0, halfway).wire) << along;
		}
	}

	// A wall that meets the seam at a slant, 30 and 55 degrees off square. Its end against the side of the wall across
	// the seam, and its end at the end of a wall across the seam, whichever of the two was drawn first: the ground
	// between is cap, and far out, where the walls are lines, the line runs on over that ground along the way the two
	// walls are joined, to the face or the end of the wall there, not on along the slanted wall's own way. A blueprint's
	// line does the same.
	TEST_F(WallSeamViewTest, ASlantedEndIsDrawnToTheWallAcrossTheSeam) {
		enum class Site { AgainstASide, EndToEnd, EndToEndSlantedFirst };
		for (const double slant : {30.0, 55.0}) {
			const double radians = slant * std::numbers::pi / 180.0;
			for (const Site site : {Site::AgainstASide, Site::EndToEnd, Site::EndToEndSlantedFirst}) {
				for (const FoundationState state : {FoundationState::Built, FoundationState::Blueprint}) {
					world = construction::ConstructionWorld();
					const double		 across = site == Site::AgainstASide ? 2000.0 : kInset;
					const Vec2i64		 far = at(4102.0 + 1500.0 * std::cos(radians), across + 1500.0 * std::sin(radians));
					std::vector<double> between{4002.0, 4030.0, 4060.0, 4090.0};
					if (site == Site::AgainstASide) {
						walled(0.0, 0.0, {1});
						wallOn(floored(kSide, 0.0), at(4102.0, across), far, "Standard", state);
					} else {
						between.insert(between.end(), {3910.0, 3950.0});
						const construction::FoundationId west = floored(0.0, 0.0);
						const construction::FoundationId east = floored(kSide, 0.0);
						if (site == Site::EndToEnd) {
							wallOn(west, at(kInset, across), at(kSide - kInset, across));
						}
						wallOn(east, at(4102.0, across), far, "Standard", state);
						if (site == Site::EndToEndSlantedFirst) {
							wallOn(west, at(kInset, across), at(kSide - kInset, across));
						}
					}
					for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
						SCOPED_TRACE(testing::Message() << slant << " degrees, site " << static_cast<int>(site) << ", built " << (state == FoundationState::Built)
														<< ", look " << static_cast<int>(wallLook));
						look = wallLook;
						pixelsPerMeter = 24.0F;
						const worldview::WallView drawn = view();
						ASSERT_TRUE(drawn.error.empty()) << drawn.error;
						EXPECT_EQ(shape.fills.size(), 1U);
						pixelsPerMeter = 8.0F;
						const worldview::WallView farOut = view();
						ASSERT_TRUE(farOut.error.empty()) << farOut.error;
						for (const double along : between) {
							if (state == FoundationState::Built) {
								EXPECT_TRUE(overPoint(drawn, along, across, liftOf(1)).cap) << along;
								EXPECT_TRUE(overPoint(farOut, along, across, liftOf(1)).line) << along;
							} else {
								EXPECT_FALSE(overPoint(drawn, along, across, liftOf(1)).cap) << along;
								EXPECT_TRUE(overPoint(farOut, along, across, liftOf(1)).wire) << along;
							}
						}
						if (state == FoundationState::Built && slant == 30.0) {
							EXPECT_FALSE(overPoint(drawn, 4050.0, across, liftOf(1)).outline) << "no line of the outline across the ground between";
						}
					}
				}
			}
		}
	}

	// Walls of two thicknesses across a seam, a Heavy wall's foundation beside a Light one's: end to end, and back to
	// back. The ground between is cap with no line across it.
	TEST_F(WallSeamViewTest, WallsOfTwoThicknessesAcrossASeamAreOneWall) {
		for (const bool backToBack : {false, true}) {
			SCOPED_TRACE(backToBack);
			world = construction::ConstructionWorld();
			if (backToBack) {
				walled(0.0, 0.0, {0, 1, 2, 3}, FoundationState::Built, "Heavy");
				walled(kSide, 0.0, {0, 1, 2, 3}, FoundationState::Built, "Light");
			} else {
				walled(0.0, 0.0, {3, 0, 2}, FoundationState::Built, "Heavy");
				walled(kSide, 0.0, {0, 1, 2}, FoundationState::Built, "Light");
			}
			const worldview::WallView drawn = view();
			ASSERT_TRUE(drawn.error.empty()) << drawn.error;
			EXPECT_EQ(shape.segments.size(), backToBack ? 8U : 6U);
			// The Light wall's centre line is 77 mm in from the edge, inside the Heavy wall's 300 mm too.
			const Over over = backToBack ? overPoint(drawn, kSide, 2000.0, liftOf(1)) : overPoint(drawn, kSide, 77.0, liftOf(1));
			EXPECT_TRUE(over.cap);
			EXPECT_FALSE(over.outline);
		}
	}

	// A built wall and, end to end with it across a seam, a blueprint half built and being taken down again: the
	// ground between is wall as high as the lower one, as it is while that wall goes up.
	TEST_F(WallSeamViewTest, TheGroundBesideAWallBeingTakenDownIsTheLowerWalls) {
		fullHeightSteps = 4;
		walled(0.0, 0.0, {0});
		const std::vector<SegmentId> planned = walled(kSide, 0.0, {0}, FoundationState::Blueprint);
		heightStepsOf[planned.front()] = 2;
		takenDown.insert(planned.front());
		const worldview::WallView drawn = view();
		ASSERT_TRUE(drawn.error.empty()) << drawn.error;
		EXPECT_TRUE(overPoint(drawn, kSide, kInset, liftOf(2)).cap);
		EXPECT_FALSE(overPoint(drawn, kSide, kInset, liftOf(2)).outline);
		EXPECT_FALSE(overPoint(drawn, kSide, kInset, liftOf(4)).cap);
		EXPECT_TRUE(overPoint(drawn, kSide - 300.0, kInset, liftOf(4)).cap) << "the built wall's own cap";
		EXPECT_TRUE(overPoint(drawn, kSide + 300.0, kInset, liftOf(2)).cap) << "what stands of the wall being taken down";
	}

	// Walls end to end across a seam are one wall wherever on the planet they stand, close and far out.
	TEST_F(WallSeamViewTest, SeamJoinsAreDrawnEverywhere) {
		degrees = 28.7;
		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			SCOPED_TRACE(place.name);
			world = construction::ConstructionWorld();
			standing = world::Frame::at(world::test::pointAt(place));
			walled(0.0, 0.0, {3, 0, 2});
			walled(kSide, 0.0, {0, 1, 2});
			for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
				look = wallLook;
				pixelsPerMeter = 24.0F;
				const worldview::WallView drawn = view();
				ASSERT_TRUE(drawn.error.empty()) << drawn.error;
				EXPECT_EQ(shape.segments.size(), 6U);
				pixelsPerMeter = 8.0F;
				const worldview::WallView farOut = view();
				ASSERT_TRUE(farOut.error.empty()) << farOut.error;
				for (const double along : {kSide - 60.0, kSide, kSide + 60.0}) {
					const Over over = overPoint(drawn, along, kInset, liftOf(1));
					EXPECT_TRUE(over.cap) << along;
					EXPECT_FALSE(over.outline) << along;
					EXPECT_TRUE(overPoint(farOut, along, kInset, liftOf(1)).line) << along;
				}
			}
		}
	}

	struct GlFixture {
		GLFWwindow* window = nullptr;
		bool		ok = false;
		std::string failure;

		GlFixture() {
			failure = worldsim::test::startGlfw();
			if (!failure.empty()) {
				return;
			}
			window = worldsim::test::createHiddenWindow(64, "wall-edges-test", failure);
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

	// Section 7.9 on the screen: a wall drawn as the game draws it (its view's meshes, instanced) at the density its view
	// was built for has no stepped edge at any angle. The ground is the only blue thing, so a pixel's blue is how much
	// of the ground shows. Along the wall's south side the silhouette stroke runs on the face's base edge: crossing it,
	// the ground gives way without a step back, through at least one part-covered pixel and no more than a pixel's ramp
	// has room for, and where it is half covered lies on a straight line half a pixel outside the base edge, to within
	// 0.15 of a pixel (a hard edge's crossings sit on whole pixels, up to half a pixel off the line). Along
	// the north side the top stroke lies under the silhouette, so the ground's share is not linear in the distance and
	// only the steps are checked. No pixel anywhere is outside the range of the colours drawn: nothing haloes.
	TEST_F(WallViewTest, DiagonalEdgesAreSmoothOnTheScreen) {
		GlFixture gl;
		SKIP_OR_FAIL_WITHOUT_GL(gl);

		static constexpr int	kSize = 144;
		const cedar::Color ground{0.2F, 0.5F, 1.0F, 1.0F};
		wallColor = {0.8F, 0.5F, 0.0F, 1.0F};
		config.outlineColor = {0.1F, 0.05F, 0.0F, 1.0F};
		config.outlineTopColor = {0.2F, 0.1F, 0.0F, 0.8F};
		config.walls.highlightLighten = 0.0F;
		const double density = static_cast<double>(pixelsPerMeter);
		const double liftMeters = static_cast<double>(worldview::wallLiftFor(worldview::WallLook::ShortWalls, config)) *
								  static_cast<double>(assets::ConstructionRegistry::Get().constraints().wallHeightMeters);

		for (const int degrees : {27, 45, 63}) {
			const double	 radians = degrees * std::numbers::pi / 180.0;
			const glm::dvec2 along{std::cos(radians), std::sin(radians)};
			const glm::dvec2 south{-along.y, along.x};
			const Vec2i64	 end{std::llround(1500.0 * along.x), std::llround(1500.0 * along.y)};
			world = construction::ConstructionWorld();
			wall({-end.x, -end.y}, end);
			const worldview::WallView wallView = view();
			ASSERT_TRUE(wallView.error.empty()) << wallView.error;

			cedar::RenderTarget target = cedar::RenderTarget::create(kSize, kSize);
			ASSERT_TRUE(target.isValid());
			target.begin();
			cedar::Primitives::setCoordinateSystem(nullptr);
			cedar::Primitives::setViewport(kSize, kSize);
			cedar::Primitives::clear(ground);
			cedar::Primitives::beginFrame();
			const glm::dvec2						cameraAt{0.0, -liftMeters * 0.5};
			const cedar::Primitives::WorldCamera camera{
				.position = {static_cast<float>(cameraAt.x), static_cast<float>(cameraAt.y)}, .zoom = 1.0F, .pixelsPerMeter = pixelsPerMeter
			};
			const cedar::InstanceData instance(
				{static_cast<float>(origin.x) * kMillimetre, static_cast<float>(origin.y) * kMillimetre},
				0.0F,
				1.0F,
				cedar::Color{1.0F, 1.0F, 1.0F, 1.0F}
			);
			std::vector<cedar::InstancedMeshHandle> handles;
			cedar::Color						   least = ground;
			cedar::Color						   most = ground;
			for (const worldview::WallViewChunk& chunk : wallView.chunks) {
				handles.push_back(cedar::Primitives::uploadInstancedMesh(chunk.mesh, 1));
				ASSERT_TRUE(handles.back().isValid());
				cedar::Primitives::drawInstanced(handles.back(), &instance, 1, camera);
				for (const cedar::Color& color : chunk.mesh.colors) {
					least = {std::min(least.r, color.r), std::min(least.g, color.g), std::min(least.b, color.b), 1.0F};
					most = {std::max(most.r, color.r), std::max(most.g, color.g), std::max(most.b, color.b), 1.0F};
				}
			}
			cedar::Primitives::endFrame();
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kSize) * kSize * 4);
			target.readPixels(pixels);
			target.end();
			handles.clear();

			// A pixel's channel, 0 to 1, the row counted from the top.
			const auto channelAt = [&pixels](int column, int row, std::size_t channel) {
				return static_cast<double>(
						   pixels[(static_cast<std::size_t>(kSize - 1 - row) * kSize + static_cast<std::size_t>(column)) * 4 + channel]
					   ) /
					   255.0;
			};
			static constexpr double kStep = 2.5 / 255.0;
			bool					haloed = false;
			for (int row = 0; row < kSize; ++row) {
				for (int column = 0; column < kSize; ++column) {
					const std::array<double, 3> pixel{channelAt(column, row, 0), channelAt(column, row, 1), channelAt(column, row, 2)};
					haloed = haloed || pixel[0] < static_cast<double>(least.r) - kStep || pixel[0] > static_cast<double>(most.r) + kStep ||
							 pixel[1] < static_cast<double>(least.g) - kStep || pixel[1] > static_cast<double>(most.g) + kStep ||
							 pixel[2] < static_cast<double>(least.b) - kStep || pixel[2] > static_cast<double>(most.b) + kStep;
				}
			}
			EXPECT_FALSE(haloed) << degrees << ": a pixel outside the colours drawn";

			// A side of the wall: a point on its edge in pixels, and the way out from it. The scan runs along the axis
			// the way out leans to more, one line of pixels for each step along the other.
			const auto toPixels = [&](glm::dvec2 meters) {
				return (meters - cameraAt) * density + glm::dvec2{kSize * 0.5, kSize * 0.5};
			};
			struct Side {
				glm::dvec2 onEdge;
				glm::dvec2 outward;
				bool	   linear = false;
			};
			const std::array<Side, 2> sides{
				Side{.onEdge = toPixels(south * 0.1), .outward = south, .linear = true},
				Side{.onEdge = toPixels(south * -0.06 + glm::dvec2{0.0, -liftMeters}), .outward = -south, .linear = false},
			};
			for (const Side& side : sides) {
				const bool alongColumns = std::abs(side.outward.x) >= std::abs(side.outward.y);
				const auto scanPart = [alongColumns](glm::dvec2 vector) {
					return alongColumns ? vector.x : vector.y;
				};
				const auto linePart = [alongColumns](glm::dvec2 vector) {
					return alongColumns ? vector.y : vector.x;
				};
				const double outwardStep = scanPart(side.outward) > 0.0 ? 1.0 : -1.0;
				// The ground is half covered half a pixel out from the edge, where the stroke's own edge is.
				const glm::dvec2					   onHalf = side.onEdge + side.outward * 0.5;
				const double						   firstLine = linePart(onHalf - along * density);
				const double						   lastLine = linePart(onHalf + along * density);
				std::vector<std::pair<double, double>> crossings;
				for (int line = static_cast<int>(std::ceil(std::min(firstLine, lastLine)));
					 line <= static_cast<int>(std::floor(std::max(firstLine, lastLine)));
					 ++line) {
					// Where this line of pixel centres meets the half-covered line.
					const double lineAt = static_cast<double>(line) + 0.5;
					const double expected =
						scanPart(onHalf) - (lineAt - linePart(onHalf)) * linePart(side.outward) / scanPart(side.outward);
					std::array<double, 10> share{};
					const int			   inmost = static_cast<int>(std::floor(expected - 0.5)) - static_cast<int>(outwardStep) * 4;
					for (std::size_t sample = 0; sample < share.size(); ++sample) {
						const int at = inmost + static_cast<int>(outwardStep) * static_cast<int>(sample);
						share[sample] = alongColumns ? channelAt(at, line, 2) : channelAt(line, at, 2);
					}
					EXPECT_LT(share.front(), 0.02) << degrees << " line " << line;
					EXPECT_GT(share.back(), 0.98) << degrees << " line " << line;
					int	   partCovered = 0;
					double crossing = -1.0;
					for (std::size_t sample = 0; sample + 1 < share.size(); ++sample) {
						EXPECT_GE(share[sample + 1], share[sample] - kStep) << degrees << " line " << line << ": the ground steps back";
						partCovered += share[sample] > 0.02 && share[sample] < 0.98 ? 1 : 0;
						if (share[sample] < 0.5 && share[sample + 1] >= 0.5) {
							const double between = (0.5 - share[sample]) / (share[sample + 1] - share[sample]);
							crossing = static_cast<double>(inmost) + 0.5 + outwardStep * (static_cast<double>(sample) + between);
						}
					}
					// The ramp is a pixel square to the edge, so at most 1.42 along the scan: one to three pixel centres.
					EXPECT_GE(partCovered, 1) << degrees << " line " << line << ": a hard step";
					EXPECT_LE(partCovered, 3) << degrees << " line " << line;
					ASSERT_GE(crossing, 0.0) << degrees << " line " << line;
					if (side.linear) {
						EXPECT_NEAR(crossing, expected, 0.2) << degrees << " line " << line;
						crossings.emplace_back(lineAt, crossing);
					}
				}
				if (!side.linear) {
					continue;
				}
				ASSERT_GE(crossings.size(), 10U) << degrees;
				double meanLine = 0.0;
				double meanCrossing = 0.0;
				for (const auto& [lineAt, crossing] : crossings) {
					meanLine += lineAt / static_cast<double>(crossings.size());
					meanCrossing += crossing / static_cast<double>(crossings.size());
				}
				double covariance = 0.0;
				double variance = 0.0;
				for (const auto& [lineAt, crossing] : crossings) {
					covariance += (lineAt - meanLine) * (crossing - meanCrossing);
					variance += (lineAt - meanLine) * (lineAt - meanLine);
				}
				const double slope = covariance / variance;
				double		 furthest = 0.0;
				for (const auto& [lineAt, crossing] : crossings) {
					furthest = std::max(furthest, std::abs(crossing - (meanCrossing + slope * (lineAt - meanLine))));
				}
				EXPECT_LT(furthest, 0.15) << degrees << ": the edge steps";
			}
		}
	}

	/// The convex hull of `points`, counter-clockwise with y up.
	std::vector<glm::dvec2> hullOf(std::vector<glm::dvec2> points) {
		std::sort(points.begin(), points.end(), [](glm::dvec2 left, glm::dvec2 right) { return left.x < right.x || (left.x == right.x && left.y < right.y); });
		const auto turn = [](glm::dvec2 from, glm::dvec2 through, glm::dvec2 to) {
			return (through.x - from.x) * (to.y - from.y) - (through.y - from.y) * (to.x - from.x);
		};
		std::vector<glm::dvec2> hull;
		for (int pass = 0; pass < 2; ++pass) {
			const std::size_t start = hull.size();
			for (const glm::dvec2 point : points) {
				while (hull.size() >= start + 2 && turn(hull[hull.size() - 2], hull.back(), point) <= 0.0) {
					hull.pop_back();
				}
				hull.push_back(point);
			}
			hull.pop_back();
			std::reverse(points.begin(), points.end());
		}
		return hull;
	}

	/// How far `point` lies outside `hull` (hullOf's), 0 inside it.
	double outsideOf(const std::vector<glm::dvec2>& hull, glm::dvec2 point) {
		bool   inside = true;
		double nearest = std::numeric_limits<double>::max();
		for (std::size_t index = 0; index < hull.size(); ++index) {
			const glm::dvec2 from = hull[index];
			const glm::dvec2 edge = hull[(index + 1) % hull.size()] - from;
			inside = inside && edge.x * (point.y - from.y) - edge.y * (point.x - from.x) >= 0.0;
			const double along = std::clamp(glm::dot(point - from, edge) / glm::dot(edge, edge), 0.0, 1.0);
			nearest = std::min(nearest, glm::length(point - (from + edge * along)));
		}
		return inside ? 0.0 : nearest;
	}

	// Section 7.8: an unbuilt opening's lines stay with the opening. What a door or a window covers of the screen is
	// its slab of the wall (5.5): its span along the wall, widened by the taper as the jambs lean, across the wall's
	// width at each height from its sill to its head or the wall's top, lifted. No vertex of its lines lies farther
	// outside that than a line's width and feather, which is as far as the mitre at the sharpest corner a line turns
	// without being cut reaches. On the wall's two faces the opening's rectangle is sheared by the lift, to a sliver a
	// few degrees sharp on a wall that runs north to south, and a closed line mitred round it stood four offsets past
	// each sharp corner along the wall. At the game's line width, at the levels a wall's view is built at from 8 px a
	// metre up (at 8 a Standard wall is a line and has no opening to draw), square to the screen and turned, in both
	// views, on a built wall and in a blueprint wall's wireframe.
	// And an outline on a face is drawn only where it reads as one. The face's parallelogram has a long side along
	// its foot and one along its top, the face's width apart on the screen, and its other two sides lean along the wall
	// by the lift. Where its corners are sharp enough to be cut square (under 60 degrees), a line runs along its foot
	// with none midway up it only if the long sides are four line widths apart or more and the lean is no more than
	// twice that width; otherwise the face has one line, midway, or none.
	TEST_F(WallViewTest, AnUnbuiltOpeningsLinesStayWithinIt) {
		fullHeightSteps = 50;
		blueprintLineWidthPixels = assets::ConstructionRegistry::Get().rendering().blueprint.lineWidth;
		const double wallHeight = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		std::size_t	 drawn = 0;
		std::size_t	 outlines = 0;
		std::size_t	 sharpOutlines = 0;
		std::size_t	 notOutlines = 0;
		for (const FoundationState wallState : {FoundationState::Built, FoundationState::Blueprint}) {
			for (const char* kind : {"Door", "Window"}) {
				for (const worldview::WallLook wallLook : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
					for (const double degrees : {0.0, 20.0, 45.0, 90.0, 100.0, 301.3}) {
						for (const float density : {8.0F, 16.0F, 24.0F, 48.0F, 96.0F, 160.0F}) {
							look = wallLook;
							pixelsPerMeter = density;
							const double radians = degrees * std::numbers::pi / 180.0;
							world = construction::ConstructionWorld();
							const SegmentId segment =
								wall({0, 0}, {std::llround(6000.0 * std::cos(radians)), std::llround(6000.0 * std::sin(radians))}, "Standard", wallState);
							const worldview::WallView bare = view();
							ASSERT_TRUE(bare.error.empty()) << bare.error;
							// The wall's own wireframe, which the opening's lines are told from.
							std::set<std::pair<std::int64_t, std::int64_t>> ofTheWall;
							const auto										tenthOfAMillimetre = [](const DrawnVertex& vertex) {
								 return std::pair{std::llround(static_cast<double>(vertex.x) * 1e4), std::llround(static_cast<double>(vertex.y) * 1e4)};
							};
							for (const DrawnVertex& vertex : verticesOf(bare, origin)) {
								if (sameTint(vertex.color, blueprintLineColor)) {
									ofTheWall.insert(tenthOfAMillimetre(vertex));
								}
							}
							ASSERT_NE(world.addOpening(segment, 0.5F, kind, "Wood", "Regular"), construction::kInvalidOpening);
							const worldview::WallView withIt = view();
							ASSERT_TRUE(withIt.error.empty()) << withIt.error;
							ASSERT_EQ(shape.notches.size(), 1U);
							const construction::WallNotchSpec& notch = shape.notches[0];
							const glm::dvec2				   from{static_cast<double>(notch.from.x) * 0.001, static_cast<double>(notch.from.y) * 0.001};
							const glm::dvec2				   to{static_cast<double>(notch.to.x) * 0.001, static_cast<double>(notch.to.y) * 0.001};
							const glm::dvec2				   along = glm::normalize(to - from);
							const glm::dvec2				   across{-along.y, along.x};
							const double					   half = static_cast<double>(notch.wallHalfMm) * 0.001;
							const double					   taper = static_cast<double>(shape.taperMm[0]) * 0.001;
							const double					   lift = wallHeight * static_cast<double>(worldview::wallLiftFor(look, config));
							const double					   sill = static_cast<double>(notch.sillMm) * 0.001 / wallHeight;
							const double					   head =
								  look == worldview::WallLook::FullHeight ? std::min(1.0, static_cast<double>(notch.headMm) * 0.001 / wallHeight) : 1.0;
							std::vector<glm::dvec2> slab;
							for (const double height : {sill, head}) {
								for (const double side : {1.0, -1.0}) {
									const glm::dvec2 raised = across * (side * (half - taper * height)) - glm::dvec2{0.0, lift * height};
									slab.push_back(from - along * (taper * height) + raised);
									slab.push_back(to + along * (taper * height) + raised);
								}
							}
							const std::vector<glm::dvec2> hull = hullOf(slab);
							const double				  lineAndFeather = (static_cast<double>(blueprintLineWidthPixels) + 1.0) / static_cast<double>(density);
							double						  farthest = 0.0;
							for (const DrawnVertex& vertex : verticesOf(withIt, origin)) {
								if (!sameTint(vertex.color, blueprintLineColor) || ofTheWall.contains(tenthOfAMillimetre(vertex))) {
									continue;
								}
								++drawn;
								farthest = std::max(farthest, outsideOf(hull, {vertex.x, vertex.y}));
							}
							EXPECT_LE(farthest, lineAndFeather + 1e-4)
								<< kind << " in a " << (wallState == FoundationState::Built ? "built" : "blueprint") << " wall at " << degrees << " degrees, "
								<< density << " px a metre, " << worldview::wallViewName(look) << " view: " << farthest * static_cast<double>(density)
								<< " px outside its slab";

							const std::vector<std::array<DrawnVertex, 3>> lines = trianglesIn(withIt, origin, blueprintLineColor);
							const std::vector<std::array<DrawnVertex, 3>> wallLines = trianglesIn(bare, origin, blueprintLineColor);
							// Whether a line covers `point`: tried a little to each side, clear of an edge two of a line's pieces share.
							const auto covers = [&](const std::vector<std::array<DrawnVertex, 3>>& triangles, glm::dvec2 point) {
								for (const glm::dvec2 nudge : {along * 0.0131 + across * 0.00017, along * -0.0173 - across * 0.00013}) {
									const glm::dvec2 tried = point + nudge;
									if (std::any_of(triangles.begin(), triangles.end(), [&](const std::array<DrawnVertex, 3>& triangle) {
											return holdsWithin(triangle, static_cast<float>(tried.x), static_cast<float>(tried.y));
										})) {
										return true;
									}
								}
								return false;
							};
							for (const double side : {1.0, -1.0}) {
								const glm::dvec2 outward = across * side;
								// On the screen: how far apart the face's foot and top are, and how far its ends lean along the wall.
								const double faceWide = (head - sill) * (taper + lift * outward.y);
								const double lean = (head - sill) * lift * std::abs(along.y);
								if (faceWide <= 0.0) {
									continue; // the face looks away
								}
								const glm::dvec2 middle = (from + to) * 0.5;
								const glm::dvec2 foot = middle + outward * (half - taper * sill) - glm::dvec2{0.0, lift * sill};
								const glm::dvec2 top = middle + outward * (half - taper * head) - glm::dvec2{0.0, lift * head};
								if (covers(wallLines, foot)) {
									continue; // the wireframe's own line along the face's foot
								}
								const bool cutSquare = faceWide < lean * std::numbers::sqrt3;
								const bool outline = covers(lines, foot) && !covers(lines, (foot + top) * 0.5);
								if (!outline) {
									notOutlines += cutSquare ? 1 : 0;
									continue;
								}
								++outlines;
								if (!cutSquare) {
									continue;
								}
								++sharpOutlines;
								const double widths = faceWide * static_cast<double>(density) / static_cast<double>(blueprintLineWidthPixels);
								EXPECT_GE(widths, 4.0 - 0.15)
									<< kind << " in a " << (wallState == FoundationState::Built ? "built" : "blueprint") << " wall at " << degrees
									<< " degrees, " << density << " px a metre, " << worldview::wallViewName(look) << " view: an outline with its long sides "
									<< widths << " line widths apart";
								EXPECT_GE(faceWide, lean * 0.49)
									<< kind << " in a " << (wallState == FoundationState::Built ? "built" : "blueprint") << " wall at " << degrees
									<< " degrees, " << density << " px a metre, " << worldview::wallViewName(look) << " view: an outline " << faceWide
									<< " m wide whose ends lean " << lean << " m along the wall";
							}
						}
					}
				}
			}
		}
		EXPECT_GT(drawn, 10000U);
		// The check sees all three: outlines round a rectangle, outlines cut square, and sheared faces with one line or none.
		EXPECT_GT(outlines - sharpOutlines, 40U);
		EXPECT_GT(sharpOutlines, 30U);
		EXPECT_GT(notOutlines, 100U);
	}

	// Section 7.8: the face of a Standard wall that runs north to south is its taper wide, 0.04 m, and an opening's
	// rectangle on it is a sliver along the wall, its corners 11 degrees in the short-wall view: a spike at each end
	// at any zoom, and under four line widths wide at every level. In the short-wall view every opening reaches the
	// cap, and its lines there are all it draws: nothing of it lies off the cap's span, where the sliver's ends ran
	// down the wall by the lift. At full height a window stops under the cap and is one line along each of the wall's
	// two faces, jamb to jamb. A wall at 45 degrees has a face 0.18 m wide on the screen with corners of 52 degrees:
	// at 96 px a metre a door's outline is on it, down to the face's foot, and at 24, where the face is under four
	// line widths wide, the door is its lines on the cap.
	TEST_F(WallViewTest, AnOpeningOnANarrowFaceIsOneLine) {
		fullHeightSteps = 50;
		blueprintLineWidthPixels = assets::ConstructionRegistry::Get().rendering().blueprint.lineWidth;
		const double wallHeight = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		Vec2i64		 wallEnd{0, 6000};
		const auto	 linesOf = [&](const char* kind, float density) {
			  pixelsPerMeter = density;
			  world = construction::ConstructionWorld();
			  const SegmentId segment = wall({0, 0}, wallEnd);
			  EXPECT_NE(world.addOpening(segment, 0.5F, kind, "Wood", "Regular"), construction::kInvalidOpening);
			  worldview::WallView drawn = view();
			  EXPECT_TRUE(drawn.error.empty()) << drawn.error;
			  EXPECT_EQ(shape.notches.size(), 1U);
			  return drawn;
		};
		const auto lineLengthOf = [&](const worldview::WallView& drawn) {
			return coverageOf(drawn, blueprintLineColor) * static_cast<double>(pixelsPerMeter) / static_cast<double>(blueprintLineWidthPixels);
		};
		look = worldview::WallLook::ShortWalls;
		const double lift = wallHeight * static_cast<double>(worldview::wallLiftFor(look, config));
		for (const char* kind : {"Door", "Window"}) {
			for (const float density : {24.0F, 48.0F, 96.0F, 160.0F}) {
				const worldview::WallView		   drawn = linesOf(kind, density);
				const construction::WallNotchSpec& notch = shape.notches[0];
				const Box						   reach = reachOf(drawn, blueprintLineColor);
				ASSERT_FALSE(reach.empty()) << kind << " at " << density;
				const double outer = (static_cast<double>(blueprintLineWidthPixels) + 1.0) * 0.5 / static_cast<double>(density);
				// The face is held a pixel wide, so the cap is inset by that, to the whole millimetre, where the taper is less.
				const double inset = std::max(static_cast<double>(shape.taperMm[0]) * 0.001, static_cast<double>(config.walls.faceMinimumPixels / density));
				const double capHalf = static_cast<double>(notch.wallHalfMm) * 0.001 - inset;
				const double south = static_cast<double>(std::max(notch.from.y, notch.to.y)) * 0.001 + inset - lift;
				EXPECT_LE(static_cast<double>(reach.maxY), south + outer + 1e-3) << kind << " at " << density << ": a line runs south of the cap's span";
				EXPECT_LE(static_cast<double>(reach.maxX), capHalf + outer + 1e-3) << kind << " at " << density << ": a line lies off the cap";
				EXPECT_GE(static_cast<double>(reach.minX), -capHalf - outer - 1e-3) << kind << " at " << density << ": a line lies off the cap";
			}
		}
		look = worldview::WallLook::FullHeight;
		for (const float density : {48.0F, 160.0F}) {
			const worldview::WallView		  window = linesOf("Window", density);
			const construction::WallNotchSpec notch = shape.notches[0];
			ASSERT_LT(static_cast<double>(notch.headMm) * 0.001, wallHeight) << "a window that stops under the cap";
			const double span = static_cast<double>(std::abs(notch.to.y - notch.from.y)) * 0.001;
			EXPECT_NEAR(lineLengthOf(window), 2.0 * span, 0.02) << density;
			const Box reach = reachOf(window, blueprintLineColor);
			EXPECT_NEAR(static_cast<double>(reach.maxY - reach.minY), span, 1e-3) << density << ": from jamb to jamb, no farther";
		}

		look = worldview::WallLook::ShortWalls;
		wallEnd = {4243, 4243};
		const auto southOf = [&](float density) {
			const worldview::WallView		  door = linesOf("Door", density);
			const construction::WallNotchSpec notch = shape.notches[0];
			// The south end of the face's foot: the notch's southern end, out by half the wall on the side that faces south.
			const double half = static_cast<double>(notch.wallHalfMm) * 0.001;
			const double foot = static_cast<double>(std::max(notch.from.y, notch.to.y)) * 0.001 + half * std::numbers::sqrt2 * 0.5;
			return std::pair{static_cast<double>(reachOf(door, blueprintLineColor).maxY), foot};
		};
		const auto [withRoom, footWithRoom] = southOf(96.0F);
		EXPECT_GE(withRoom, footWithRoom - 2e-3) << "the outline on the face, down to its foot";
		const auto [capAlone, footCapAlone] = southOf(24.0F);
		EXPECT_LE(capAlone, footCapAlone - lift * 0.5) << "its lines on the cap, half the lift and more above the face's foot";
	}

} // namespace
