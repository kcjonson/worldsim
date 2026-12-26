#include "world/rendering/FloorView.h"
#include <construction/ConstructionPoints.test.h>
#include <construction/CourtyardFloor.test.h>

#include <assets/ConstructionRegistry.h>
#include <assets/FaceTone.h>
#include <assets/ViewConfig.h>
#include <boolean/RingBoolean.h>
#include <construction/ConstructionWorld.h>
#include <construction/FloorShape.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>
#include <predicates/Predicates.h>

#include <glm/vec2.hpp>
#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>
#include <construction/StructureFrame.h>
#include <world/coordinates/WorldPointTestSupport.h>

namespace {

	using construction::FloorGroup;
	using construction::FoundationId;
	using construction::FoundationState;
	using geometry::Ring;
	using geometry::Vec2i64;
	using worldview::FloorView;

	/// A box in the view's metres, from the group's origin.
	struct Box {
		float minX = std::numeric_limits<float>::max();
		float minY = std::numeric_limits<float>::max();
		float maxX = std::numeric_limits<float>::lowest();
		float maxY = std::numeric_limits<float>::lowest();
		bool  empty() const { return minX > maxX; }
	};

	bool sameTint(const cedar::Color& left, const cedar::Color& right) {
		return std::abs(left.r - right.r) < 1e-4F && std::abs(left.g - right.g) < 1e-4F && std::abs(left.b - right.b) < 1e-4F;
	}

	Ring box(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
		return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
	}

	double areaOf(const std::vector<geometry::RegionPolygon>& pieces) {
		double area = 0.0;
		for (const geometry::RegionPolygon& piece : pieces) {
			area += std::abs(geometry::signedAreaSquareMeters(piece.outer));
			for (const Ring& hole : piece.holes) {
				area -= std::abs(geometry::signedAreaSquareMeters(hole));
			}
		}
		return area;
	}

