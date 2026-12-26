#include "FloorShape.h"
#include <construction/ConstructionPoints.test.h>

#include "ConstructionValidator.h"
#include "SnapTestFixtures.h"
#include "ConstructionWorld.h"

#include <assets/ConstructionRegistry.h>
#include <boolean/RingBoolean.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>
#include <construction/StructureFrame.h>

namespace {

	using construction::ConstructionWorld;
	using construction::FloorDirectionRule;
	using construction::FloorGroup;
	using construction::FoundationId;
	using construction::FoundationState;
	using geometry::Ring;
	using geometry::Vec2i64;

	// The shipped rule: runs within 0.25 m tie, and a run under 1.8 m sets nothing.
	constexpr FloorDirectionRule kRule{.toleranceMm = 250, .minimumRunMm = 1800};

	// The deepest a step's face reaches at the shipped config, in millimetres.
	constexpr std::int64_t kFaceReachMm = 63;

	Ring box(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
		return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
	}

	Ring turned(const Ring& ring, double degrees) {
		const double radians = degrees * std::numbers::pi / 180.0;
		Ring		 out;
		for (const Vec2i64& point : ring) {
			const auto x = static_cast<double>(point.x);
			const auto y = static_cast<double>(point.y);
			out.push_back({std::llround(x * std::cos(radians) - y * std::sin(radians)), std::llround(x * std::sin(radians) + y * std::cos(radians))});
		}
		return out;
	}

	// An ellipse of `edges` edges, its long axis `degrees` from east.
	Ring ellipse(double longMm, double shortMm, int edges, double degrees) {
		Ring ring;
		for (int index = 0; index < edges; ++index) {
			const double angle = 2.0 * std::numbers::pi * index / edges;
			ring.push_back({std::llround(0.5 * longMm * std::cos(angle)), std::llround(0.5 * shortMm * std::sin(angle))});
		}
		return turned(ring, degrees);
	}

	// How far a direction is from a line `degrees` from east, in degrees, whichever way either points.
	double degreesFrom(const Vec2i64& direction, double degrees) {
		const double angle = std::atan2(static_cast<double>(direction.y), static_cast<double>(direction.x)) * 180.0 / std::numbers::pi;
		const double apart = std::fmod(std::abs(angle - degrees), 180.0);
		return std::min(apart, 180.0 - apart);
	}

	FoundationId place(ConstructionWorld& world, const Ring& ring, FoundationState state = FoundationState::Built, const std::string& material = "Wood") {
		const construction::CommitResult result = world.commitFoundation(construction::test::drawing::landingFrame(), ring, material);
		EXPECT_TRUE(result.ok());
		world.setState(result.id, state);
		return result.id;
	}

	TEST(FloorShape, SnappedFoundationsAreOneGroup) {
		{
			// Two that share 3 m of a 6 m edge.
			ConstructionWorld world;
			place(world, box(0, 0, 4000, 6000));
			place(world, box(4000, 3000, 8000, 9000));
			const std::vector<FloorGroup> groups = construction::floorGroups(world, construction::piecesInReach(world, construction::test::drawing::landingFrame()), kFaceReachMm);
			ASSERT_EQ(groups.size(), 1U);
			EXPECT_EQ(groups[0].members.size(), 2U);
			ASSERT_EQ(groups[0].floor.size(), 1U);
			EXPECT_TRUE(groups[0].floor[0].holes.empty());
			ASSERT_EQ(groups[0].seams.size(), 1U);
			const Vec2i64 along = groups[0].seams[0][1] - groups[0].seams[0][0];
			EXPECT_EQ(along.x, 0);
			EXPECT_EQ(std::llabs(along.y), 3000);
			EXPECT_EQ(groups[0].origin, (Vec2i64{0, 0}));
		}
		{
			// Two along a 37 degree edge, the second's corners 0.6 mm off the first's line.
			ConstructionWorld world;
			place(world, {{0, 0}, {4000, 3000}, {0, 3000}});
			place(world, {{1001, 750}, {3001, 750}, {3001, 2250}});
			const std::vector<FloorGroup> groups = construction::floorGroups(world, construction::piecesInReach(world, construction::test::drawing::landingFrame()), kFaceReachMm);
			ASSERT_EQ(groups.size(), 1U);
			ASSERT_EQ(groups[0].floor.size(), 1U) << "no sliver between them splits the floor";
			EXPECT_TRUE(groups[0].floor[0].holes.empty());
			EXPECT_EQ(groups[0].seams.size(), 1U);
		}
		{
			// Two 1 m apart, and a blueprint against a built one.
			ConstructionWorld world;
			place(world, box(0, 0, 4000, 4000));
			place(world, box(5000, 0, 9000, 4000));
			place(world, box(0, 4000, 4000, 8000), FoundationState::Blueprint);
			const std::vector<FloorGroup> groups = construction::floorGroups(world, construction::piecesInReach(world, construction::test::drawing::landingFrame()), kFaceReachMm);
			ASSERT_EQ(groups.size(), 2U);
			EXPECT_EQ(groups[0].members.size(), 1U);
			EXPECT_EQ(groups[1].members.size(), 1U);
			EXPECT_TRUE(groups[0].seams.empty());
			EXPECT_TRUE(groups[0].neighbours.empty()) << "a metre is past the face's reach";
		}
	}

