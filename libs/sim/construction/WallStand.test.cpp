#include "WallSides.h"
#include <construction/ConstructionPoints.test.h>
#include <ecs/PlaceRounding.test.h>
#include "WallStand.h"

#include "ConstructionWorld.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

using namespace construction;
using assets::ConstructionRegistry;
using geometry::Vec2i64;

namespace {

	constexpr float kAgentRadius = 0.3F;

	// Tests write places in metres from the landing; stands take and give world points.
	world::WorldPoint pointAt(glm::vec2 meters) {
		return ecs::test::kLanding + meters;
	}
	glm::vec2 metersOf(const world::WorldPoint& point) {
		return world::offset(ecs::test::kLanding, point);
	}

	class WallStandTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
			ASSERT_TRUE(ConstructionRegistry::Get().load(folder.string()));
		}
		void TearDown() override { ConstructionRegistry::Get().clear(); }

		// A Standard Wood wall from `from` to `to` (mm) on `host`, built unless asked for a blueprint. A wall split
		// by it keeps its own state.
		SegmentId wall(Vec2i64 from, Vec2i64 to, bool built = true, FoundationId host = kInvalidFoundation) {
			const SegmentCommitResult result = world.commitSegment(construction::test::landingFrame(), from, to, "Wood", "Standard", host, world.version());
			EXPECT_TRUE(result.ok());
			if (built) {
				for (const SegmentId id : result.createdSegments) {
					world.setSegmentState(id, FoundationState::Built);
				}
			}
			return between(from, to);
		}

		// The segment joining the vertices at `from` and `to`.
		SegmentId between(Vec2i64 from, Vec2i64 to) const {
			const VertexId first = world.vertexAt(construction::test::at(from));
			const VertexId second = world.vertexAt(construction::test::at(to));
			for (const SegmentId id : world.segmentsOfVertex(first)) {
				const WallSegment* segment = world.getSegment(id);
				if ((segment->v0 == first && segment->v1 == second) || (segment->v0 == second && segment->v1 == first)) {
					return id;
				}
			}
			ADD_FAILURE() << "no segment between the two points";
			return kInvalidSegment;
		}

		OpeningId opening(SegmentId host, float fraction, const char* type, bool built = true) {
			const OpeningId id = world.addOpening(host, fraction, type, "Wood", "Regular");
			EXPECT_NE(id, kInvalidOpening);
			if (built) {
				world.setOpeningState(id, FoundationState::Built);
			}
			return id;
		}

		// Three built walls of the square from (left, bottom) to (right, top) and the fourth, its left side
		// (left, top) to (left, bottom), as a blueprint: the segment that closes it.
		SegmentId squareClosedBy(std::int64_t left, std::int64_t bottom, std::int64_t right, std::int64_t top) {
			wall({left, bottom}, {right, bottom});
			wall({right, bottom}, {right, top});
			wall({right, top}, {left, top});
			return wall({left, top}, {left, bottom}, false);
		}

		// Two built 4 m square foundations meeting along x = 4000: the west one first.
		std::array<FoundationId, 2> foundationPair() {
			std::array<FoundationId, 2> ids{};
			for (const std::int64_t left : {std::int64_t{0}, std::int64_t{4000}}) {
				const CommitResult result =
					world.commitFoundation(construction::test::landingFrame(), geometry::Ring{{left, 0}, {left + 4000, 0}, {left + 4000, 4000}, {left, 4000}}, "Wood");
				EXPECT_TRUE(result.ok());
				world.setState(result.id, FoundationState::Built);
				ids[left == 0 ? 0 : 1] = result.id;
			}
			return ids;
		}

		ConstructionWorld world;
	};

	// Its one stand, which must lie toward `side` from the segment's midpoint.
	void expectOneStandToward(const std::vector<WallStand>& stands, glm::vec2 side) {
		ASSERT_EQ(stands.size(), 1U);
		EXPECT_GT(glm::dot(world::offset(stands.front().midpoint, stands.front().standPoint(kAgentRadius)), side), 0.0F);
	}

	// A wall whose ends are joined by nothing built (here two built walls and an unbuilt one) closes
	// nothing: a stand each side, beside its midpoint and clear of its band.
	TEST_F(WallStandTest, AWallThatClosesNothingHasAStandBesideItEachSide) {
		wall({0, 0}, {4000, 0});
		wall({4000, 0}, {4000, 4000}, false);
		wall({4000, 4000}, {0, 4000});
		const SegmentId segment = wall({0, 4000}, {0, 0}, false);
		const auto		stands = wallStands(world, segment);
		ASSERT_EQ(stands.size(), 2U);
		const float		   halfThickness = 0.1F; // Wood Standard, 0.20 m
		const world::Frame landing = construction::test::landingFrame();
		for (const WallStand& stand : stands) {
			EXPECT_NEAR(metersOf(stand.midpoint).x, 0.0F, ecs::test::kPlaceRoundingMeters);
			EXPECT_NEAR(metersOf(stand.midpoint).y, 2.0F, ecs::test::kPlaceRoundingMeters);
			EXPECT_NEAR(stand.halfLengthMeters, 2.0F, ecs::test::kPlaceRoundingMeters);
			const world::WorldPoint point = stand.standPoint(kAgentRadius);
			EXPECT_NEAR(std::abs(metersOf(point).x), halfThickness + kAgentRadius + WallStand::kStandMarginMeters, ecs::test::kPlaceRoundingMeters);
			EXPECT_TRUE(stand.serves(point, point, kAgentRadius));
			EXPECT_FALSE(wallBand(world, landing, *world.getSegment(segment))->overlaps(landing.meters(point), kAgentRadius));
		}
		EXPECT_LT(glm::dot(stands[0].outward, stands[1].outward), 0.0F) << "one on each side";
	}

	TEST_F(WallStandTest, TheSegmentClosingADoorlessSquareIsBuiltFromOutside) {
		expectOneStandToward(wallStands(world, squareClosedBy(0, 0, 4000, 4000)), {-1.0F, 0.0F});
	}

	TEST_F(WallStandTest, ALoopWithABuiltDoorLeavesBothSides) {
		const SegmentId closing = squareClosedBy(0, 0, 4000, 4000);
		opening(between({0, 0}, {4000, 0}), 0.5F, "Door");
		EXPECT_EQ(wallStands(world, closing).size(), 2U);
	}

	// A door blueprint is no door until it is built, and a window and a locked door let nobody through.
	TEST_F(WallStandTest, ADoorBlueprintAWindowOrALockedDoorIsNoWayOut) {
		const SegmentId closing = squareClosedBy(0, 0, 4000, 4000);
		opening(between({0, 0}, {4000, 0}), 0.3F, "Door", false);
		opening(between({4000, 4000}, {0, 4000}), 0.5F, "Window");
		expectOneStandToward(wallStands(world, closing), {-1.0F, 0.0F});

		const OpeningId door = opening(between({4000, 0}, {4000, 4000}), 0.5F, "Door");
		ASSERT_TRUE(world.setDoorSetting(door, DoorSetting::LockedClosed));
		expectOneStandToward(wallStands(world, closing), {-1.0F, 0.0F});
		EXPECT_TRUE(WallClosure(world, closing).shutsIn(pointAt({2.0F, 2.0F})));
		for (const DoorSetting setting : {DoorSetting::Ordinary, DoorSetting::AlwaysOpen}) {
			ASSERT_TRUE(world.setDoorSetting(door, setting));
			EXPECT_EQ(wallStands(world, closing).size(), 2U);
		}
	}

	// Doors join room to room: the divider's west side opens through a door into a room with a door
	// outside, its east side onto nothing.
	TEST_F(WallStandTest, ADoorIntoARoomWithAWayOutIsAWayOut) {
		wall({0, 0}, {9000, 0});
		wall({9000, 0}, {9000, 4000});
		wall({9000, 4000}, {0, 4000});
		const SegmentId west = wall({0, 4000}, {0, 0});
		opening(west, 0.5F, "Door");
		opening(wall({3000, 0}, {3000, 4000}), 0.5F, "Door");
		expectOneStandToward(wallStands(world, wall({6000, 0}, {6000, 4000}, false)), {-1.0F, 0.0F});
	}

	TEST_F(WallStandTest, ARoomInsideARoomWithADoorIsBuiltFromTheOuterRoom) {
		wall({0, 0}, {10000, 0});
		wall({10000, 0}, {10000, 10000});
		wall({10000, 10000}, {0, 10000});
		wall({0, 10000}, {0, 0});
		opening(between({0, 0}, {10000, 0}), 0.5F, "Door");
		expectOneStandToward(wallStands(world, squareClosedBy(3000, 3000, 6000, 6000)), {-1.0F, 0.0F});
	}

	// Sealed either way: no side is better, so both are left and the builder takes the nearer.
	TEST_F(WallStandTest, ARoomInsideADoorlessRoomLeavesBothSides) {
		wall({0, 0}, {10000, 0});
		wall({10000, 0}, {10000, 10000});
		wall({10000, 10000}, {0, 10000});
		wall({0, 10000}, {0, 0});
		const SegmentId closing = squareClosedBy(3000, 3000, 6000, 6000);
		EXPECT_EQ(wallStands(world, closing).size(), 2U);
		EXPECT_FALSE(WallClosure(world, closing).shutsIn(pointAt({4.5F, 4.5F}))) << "nobody is shut in when every side is sealed";
	}

	TEST_F(WallStandTest, TheSegmentClosingAConcaveLoopIsBuiltFromOutside) {
		wall({0, 0}, {6000, 0});
		wall({6000, 0}, {6000, 3000});
		wall({6000, 3000}, {3000, 3000});
		wall({3000, 3000}, {3000, 6000});
		wall({3000, 6000}, {0, 6000});
		expectOneStandToward(wallStands(world, wall({0, 6000}, {0, 0}, false)), {-1.0F, 0.0F});
	}

	// Whom completing a closing wall shuts in: anyone in the room it closes, wherever he stands in it, and
	// nobody outside it.
	TEST_F(WallStandTest, AClosingWallShutsInWhoeverIsInTheRoom) {
		const WallClosure closure(world, squareClosedBy(0, 0, 4000, 4000));
		EXPECT_TRUE(closure.shutsIn(pointAt({2.0F, 2.0F})));
		EXPECT_TRUE(closure.shutsIn(pointAt({3.7F, 0.4F})));
		EXPECT_FALSE(closure.shutsIn(pointAt({-0.6F, 2.0F})));
		EXPECT_FALSE(closure.shutsIn(pointAt({2.0F, 9.0F})));
	}

	// An L-shaped room closed by the wall from (2, 2) to (4, 2), its outside the notch below (y < 2). The
	// room lies across the wall's line (y > 2) and past its east end at the reflex corner (x > 4, y < 2).
	// Only a point beside the wall on the outside, near its stand point, serves.
	TEST_F(WallStandTest, OnlyAPointBesideTheWallOnItsOutsideServes) {
		wall({4000, 2000}, {4000, 0});
		wall({4000, 0}, {6000, 0});
		wall({6000, 0}, {6000, 6000});
		wall({6000, 6000}, {0, 6000});
		wall({0, 6000}, {0, 2000});
		wall({0, 2000}, {2000, 2000});
		const auto stands = wallStands(world, wall({2000, 2000}, {4000, 2000}, false));
		expectOneStandToward(stands, {0.0F, -1.0F});

		const WallStand& outside = stands.front();
		const float		 offset = outside.standOffset(kAgentRadius);
		const world::WorldPoint middle = outside.standPoint(kAgentRadius);
		EXPECT_TRUE(outside.serves(pointAt({3.0F, 2.0F - offset}), middle, kAgentRadius));
		EXPECT_TRUE(outside.serves(pointAt({3.1F, 2.0F - offset + 0.2F}), middle, kAgentRadius)) << "a little off the stand point";
		EXPECT_FALSE(outside.serves(pointAt({3.0F, 2.0F + offset}), middle, kAgentRadius)) << "across the wall's line, in the room";
		const auto				probes = outside.standPoints(kAgentRadius);
		const world::WorldPoint nearEnd = *std::max_element(probes.begin(), probes.end(), [](const world::WorldPoint& one, const world::WorldPoint& other) {
			return metersOf(one).x < metersOf(other).x;
		});
		ASSERT_GE(metersOf(nearEnd).x, 3.5F - ecs::test::kPlaceRoundingMeters) << "the last stand point lies toward the east end, a stand offset short of it";
		EXPECT_TRUE(outside.serves(nearEnd, nearEnd, kAgentRadius));
		EXPECT_FALSE(outside.serves(pointAt({4.05F, metersOf(nearEnd).y + 0.1F}), nearEnd, kAgentRadius)) << "past the wall's end, round the corner into the room";
		EXPECT_FALSE(outside.serves(pointAt({3.0F, 2.0F - 2.5F * offset}), middle, kAgentRadius)) << "farther than the stand offset";
	}

	// A room closed by the wall from (0, 0) to (4, 0), its outside below (y < 0), with a reflex corner at
	// (4, 0): the next wall runs back under the closing wall at 45 degrees to (2, -2), so the room wraps
	// round below the wall's east end. The stand points stop a stand offset short of either end, and a point
	// in the room the wall closes never serves, so no stand point sends a builder into it.
	TEST_F(WallStandTest, NoStandPointServesInsideTheRoomRoundAReflexCorner) {
		wall({4000, 0}, {2000, -2000});
		wall({2000, -2000}, {6000, -2000});
		wall({6000, -2000}, {6000, 4000});
		wall({6000, 4000}, {0, 4000});
		wall({0, 4000}, {0, 0});
		const auto stands = wallStands(world, wall({0, 0}, {4000, 0}, false));
		expectOneStandToward(stands, {0.0F, -1.0F});
		const WallStand& outside = stands.front();
		const float		 offset = outside.standOffset(kAgentRadius);

		for (const world::WorldPoint& probe : outside.standPoints(kAgentRadius)) {
			EXPECT_LE(std::abs(metersOf(probe).x - 2.0F), 2.0F - offset + 2.0F * ecs::test::kPlaceRoundingMeters) << "a stand offset short of the end";
		}
		const world::WorldPoint eitherWay = outside.standPoint(kAgentRadius, 0.85F * 2.0F);
		const world::WorldPoint unclamped = metersOf(eitherWay).x > 2.0F ? eitherWay : outside.standPoint(kAgentRadius, -0.85F * 2.0F);
		ASSERT_GT(metersOf(unclamped).x, 3.5F) << "a probe this far along would lie past the corner wall";
		EXPECT_TRUE(outside.shutIn(unclamped)) << "in the room, round the reflex corner";
		EXPECT_FALSE(outside.serves(unclamped, unclamped, kAgentRadius));
		EXPECT_TRUE(outside.serves(outside.standPoint(kAgentRadius), outside.standPoint(kAgentRadius), kAgentRadius));
	}

	// A short split segment, shorter than two stand offsets: every stand point is its middle.
	TEST_F(WallStandTest, AShortSegmentsStandPointsAreAllItsMiddle) {
		const auto stands = wallStands(world, wall({0, 0}, {800, 0}, false));
		ASSERT_EQ(stands.size(), 2U);
		for (const world::WorldPoint& probe : stands.front().standPoints(kAgentRadius)) {
			EXPECT_EQ(probe, stands.front().standPoint(kAgentRadius));
		}
	}

	// What a closing wall shuts in is its own room: someone in another sealed room is not in it.
	TEST_F(WallStandTest, AnotherSealedRoomIsNotWhatAWallShutsIn) {
		wall({10000, 0}, {14000, 0});
		wall({14000, 0}, {14000, 4000});
		wall({14000, 4000}, {10000, 4000});
		wall({10000, 4000}, {10000, 0});
		const WallClosure closure(world, squareClosedBy(0, 0, 4000, 4000));
		EXPECT_TRUE(closure.shutsIn(pointAt({2.0F, 2.0F})));
		EXPECT_FALSE(closure.shutsIn(pointAt({12.0F, 2.0F})));
	}

	// Three Standard walls on each of two foundations meeting at a seam, their top and bottom walls ending 0.204 m
	// apart across it: the west top wall, a blueprint, closes the one room the six make, so it is built from outside
	// and shuts in whoever is on either side of the seam.
	TEST_F(WallStandTest, TheWallThatClosesARoomAcrossASeamIsBuiltFromOutside) {
		const auto [west, east] = foundationPair();
		wall({3898, 102}, {102, 102}, true, west);
		wall({102, 102}, {102, 3898}, true, west);
		wall({4102, 102}, {7898, 102}, true, east);
		wall({7898, 102}, {7898, 3898}, true, east);
		wall({7898, 3898}, {4102, 3898}, true, east);
		const SegmentId	  closing = wall({102, 3898}, {3898, 3898}, false, west);
		const WallClosure closure(world, closing);
		expectOneStandToward(closure.stands(), {0.0F, 1.0F});
		EXPECT_TRUE(closure.shutsIn(pointAt({2.0F, 2.0F})));
		EXPECT_TRUE(closure.shutsIn(pointAt({6.0F, 2.0F}))) << "across the seam, the same room";
		EXPECT_FALSE(closure.shutsIn(pointAt({4.0F, 5.0F})));
	}

	// Both foundations walled whole, the east one's seam wall a blueprint, back to back with the west's. Its west side
	// opens past the slot onto the west room, whose built door leads out; its east side onto the east room it closes.
	// Built from the west, and it shuts in only the east room.
	TEST_F(WallStandTest, AWallBackToBackWithItsNeighbourOpensPastTheSlotOntoTheNeighboursRoom) {
		const auto [west, east] = foundationPair();
		const SegmentId westOuter = wall({102, 3898}, {102, 102}, true, west);
		wall({102, 102}, {3898, 102}, true, west);
		wall({3898, 102}, {3898, 3898}, true, west);
		wall({3898, 3898}, {102, 3898}, true, west);
		wall({4102, 102}, {7898, 102}, true, east);
		wall({7898, 102}, {7898, 3898}, true, east);
		wall({7898, 3898}, {4102, 3898}, true, east);
		const SegmentId closing = wall({4102, 3898}, {4102, 102}, false, east);
		{
			const WallClosure sealedEitherWay(world, closing);
			EXPECT_EQ(sealedEitherWay.stands().size(), 2U) << "both rooms sealed: no side is better";
		}
		opening(westOuter, 0.5F, "Door");
		const WallClosure closure(world, closing);
		expectOneStandToward(closure.stands(), {-1.0F, 0.0F});
		EXPECT_TRUE(closure.shutsIn(pointAt({6.0F, 2.0F})));
		EXPECT_FALSE(closure.shutsIn(pointAt({2.0F, 2.0F})));
	}

	TEST_F(WallStandTest, AnUnknownSegmentHasNoStand) {
		EXPECT_TRUE(wallStands(world, 42).empty());
	}

} // namespace