	class FloorViewTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			const assets::ViewConfigRead read = assets::readViewConfig(test_support::repoRoot() / "assets" / "config", "rendering/view.xml");
			ASSERT_TRUE(read.config.has_value());
			config = *read.config;
			liftMicrometers = worldview::floorLiftMicrometers(assets::ConstructionRegistry::Get().constraints().foundationHeightMeters, config);
			const assets::PatternDef& pattern = assets::ConstructionRegistry::Get().getMaterial("Wood")->floorPattern;
			floorColor = {pattern.palette.front().r / 255.0F, pattern.palette.front().g / 255.0F, pattern.palette.front().b / 255.0F, 1.0F};
			jointColor = {pattern.floorboards->jointColor.r / 255.0F, pattern.floorboards->jointColor.g / 255.0F, pattern.floorboards->jointColor.b / 255.0F, 1.0F};
		}
		void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

		FoundationId place(const Ring& ring, FoundationState state = FoundationState::Built, const std::string& material = "Wood") {
			const construction::CommitResult result = world.commitFoundation(construction::test::landingFrame(), ring, material);
			EXPECT_TRUE(result.ok());
			world.setState(result.id, state);
			return result.id;
		}

		std::vector<FloorGroup> groups() const { return construction::floorGroups(world, construction::piecesInReach(world, construction::test::landingFrame()), worldview::floorFaceReachMm(liftMicrometers, config)); }

		worldview::FloorBuild buildOf(const FloorGroup& group, float density) const {
			worldview::FloorBuild build;
			build.group = std::make_shared<const FloorGroup>(group);
			build.config = std::make_shared<const assets::ViewConfig>(config);
			build.floorLiftMicrometers = liftMicrometers;
			build.pixelsPerMeter = density;
			const assets::PatternDef& pattern = assets::ConstructionRegistry::Get().getMaterial("Wood")->floorPattern;
			build.patterns.assign(group.members.size(), pattern);
			build.colors.assign(group.members.size(), floorColor);
			return build;
		}

		/// The view of the world's one group at `density`.
		FloorView viewAt(float density) const {
			const std::vector<FloorGroup> all = groups();
			EXPECT_EQ(all.size(), 1U);
			return worldview::buildFloorView(buildOf(all.front(), density));
		}

		/// The face's colour below an edge whose outward normal is `outward`.
		cedar::Color faceColor(glm::vec2 outward) const {
			const float tone = assets::faceTone(outward, config);
			return {floorColor.r * tone, floorColor.g * tone, floorColor.b * tone, 1.0F};
		}

		/// Each triangle of the view whose three corners are opaque and in `color`: `visit(first, second, third)`.
		template <typename Visit>
		static void trianglesOf(const FloorView& view, const cedar::Color& color, Visit visit) {
			for (const cedar::TessellatedMesh& chunk : view.chunks) {
				for (std::size_t index = 0; index + 2 < chunk.indices.size(); index += 3) {
					const std::array<std::uint16_t, 3> corners{chunk.indices[index], chunk.indices[index + 1], chunk.indices[index + 2]};
					const bool						   all = std::all_of(corners.begin(), corners.end(), [&](std::uint16_t corner) {
						  return sameTint(chunk.colors[corner], color) && chunk.colors[corner].a > 0.999F;
					  });
					if (all) {
						visit(chunk.vertices[corners[0]], chunk.vertices[corners[1]], chunk.vertices[corners[2]]);
					}
				}
			}
		}

		static float areaIn(const FloorView& view, const cedar::Color& color) {
			float area = 0.0F;
			trianglesOf(view, color, [&](glm::vec2 first, glm::vec2 second, glm::vec2 third) {
				area += std::abs((second.x - first.x) * (third.y - first.y) - (third.x - first.x) * (second.y - first.y)) * 0.5F;
			});
			return area;
		}

		/// The area a colour covers, each triangle weighed by its corners' alpha: what a feathered line or a ramp
		/// puts down, which areaIn leaves out.
		static float inkIn(const FloorView& view, const cedar::Color& color) {
			float ink = 0.0F;
			for (const cedar::TessellatedMesh& chunk : view.chunks) {
				for (std::size_t index = 0; index + 2 < chunk.indices.size(); index += 3) {
					const std::array<std::uint16_t, 3> corners{chunk.indices[index], chunk.indices[index + 1], chunk.indices[index + 2]};
					if (!std::all_of(corners.begin(), corners.end(), [&](std::uint16_t corner) { return sameTint(chunk.colors[corner], color); })) {
						continue;
					}
					const glm::vec2 first = chunk.vertices[corners[0]];
					const glm::vec2 second = chunk.vertices[corners[1]];
					const glm::vec2 third = chunk.vertices[corners[2]];
					const float		area = std::abs((second.x - first.x) * (third.y - first.y) - (third.x - first.x) * (second.y - first.y)) * 0.5F;
					ink += area * (chunk.colors[corners[0]].a + chunk.colors[corners[1]].a + chunk.colors[corners[2]].a) / 3.0F;
				}
			}
			return ink;
		}

		static Box boxIn(const FloorView& view, const cedar::Color& color) {
			Box bounds;
			trianglesOf(view, color, [&](glm::vec2 first, glm::vec2 second, glm::vec2 third) {
				for (const glm::vec2 point : {first, second, third}) {
					bounds = {std::min(bounds.minX, point.x), std::min(bounds.minY, point.y), std::max(bounds.maxX, point.x), std::max(bounds.maxY, point.y)};
				}
			});
			return bounds;
		}

		/// The area of everything the view draws that is not a stroke, the floor, a joint, or one of `faces`.
		float areaOfAnythingElse(const FloorView& view, std::initializer_list<cedar::Color> faces) const {
			float area = 0.0F;
			for (const cedar::TessellatedMesh& chunk : view.chunks) {
				for (std::size_t index = 0; index + 2 < chunk.indices.size(); index += 3) {
					const cedar::Color& color = chunk.colors[chunk.indices[index]];
					const bool			known = sameTint(color, floorColor) || sameTint(color, jointColor) || sameTint(color, config.outlineColor) ||
												sameTint(color, config.outlineTopColor) ||
												std::any_of(faces.begin(), faces.end(), [&](const cedar::Color& face) { return sameTint(color, face); });
					if (!known) {
						const glm::vec2 first = chunk.vertices[chunk.indices[index]];
						const glm::vec2 second = chunk.vertices[chunk.indices[index + 1]];
						const glm::vec2 third = chunk.vertices[chunk.indices[index + 2]];
						area += std::abs((second.x - first.x) * (third.y - first.y) - (third.x - first.x) * (second.y - first.y)) * 0.5F;
					}
				}
			}
			return area;
		}

		/// The colour of a floor's edge at a level with no face (section 17.8): `color`, lineOutlineMix of the way to
		/// the outline's.
		cedar::Color lineColor(const cedar::Color& color) const {
			const float mix = config.walls.lineOutlineMix;
			return {
				color.r + (config.outlineColor.r - color.r) * mix,
				color.g + (config.outlineColor.g - color.g) * mix,
				color.b + (config.outlineColor.b - color.b) * mix,
				1.0F,
			};
		}

		static constexpr glm::vec2 kSouth{0.0F, 1.0F};

		construction::ConstructionWorld world;
		assets::ViewConfig				config;
		std::int64_t					liftMicrometers = 0;
		cedar::Color					floorColor;
		cedar::Color					jointColor;
	};

	TEST_F(FloorViewTest, FaceOnSouthEdgesOnly) {
		place(box(0, 0, 9000, 7000));
		const FloorView view = viewAt(24.0F);
		EXPECT_EQ(liftMicrometers, 52500);
		EXPECT_NEAR(assets::faceTone(kSouth, config), 0.56F, 1e-4F);
		EXPECT_EQ(view.faceEdges, 1U);
		// 9 m by the 53 mm the level draws the lift at.
		EXPECT_NEAR(areaIn(view, faceColor(kSouth)), 0.477F, 0.001F);
		EXPECT_NEAR(inkIn(view, faceColor(kSouth)), 0.477F + 9.0F / 24.0F * 0.5F, 0.001F)
			<< "and its ramp over the floor, a pixel wide along the edge they share";
		const Box face = boxIn(view, faceColor(kSouth));
		EXPECT_NEAR(face.minX, 0.0F, 1e-4F);
		EXPECT_NEAR(face.maxX, 9.0F, 1e-4F);
		EXPECT_NEAR(face.minY, 7.0F, 1e-4F);
		EXPECT_NEAR(face.maxY, 7.053F, 1e-4F);
		EXPECT_NEAR(areaIn(view, floorColor), 63.0F, 1e-3F);
		EXPECT_EQ(areaOfAnythingElse(view, {faceColor(kSouth)}), 0.0F) << "no face on the north, east, or west edge";
	}

	// Two members on one line in two floor colours: the face below them is cut where the colour changes.
	TEST_F(FloorViewTest, FaceCutWhereTheColourChanges) {
		place(box(0, 0, 4000, 4000));
		place(box(4000, 0, 8000, 4000));
		const std::vector<FloorGroup> all = groups();
		ASSERT_EQ(all.size(), 1U);
		ASSERT_EQ(all[0].members.size(), 2U);
		worldview::FloorBuild build = buildOf(all[0], 24.0F);
		const cedar::Color	  other{0.2F, 0.4F, 0.8F, 1.0F};
		build.colors[1] = other;
		const FloorView	   view = worldview::buildFloorView(build);
		const float		   tone = assets::faceTone(kSouth, config);
		const cedar::Color otherFace{other.r * tone, other.g * tone, other.b * tone, 1.0F};
		EXPECT_EQ(view.faceEdges, 2U);
		const Box west = boxIn(view, faceColor(kSouth));
		const Box east = boxIn(view, otherFace);
		EXPECT_NEAR(west.minX, 0.0F, 1e-4F);
		EXPECT_NEAR(west.maxX, 4.0F, 1e-4F);
		EXPECT_NEAR(east.minX, 4.0F, 1e-4F);
		EXPECT_NEAR(east.maxX, 8.0F, 1e-4F);
		EXPECT_NEAR(areaIn(view, faceColor(kSouth)), 4.0F * 0.053F, 0.001F);
		EXPECT_NEAR(areaIn(view, otherFace), 4.0F * 0.053F, 0.001F);
	}

	TEST_F(FloorViewTest, AngledEdgesShowLess) {
		// A square on its corner: its two lower edges each show the lift less by the edge's turn.
		place({{0, 0}, {4000, 4000}, {0, 8000}, {-4000, 4000}});
		const std::vector<FloorGroup> all = groups();
		ASSERT_EQ(all.size(), 1U);
		const std::int64_t					   liftMm = worldview::floorFaceLiftMm(liftMicrometers, config, 24.0F);
		const std::vector<worldview::FloorFace> faces = worldview::floorFaces(all[0].floor, liftMm, {});
		ASSERT_EQ(faces.size(), 2U);
		for (const worldview::FloorFace& face : faces) {
			EXPECT_NEAR(face.outward.y * static_cast<double>(liftMm) * 0.001, 0.0375, 1e-4);
			bool belowTheCorner = false;
			for (const geometry::RegionPolygon& piece : face.pieces) {
				for (const Vec2i64& point : piece.outer) {
					EXPECT_TRUE(face.outward.x > 0.0 ? point.x >= 0 : point.x <= 0) << "the two meet on the line below the south corner";
					belowTheCorner = belowTheCorner || point == Vec2i64{0, 8000 + liftMm};
				}
			}
			EXPECT_TRUE(belowTheCorner);
		}
		const glm::vec2 southEast{0.70710678F, 0.70710678F};
		const glm::vec2 southWest{-0.70710678F, 0.70710678F};
		EXPECT_NEAR(assets::faceTone(southEast, config), 0.44F, 1e-4F);
		EXPECT_NEAR(assets::faceTone(southWest, config), 0.72F, 1e-4F);
		const FloorView view = worldview::buildFloorView(buildOf(all[0], 24.0F));
		EXPECT_EQ(view.faceEdges, 2U);
		EXPECT_NEAR(areaIn(view, faceColor(southEast)), 4.0F * 0.053F, 0.004F);
		EXPECT_NEAR(areaIn(view, faceColor(southWest)), 4.0F * 0.053F, 0.004F);

		// An east edge leaning 10 degrees, its outward normal 10 degrees south of due east.
		const std::vector<geometry::RegionPolygon> leaning{{.outer = {{0, 0}, {6000, 0}, {5118, 5000}, {0, 5000}}, .holes = {}}};
		bool									   found = false;
		for (const worldview::FloorFace& face : worldview::floorFaces(leaning, liftMm, {})) {
			if (face.outward.x > 0.9) {
				found = true;
				EXPECT_NEAR(face.outward.y * static_cast<double>(liftMm) * 0.001, 0.0092, 1e-4);
				EXPECT_NEAR(areaOf(face.pieces), 0.882 * static_cast<double>(liftMm) * 0.001, 1e-3);
			}
		}
		EXPECT_TRUE(found);
	}

	TEST_F(FloorViewTest, FaceStopsAtANeighbour) {
		// The south edge of the first is half covered by the second, snapped below it.
		const FoundationId north = place(box(0, 0, 8000, 4000));
		const FoundationId south = place(box(0, 4000, 4000, 8000));
		const FloorView	   view = viewAt(24.0F);
		EXPECT_EQ(view.faceEdges, 2U) << "the uncovered half, and the second's own south edge";
		const Ring& northRing = construction::test::millimeters(world.get(north)->ring);
		const Ring& southRing = construction::test::millimeters(world.get(south)->ring);
		Box			upper;
		trianglesOf(view, faceColor(kSouth), [&](glm::vec2 first, glm::vec2 second, glm::vec2 third) {
			const glm::vec2 centre = (first + second + third) / 3.0F;
			const Vec2i64	plan{std::llround(static_cast<double>(centre.x) * 1000.0), std::llround(static_cast<double>(centre.y) * 1000.0)};
			EXPECT_EQ(geometry::pointInPolygon(plan, northRing), geometry::PointInPolygon::Outside);
			EXPECT_EQ(geometry::pointInPolygon(plan, southRing), geometry::PointInPolygon::Outside);
			if (centre.y < 5.0F) {
				for (const glm::vec2 point : {first, second, third}) {
					upper = {std::min(upper.minX, point.x), std::min(upper.minY, point.y), std::max(upper.maxX, point.x), std::max(upper.maxY, point.y)};
				}
			}
		});
		ASSERT_FALSE(upper.empty());
		EXPECT_NEAR(upper.minX, 4.0F, 1e-4F);
		EXPECT_NEAR(upper.maxX, 8.0F, 1e-4F);

		// Two the dev verb put 0.051 m apart, just too far for the gap to be closed, are two floors: the north one's face stops at the south one's edge.
		construction::ConstructionWorld apart;
		for (const Ring& ring : {box(0, 0, 4000, 4000), box(0, 4051, 4000, 8000)}) {
			const construction::CommitResult result = apart.commitFoundation(construction::test::landingFrame(), ring, "Wood");
			ASSERT_TRUE(result.ok());
			apart.setState(result.id, FoundationState::Built);
		}
		const std::vector<FloorGroup> pair = construction::floorGroups(apart, construction::piecesInReach(apart, construction::test::landingFrame()), worldview::floorFaceReachMm(liftMicrometers, config));
		ASSERT_EQ(pair.size(), 2U);
		const Box face = boxIn(worldview::buildFloorView(buildOf(pair[0], 24.0F)), faceColor(kSouth));
		ASSERT_FALSE(face.empty());
		EXPECT_NEAR(face.minY, 4.0F, 1e-4F);
		EXPECT_NEAR(face.maxY, 4.051F, 1e-4F);
	}

	TEST_F(FloorViewTest, CourtyardNorthSideOnly) {
		// Four round a 4 by 4 m courtyard: within it only its north side, the south edge of the north foundation,
		// has a face. The group's own south edge has the other.
		for (const Ring& ring : {box(0, 0, 12000, 4000), box(0, 8000, 12000, 12000), box(0, 4000, 4000, 8000)}) {
			place(ring);
		}
		// The fourth is of another material, so the group has a seam round the courtyard too.
		place(box(8000, 4000, 12000, 8000), FoundationState::Built, "Stone");
		const FloorView view = viewAt(24.0F);
		EXPECT_EQ(view.faceEdges, 2U);
		EXPECT_EQ(view.seams, 4U);
		Box within;
		trianglesOf(view, faceColor(kSouth), [&](glm::vec2 first, glm::vec2 second, glm::vec2 third) {
			if ((first.y + second.y + third.y) / 3.0F < 10.0F) {
				for (const glm::vec2 point : {first, second, third}) {
					within = {std::min(within.minX, point.x), std::min(within.minY, point.y), std::max(within.maxX, point.x), std::max(within.maxY, point.y)};
				}
			}
		});
		ASSERT_FALSE(within.empty());
		EXPECT_NEAR(within.minX, 4.0F, 1e-4F);
		EXPECT_NEAR(within.maxX, 8.0F, 1e-4F);
		EXPECT_NEAR(within.minY, 4.0F, 1e-4F);
		EXPECT_NEAR(within.maxY, 4.0525F, 0.001F);
		EXPECT_EQ(areaOfAnythingElse(view, {faceColor(kSouth)}), 0.0F);
	}

	// The same as one floor with a hole: its north side alone shows a face, nothing is filled or drawn in the open, and a
	// floor of its own standing there has its face too.
	TEST_F(FloorViewTest, AHolesNorthSideShowsAFace) {
		const FoundationId round = construction::test::floorRoundACourtyard(world, construction::test::landingFrame());
		const FloorView	   alone = viewAt(24.0F);
		EXPECT_EQ(alone.faceEdges, 2U);
		EXPECT_EQ(alone.seams, 0U);
		const auto withinOf = [&](const FloorView& view) {
			Box within;
			trianglesOf(view, faceColor(kSouth), [&](glm::vec2 first, glm::vec2 second, glm::vec2 third) {
				if ((first.y + second.y + third.y) / 3.0F < 10.0F) {
					for (const glm::vec2 point : {first, second, third}) {
						within = {
							std::min(within.minX, point.x),
							std::min(within.minY, point.y),
							std::max(within.maxX, point.x),
							std::max(within.maxY, point.y)
						};
					}
				}
			});
			return within;
		};
		const Box face = withinOf(alone);
		ASSERT_FALSE(face.empty());
		EXPECT_NEAR(face.minX, 4.0F, 1e-4F);
		EXPECT_NEAR(face.maxX, 8.0F, 1e-4F);
		EXPECT_NEAR(face.minY, 4.0F, 1e-4F);
		EXPECT_NEAR(face.maxY, 4.0525F, 0.001F);
		trianglesOf(alone, floorColor, [&](glm::vec2 first, glm::vec2 second, glm::vec2 third) {
			const glm::vec2 centre = (first + second + third) / 3.0F;
			EXPECT_FALSE(centre.x > 4.0F && centre.x < 8.0F && centre.y > 4.0F && centre.y < 8.0F) << centre.x << ", " << centre.y;
		});

		const FoundationId			  standing = place(box(5000, 5000, 7000, 7000), FoundationState::Built, "Stone");
		const std::vector<FloorGroup> all = groups();
		ASSERT_EQ(all.size(), 2U);
		for (const FloorGroup& group : all) {
			const FloorView view = worldview::buildFloorView(buildOf(group, 24.0F));
			const Box		shown = withinOf(view);
			ASSERT_FALSE(shown.empty());
			if (group.members.front().id == round) {
				EXPECT_EQ(view.faceEdges, 2U);
				EXPECT_NEAR(shown.maxX, 8.0F, 1e-4F);
			} else {
				EXPECT_EQ(group.members.front().id, standing);
				EXPECT_EQ(view.faceEdges, 1U);
				EXPECT_NEAR(shown.minX, 0.0F, 1e-4F) << "from its own corner";
				EXPECT_NEAR(shown.maxX, 2.0F, 1e-4F);
				EXPECT_NEAR(shown.minY, 2.0F, 1e-4F);
			}
		}
	}

	TEST_F(FloorViewTest, FaceByLevel) {
		EXPECT_EQ(worldview::floorFaceLiftMm(liftMicrometers, config, 24.0F), 53) << "52.5 mm, the half going up";
		EXPECT_EQ(worldview::floorFaceLiftMm(liftMicrometers, config, 16.0F), 63) << "held at a pixel, 62.5 mm";
		EXPECT_EQ(worldview::floorFaceLiftMm(liftMicrometers, config, 8.0F), 0);
		EXPECT_EQ(worldview::floorFaceReachMm(liftMicrometers, config), 63);
		// A half goes up whichever side of it the two values fall as they are held in binary: 0.25 m at 0.35 is
		// 87.5 mm, and the single-precision product is under it.
		EXPECT_LT(static_cast<double>(0.25F * config.heightRatio), 0.0875);
		EXPECT_EQ(worldview::floorLiftMicrometers(0.25F, config), 87500);
		EXPECT_EQ(worldview::floorFaceLiftMm(87500, config, 24.0F), 88);

		place(box(0, 0, 9000, 7000));
		const FloorView zoomedOut = viewAt(8.0F);
		EXPECT_EQ(zoomedOut.faceEdges, 0U);
		EXPECT_TRUE(boxIn(zoomedOut, faceColor(kSouth)).empty());
	}

	TEST_F(FloorViewTest, JointsByLevel) {
		const assets::FloorboardsLook& look = *assets::ConstructionRegistry::Get().getMaterial("Wood")->floorPattern.floorboards;
		EXPECT_FLOAT_EQ(worldview::floorJointMeters(look, config, 16.0F), 0.0625F);
		EXPECT_FLOAT_EQ(worldview::floorJointMeters(look, config, 24.0F), 1.0F / 24.0F);
		EXPECT_FLOAT_EQ(worldview::floorJointMeters(look, config, 160.0F), 0.01F);
		EXPECT_EQ(worldview::floorJointMeters(look, config, 8.0F), 0.0F) << "rows 2 px apart are under boardMinimumPixels";

		place(box(0, 0, 9000, 7000));
		// 27 row joints, each the width of the floor.
		const FloorView reference = viewAt(24.0F);
		EXPECT_GT(reference.joints, 27U + 28U * 4U);
		EXPECT_GT(inkIn(reference, jointColor), 27.0F * 9.0F / 24.0F);
		EXPECT_GT(inkIn(viewAt(16.0F), jointColor), 27.0F * 9.0F / 16.0F);
		EXPECT_EQ(areaIn(reference, jointColor), 0.0F) << "a joint a pixel wide is its centre line and a ramp either side";
		EXPECT_GT(areaIn(viewAt(160.0F), jointColor), 0.0F) << "wider than a pixel, it is whole between its ramps";
		// At 8 the floor is its flat fill and the line round it.
		const FloorView zoomedOut = viewAt(8.0F);
		EXPECT_EQ(zoomedOut.joints, 0U);
		EXPECT_EQ(inkIn(zoomedOut, jointColor), 0.0F);
		EXPECT_NEAR(areaIn(zoomedOut, floorColor), 63.0F, 1e-3F);
		EXPECT_EQ(areaOfAnythingElse(zoomedOut, {lineColor(floorColor)}), 0.0F);
	}

	// Sections 17.7 and 17.8 under `partOutline heldFromPixelsPerMeter`, 24. A 9 by 7 m floor, 32 m round.
	// - At the 8 level, which draws no face, its edge is one line a pixel wide (0.125 m) in the floor's colour
	//   lineOutlineMix of the way to the outline's, and nothing is drawn in the outline's colour.
	// - At the 16 level the south face, held at a pixel (63 mm), is that line colour, lighter than its 0.56 tone, and
	//   the silhouette round the floor and the face, 32.126 m, is strokeWallFraction of the face's height, 6.9 mm, where
	//   the hold would make it 62.5.
	// - At the 24 level nothing changes: the face is toned and the silhouette is held at a pixel.
	// A seam's top stroke, 3 m here at 0.8, is its own 0.025 m under the limit and held at a pixel from it. Two members
	// in two colours each have their own line along their own edges, 17 m of the outline each.
	TEST_F(FloorViewTest, FarLevelsGiveUpTheDarkEdge) {
		const cedar::Color line = lineColor(floorColor);
		place(box(0, 0, 9000, 7000));
		const FloorView farOut = viewAt(8.0F);
		EXPECT_NEAR(inkIn(farOut, line), 32.0F * 0.125F, 0.05F);
		EXPECT_EQ(inkIn(farOut, config.outlineColor), 0.0F);

		const FloorView nearer = viewAt(16.0F);
		EXPECT_EQ(nearer.faceEdges, 1U);
		EXPECT_NEAR(areaIn(nearer, line), 9.0F * 0.063F, 0.001F);
		EXPECT_EQ(areaIn(nearer, faceColor(kSouth)), 0.0F);
		EXPECT_NEAR(inkIn(nearer, config.outlineColor), 32.126F * config.walls.strokeWallFraction * 0.063F, 0.005F);

		const FloorView reference = viewAt(24.0F);
		EXPECT_NEAR(areaIn(reference, faceColor(kSouth)), 9.0F * 0.053F, 0.001F);
		EXPECT_EQ(inkIn(reference, line), 0.0F);
		EXPECT_NEAR(inkIn(reference, config.outlineColor), 32.106F / 24.0F, 0.02F);

		// The shipped top stroke is the outline's colour at its own opacity; here it is told apart.
		config.outlineTopColor = {1.0F, 0.0F, 1.0F, config.outlineTopColor.a};
		world = construction::ConstructionWorld();
		place(box(0, 0, 4000, 6000));
		place(box(4000, 3000, 8000, 9000));
		const float opacity = config.outlineTopColor.a;
		EXPECT_NEAR(inkIn(viewAt(16.0F), config.outlineTopColor), 3.0F * config.outlineTopWidthMeters * opacity, 0.002F);
		EXPECT_NEAR(inkIn(viewAt(24.0F), config.outlineTopColor), 3.0F / 24.0F * opacity, 0.002F);

		const std::vector<FloorGroup> all = groups();
		ASSERT_EQ(all.size(), 1U);
		ASSERT_EQ(all[0].members.size(), 2U);
		worldview::FloorBuild build = buildOf(all[0], 8.0F);
		const cedar::Color	  other{0.2F, 0.4F, 0.8F, 1.0F};
		build.colors[1] = other;
		const FloorView twoColors = worldview::buildFloorView(build);
		EXPECT_NEAR(inkIn(twoColors, line), 17.0F * 0.125F, 0.05F);
		EXPECT_NEAR(inkIn(twoColors, lineColor(other)), 17.0F * 0.125F, 0.05F);
		EXPECT_EQ(inkIn(twoColors, config.outlineColor), 0.0F);
	}

	TEST_F(FloorViewTest, SeamIsTheTopStroke) {
		// Two that share 3 m of an edge, from y 3 to y 6 along x 4, at a level where a stroke is narrower than the lift.
		place(box(0, 0, 4000, 6000));
		place(box(4000, 3000, 8000, 9000));
		const FloorView view = viewAt(160.0F);
		EXPECT_EQ(view.seams, 1U);
		EXPECT_EQ(view.faceEdges, 2U);
		// The seam's stroke covers its middle, where no silhouette runs.
		const glm::vec2 middle{4.0F, 4.5F};
		bool			seamStroked = false;
		const auto		side = [](glm::vec2 from, glm::vec2 to, glm::vec2 point) {
			 return (to.x - from.x) * (point.y - from.y) - (to.y - from.y) * (point.x - from.x);
		};
		for (const cedar::TessellatedMesh& chunk : view.chunks) {
			for (std::size_t index = 0; index + 2 < chunk.indices.size(); index += 3) {
				const glm::vec2 first = chunk.vertices[chunk.indices[index]];
				const glm::vec2 second = chunk.vertices[chunk.indices[index + 1]];
				const glm::vec2 third = chunk.vertices[chunk.indices[index + 2]];
				const float		sides[3] = {side(first, second, middle), side(second, third, middle), side(third, first, middle)};
				const bool		covers = (sides[0] >= 0.0F && sides[1] >= 0.0F && sides[2] >= 0.0F) || (sides[0] <= 0.0F && sides[1] <= 0.0F && sides[2] <= 0.0F);
				seamStroked = seamStroked || (covers && sameTint(chunk.colors[chunk.indices[index]], config.outlineTopColor));
			}
			for (std::size_t index = 0; index < chunk.vertices.size(); ++index) {
				const glm::vec2		point = chunk.vertices[index];
				const cedar::Color& color = chunk.colors[index];
				if (!sameTint(color, config.outlineColor) && !sameTint(color, config.outlineTopColor)) {
					continue;
				}
				// A stroke's vertices: on the seam, or round the floor and its faces together. None runs along a south
				// edge between the floor and its own face (y 6 from x 0 to 4, y 9 from x 4 to 8).
				const bool firstEdge = point.x > 0.2F && point.x < 3.8F && std::abs(point.y - 6.0F) < 0.02F;
				const bool secondEdge = point.x > 4.2F && point.x < 7.8F && std::abs(point.y - 9.0F) < 0.02F;
				EXPECT_FALSE(firstEdge || secondEdge) << point.x << "," << point.y;
			}
		}
		EXPECT_TRUE(seamStroked);
	}

	TEST_F(FloorViewTest, ChunksCutBetweenFoundations) {
		// Three in a row under a budget one of them fills: a chunk each, the faces and strokes after the last, drawing
		// what the uncut view draws.
		place(box(0, 0, 4000, 4000));
		place(box(4000, 0, 8000, 4000));
		place(box(8000, 0, 12000, 4000));
		const std::vector<FloorGroup> all = groups();
		ASSERT_EQ(all.size(), 1U);
		const FloorView		  whole = worldview::buildFloorView(buildOf(all[0], 24.0F));
		worldview::FloorBuild build = buildOf(all[0], 24.0F);
		build.chunkVertexBudget = 300;
		build.chunkVertexLimit = 400;
		const FloorView cut = worldview::buildFloorView(build);
		EXPECT_EQ(whole.chunks.size(), 1U);
		EXPECT_GE(cut.chunks.size(), 3U);
		for (const cedar::TessellatedMesh& chunk : cut.chunks) {
			EXPECT_LE(chunk.vertices.size(), 400U);
			for (const std::uint16_t index : chunk.indices) {
				ASSERT_LT(index, chunk.vertices.size());
			}
		}
		EXPECT_NEAR(areaIn(cut, floorColor), areaIn(whole, floorColor), 1e-3F);
		EXPECT_NEAR(inkIn(cut, jointColor), inkIn(whole, jointColor), 1e-3F);
		EXPECT_NEAR(areaIn(cut, faceColor(kSouth)), areaIn(whole, faceColor(kSouth)), 1e-4F);
		EXPECT_EQ(cut.joints, whole.joints);
	}

} // namespace