	TEST(FloorShape, CornerTouchIsTwoGroups) {
		const Ring first = box(0, 0, 4000, 4000);
		const Ring second = box(4000, 4000, 8000, 8000);
		EXPECT_FALSE(geometry::ringsTouch(first, second, construction::kFoundationTouchToleranceMm));
		EXPECT_FALSE(geometry::ringsTouch(second, first, construction::kFoundationTouchToleranceMm));

		ConstructionWorld world;
		place(world, first);
		// The pair is still one the player may place: the corner touches, so it is no sliver.
		const assets::ConstraintConfig			   constraints;
		const construction::ConstructionValidator validator(constraints, world, construction::test::drawing::landingFrame());
		EXPECT_TRUE(validator.validateRing(construction::snap_test::stored({{4.0F, 4.0F}, {8.0F, 4.0F}, {8.0F, 8.0F}, {4.0F, 8.0F}}), "Wood").ok());
		place(world, second);
		EXPECT_EQ(construction::floorGroups(world, construction::piecesInReach(world, construction::test::drawing::landingFrame()), kFaceReachMm).size(), 2U);
	}

	TEST(FloorShape, RingsTouchNeedsASharedStretch) {
		// A notch in the first ring, bridged by an edge of the second whose two ends lie on the first: the bridge
		// lies along nothing, and the two share only the two points.
		const Ring notched{{0, 0}, {4000, 0}, {4000, 1000}, {3000, 2000}, {4000, 3000}, {4000, 4000}, {0, 4000}};
		const Ring bridging = box(4000, 1000, 8000, 3000);
		EXPECT_FALSE(geometry::ringsTouch(notched, bridging, construction::kFoundationTouchToleranceMm));
		// Moved up to lie along the first's east edge above the notch, it shares a metre of it.
		const Ring along = box(4000, 0, 8000, 1000);
		EXPECT_TRUE(geometry::ringsTouch(notched, along, construction::kFoundationTouchToleranceMm));
		EXPECT_TRUE(geometry::ringsTouch(along, notched, construction::kFoundationTouchToleranceMm));
	}

	TEST(FloorShape, CourtyardIsOneGroupWithAHole) {
		const std::vector<Ring> rings{box(0, 0, 12000, 4000), box(0, 8000, 12000, 12000), box(0, 4000, 4000, 8000), box(8000, 4000, 12000, 8000)};
		ConstructionWorld		world;
		// The last of another material, so that they stay four.
		for (const Ring& ring : rings) {
			place(world, ring, FoundationState::Built, &ring == &rings.back() ? "Stone" : "Wood");
		}
		const std::vector<FloorGroup> groups = construction::floorGroups(world, construction::piecesInReach(world, construction::test::drawing::landingFrame()), kFaceReachMm);
		ASSERT_EQ(groups.size(), 1U);
		EXPECT_EQ(groups[0].members.size(), 4U);
		ASSERT_EQ(groups[0].floor.size(), 1U);
		ASSERT_EQ(groups[0].floor[0].holes.size(), 1U);
		EXPECT_NEAR(std::abs(geometry::signedAreaSquareMeters(groups[0].floor[0].holes[0])), 16.0, 1e-6);
		EXPECT_EQ(groups[0].seams.size(), 4U);
	}

	TEST(FloorShape, AFloorWithAHoleIsItsRingsAndTheFloorsInItsCourtyard) {
		const Ring		   hole{{3000, 3000}, {3000, 7000}, {7000, 7000}, {7000, 3000}};
		ConstructionWorld  world;
		const FoundationId round = place(world, box(0, 0, 10000, 10000));
		const auto		   groupsOf = [&world] {
			return construction::floorGroups(world, construction::piecesInReach(world, construction::test::drawing::landingFrame()), kFaceReachMm);
		};
		const std::uint64_t solidHash = construction::builtFloorsHash(world);
		const std::uint64_t solidShape = groupsOf().front().shapeHash;
		ASSERT_EQ(
			world.reshapeFoundation(round, construction::test::drawing::landingFrame(), geometry::RegionPolygon{box(0, 0, 10000, 10000), {hole}}),
			construction::CommitStatus::Ok
		);
		EXPECT_NE(construction::builtFloorsHash(world), solidHash);
		std::vector<FloorGroup> groups = groupsOf();
		ASSERT_EQ(groups.size(), 1U);
		EXPECT_NE(groups[0].shapeHash, solidShape);
		ASSERT_EQ(groups[0].floor.size(), 1U);
		EXPECT_NEAR(geometry::regionAreaSquareMeters(groups[0].floor[0]), 84.0, 1e-6);

		// One of stone along two of its sides is of the group, its corners on the hole's ring.
		const FoundationId inside = place(world, box(3000, 3000, 5000, 6000), FoundationState::Built, "Stone");
		groups = groupsOf();
		ASSERT_EQ(groups.size(), 1U);
		EXPECT_EQ(groups[0].seams.size(), 2U);
		ASSERT_EQ(groups[0].members.size(), 2U);
		ASSERT_EQ(groups[0].members[0].holes.size(), 1U);
		EXPECT_EQ(groups[0].members[0].holes[0].size(), 6U);
		ASSERT_EQ(groups[0].floor.size(), 1U);
		EXPECT_NEAR(geometry::regionAreaSquareMeters(groups[0].floor[0]), 90.0, 1e-6);

		// One a hand clear of the hole's edge is another, and each is the other's neighbour.
		world.removeFoundation(inside);
		(void)place(world, box(3050, 4000, 5000, 6000), FoundationState::Built, "Stone");
		groups = groupsOf();
		ASSERT_EQ(groups.size(), 2U);
		EXPECT_EQ(groups[0].neighbours.size(), 1U);
		ASSERT_EQ(groups[1].neighbours.size(), 1U);
		EXPECT_EQ(groups[1].neighbours[0].holes, std::vector<Ring>{hole});
	}

	TEST(FloorShape, DevPairCloseButApart) {
		// 0.06 m apart, as only the dev verb places them: two floors, each in reach of the other's faces.
		ConstructionWorld world;
		const FoundationId north = place(world, box(0, 0, 4000, 4000));
		const FoundationId south = place(world, box(0, 4060, 4000, 8000));
		const std::vector<FloorGroup> groups = construction::floorGroups(world, construction::piecesInReach(world, construction::test::drawing::landingFrame()), kFaceReachMm);
		ASSERT_EQ(groups.size(), 2U);
		EXPECT_EQ(groups[0].members[0].id, north);
		ASSERT_EQ(groups[0].neighbours.size(), 1U);
		EXPECT_EQ(groups[0].neighbours[0].outer, world.get(south)->ringMillimeters);
		ASSERT_EQ(groups[1].neighbours.size(), 1U);
		// A neighbour's ring is in the group's hash: the group is built again when the neighbour goes.
		const std::uint64_t hash = groups[0].shapeHash;
		world.removeFoundation(south);
		const std::vector<FloorGroup> alone = construction::floorGroups(world, construction::piecesInReach(world, construction::test::drawing::landingFrame()), kFaceReachMm);
		ASSERT_EQ(alone.size(), 1U);
		EXPECT_NE(alone[0].shapeHash, hash);
	}

	TEST(FloorShape, FloorDirectionIsTheLongestRun) {
		// 9 by 7 m turned 31 degrees: along its 9 m sides.
		const Vec2i64 direction = construction::floorDirectionOf(turned(box(0, 0, 9000, 7000), 31.0), kRule);
		EXPECT_LT(degreesFrom(direction, 31.0), 0.01);
		EXPECT_GT(direction.x, 0);
		EXPECT_NEAR(construction::floorBearingDegrees(direction), 121.0, 0.01);

		// An extra corner in a long side joins into the same run.
		const Ring split{{0, 0}, {4000, 0}, {9000, 0}, {9000, 7000}, {0, 7000}};
		EXPECT_LT(degreesFrom(construction::floorDirectionOf(turned(split, 31.0), kRule), 31.0), 0.01);
	}

	TEST(FloorShape, FloorDirectionFallsBackToTheBoundingRectangle) {
		// No edge of these is a run of 1.8 m, so the smallest rectangle round each sets its direction, to within half
		// an edge's turn (2.8 degrees of 64 edges).
		const Ring ellipse8x5At20 = ellipse(8000.0, 5000.0, 64, 20.0);
		EXPECT_LT(degreesFrom(construction::floorDirectionOf(ellipse8x5At20, kRule), 20.0), 2.8);
		EXPECT_LT(degreesFrom(construction::floorDirectionOf(ellipse(8000.0, 5000.0, 64, 0.0), kRule), 0.0), 2.8);

		Ring ellipse8x5At20Nudged = ellipse8x5At20;
		ellipse8x5At20Nudged[11].x += 5;
		EXPECT_LT(degreesFrom(construction::floorDirectionOf(ellipse8x5At20Nudged, kRule), 20.0), 2.8);

		// A rectangle with no long side runs east to west exactly.
		const Ring circle4m64 = ellipse(4000.0, 4000.0, 64, 0.0);
		EXPECT_EQ(construction::floorDirectionOf(circle4m64, kRule), (Vec2i64{1, 0}));
		const Ring octagon3m = turned(ellipse(3247.0, 3247.0, 8, 0.0), 22.5); // 3 m across its flats, each edge 1.24 m
		EXPECT_EQ(construction::floorDirectionOf(octagon3m, kRule), (Vec2i64{1, 0}));

		const construction::MinimumAreaRectangle rectangle = construction::minimumAreaRectangle(turned(box(0, 0, 8000, 5000), 20.0));
		EXPECT_NEAR(std::max(rectangle.alongMm, rectangle.acrossMm), 8000.0, 2.0);
		EXPECT_NEAR(std::min(rectangle.alongMm, rectangle.acrossMm), 5000.0, 2.0);
	}

	TEST(FloorShape, FloorDirectionTies) {
		EXPECT_DOUBLE_EQ(construction::floorBearingDegrees(construction::floorDirectionOf(box(0, 0, 5000, 5000), kRule)), 90.0);
		// 5.2 m north to south is within the tolerance of 5 m east to west, and east to west wins a tie.
		EXPECT_DOUBLE_EQ(construction::floorBearingDegrees(construction::floorDirectionOf(box(0, 0, 5000, 5200), kRule)), 90.0);
		EXPECT_DOUBLE_EQ(construction::floorBearingDegrees(construction::floorDirectionOf(box(0, 0, 5000, 5300), kRule)), 0.0);
		// Turned 45 degrees, both runs are as far from east to west: the one from south-west to north-east.
		const Vec2i64 diagonal = construction::floorDirectionOf({{0, 0}, {4000, 4000}, {0, 8000}, {-4000, 4000}}, kRule);
		EXPECT_GT(diagonal.x, 0);
		EXPECT_EQ(diagonal.y, -diagonal.x);
		EXPECT_DOUBLE_EQ(construction::floorBearingDegrees(diagonal), 45.0);
		// An L of two 6 m runs.
		const Ring corner{{0, 0}, {6000, 0}, {6000, 2000}, {2000, 2000}, {2000, 6000}, {0, 6000}};
		EXPECT_DOUBLE_EQ(construction::floorBearingDegrees(construction::floorDirectionOf(corner, kRule)), 90.0);
	}

} // namespace
