// Two bases begun apart that grow until their floors touch: they stay two structures, and what joins their walls is
// worked out, never stored. The west one's floor and the east one's meet along x = 0, before the pair is turned.

#include "StructureJoins.h"
#include <construction/ConstructionPoints.test.h>

#include "ConstructionValidator.h"
#include "ConstructionWorld.h"
#include "ItemClearance.h"
#include "RoomDetection.h"
#include "SeamClosure.h"
#include "SnapGuidesDetail.h"
#include "StructureFrame.h"
#include "WallShape.h"
#include "WallSides.h"

#include <assets/ConstructionRegistry.h>
#include <boolean/RingBoolean.h>
#include <globe/StructureJoin.h>
#include <offset/WallOffset.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

using namespace construction;
using assets::ConstructionRegistry;
using geometry::Vec2i64;

namespace {

	constexpr double kSide = 5000.0;
	// Where the east base is begun: too far off for its floor to be part of the west one's structure.
	constexpr double kBegunAt = 100'000.0;

	class StructureJoinsTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
			ASSERT_TRUE(ConstructionRegistry::Get().load(folder.string()));
		}
		void TearDown() override { ConstructionRegistry::Get().clear(); }

		static std::int64_t halfOf(const std::string& preset) {
			return ConstructionRegistry::Get().getThicknessPreset("Wood", preset)->halfThicknessMm;
		}
		static double insetOf(const std::string& preset) { return static_cast<double>(halfOf(preset) + snap_guides::kFlushInsetSafetyMm); }

		[[nodiscard]] Vec2i64 at(double along, double across) const {
			const double radians = turnDegrees * std::numbers::pi / 180.0;
			return {
				geometry::roundHalfUp(along * std::cos(radians) - across * std::sin(radians)),
				geometry::roundHalfUp(along * std::sin(radians) + across * std::cos(radians))
			};
		}

		[[nodiscard]] geometry::Ring rectangle(double low, double high) const { return {at(low, 0), at(high, 0), at(high, kSide), at(low, kSide)}; }

		// The two bases, the east one grown back to `apart` millimetres from the west one's edge.
		void lay(double degrees = 0.0, double apart = 0.0) {
			turnDegrees = degrees;
			store = ConstructionWorld{};
			const CommitResult begunWest = store.commitFoundation(construction::test::points(rectangle(-kSide, 0)), "Wood");
			const CommitResult begunEast = store.commitFoundation(construction::test::points(rectangle(kBegunAt, kBegunAt + kSide)), "Wood");
			ASSERT_TRUE(begunWest.ok() && begunEast.ok());
			const world::Frame eastFrame = store.structureFrame(store.get(begunEast.id)->structure);
			const CommitResult grown =
				store.commitFoundation(eastFrame, *inFrame(eastFrame, construction::test::points(rectangle(apart, kBegunAt))), "Wood");
			ASSERT_TRUE(grown.ok());
			west = begunWest.id;
			east = grown.id;
			for (const FoundationId id : {west, begunEast.id, east}) {
				store.setState(id, FoundationState::Built);
			}
			ASSERT_EQ(store.structures().size(), 2U);
			ASSERT_NE(store.get(west)->structure, store.get(east)->structure);
			ASSERT_NE(store.structures()[0].frame, store.structures()[1].frame);
		}

		SegmentId wall(FoundationId host, const Vec2i64& from, const Vec2i64& to, const std::string& preset = "Standard", bool built = true) {
			const SegmentCommitResult result =
				store.commitSegment(construction::test::at(from), construction::test::at(to), "Wood", preset, host, store.version());
			EXPECT_TRUE(result.ok()) << static_cast<int>(result.status);
			for (const SegmentId id : result.createdSegments) {
				store.setSegmentState(id, built ? FoundationState::Built : FoundationState::Blueprint);
			}
			return result.id;
		}

		// Three walls round a base's end of the room, flush in its corners and open to the other base.
		void threeWalls(bool eastern, const std::string& preset = "Standard") {
			const double	   sign = eastern ? 1.0 : -1.0;
			const double	   inset = insetOf(preset);
			const FoundationId host = eastern ? east : west;
			wall(host, at(sign * inset, inset), at(sign * (kSide - inset), inset), preset);
			wall(host, at(sign * (kSide - inset), inset), at(sign * (kSide - inset), kSide - inset), preset);
			wall(host, at(sign * (kSide - inset), kSide - inset), at(sign * inset, kSide - inset), preset);
		}

		[[nodiscard]] const StructureGroup& structureOf(FoundationId foundation) const { return *store.structureOfFoundation(foundation); }

		[[nodiscard]] static bool covers(const std::vector<StructureJoin>& joins, const Vec2i64& point) {
			return std::ranges::any_of(joins, [&point](const StructureJoin& join) {
				return geometry::pointInPolygon(point, join.ring) != geometry::PointInPolygon::Outside;
			});
		}

		// The walls standing, with `added` among them, as the validator judges one just drawn.
		[[nodiscard]] ClearanceVerdict judge(SegmentId added, const std::string& preset = "Standard") const {
			const WallSegment&	line = *store.getSegment(added);
			const world::Frame& frame = store.structureFrame(line.structure);
			const WallInFrame	drawn = *inFrame(frame, store, line);
			return ConstructionValidator(ConstructionRegistry::Get().constraints(), store, frame)
				.checkWallClearance(store, {{drawn.start, drawn.end, halfOf(preset), line.hostFoundation}});
		}

		ConstructionWorld store;
		double			  turnDegrees = 0.0;
		FoundationId	  west = kInvalidFoundation;
		FoundationId	  east = kInvalidFoundation;
	};

	// The room's walls go half round it on one base and half on the other, whatever the thickness and the turn, and it is
	// the one room there. Each base's walls stay as drawn, and one structure alone hands the joins on.
	TEST_F(StructureJoinsTest, ARoomGoesRoundTheWallsOfTwoStructures) {
		for (const double degrees : {0.0, 20.0, 45.0}) {
			for (const char* preset : {"Light", "Standard", "Heavy"}) {
				SCOPED_TRACE(std::string(preset) + " at " + std::to_string(degrees));
				lay(degrees);
				threeWalls(false, preset);
				EXPECT_TRUE(detectRooms(store).empty());
				threeWalls(true, preset);
				const std::vector<RoomFace> rooms = detectRooms(store);
				ASSERT_EQ(rooms.size(), 1U);
				EXPECT_EQ(rooms.front().boundingSegmentIds.size(), 6U);
				EXPECT_EQ(rooms.front().frame, structureOf(west).frame);
				const double inside = (2 * kSide - 2 * insetOf(preset)) * (kSide - 2 * insetOf(preset)) / 1.0e6;
				EXPECT_NEAR(rooms.front().area, inside, 0.05);
				EXPECT_EQ(store.vertices().size(), 8U);
				EXPECT_EQ(seamClosures(store, structureOf(west), SeamWalls::Built).size(), 2U);
				EXPECT_TRUE(seamClosures(store, structureOf(east), SeamWalls::Built).empty());
			}
		}
	}

	// As far out of square as two bases on the round planet can be, 4.6 degrees: the ends of one meet the other aslant.
	TEST_F(StructureJoinsTest, ARoomGoesRoundWallsThatMeetAslant) {
		for (const double slant : {-4.6, -0.5, 0.5, 4.6}) {
			SCOPED_TRACE(slant);
			lay();
			threeWalls(false, "Heavy");
			const double inset = insetOf("Heavy");
			const double rise = 3000.0 * std::sin(slant * std::numbers::pi / 180.0);
			const double run = 3000.0 * std::cos(slant * std::numbers::pi / 180.0);
			// Clear of the floor's sides, so either way of slanting stays on it, and up against a wall along the join.
			wall(west, at(-inset, inset), at(-inset, kSide - inset), "Heavy");
			const SegmentId low = wall(east, at(inset, 1000), at(inset + run, 1000 + rise), "Heavy");
			wall(east, at(inset + run, 1000 + rise), at(inset + run, 4000 + rise), "Heavy");
			wall(east, at(inset + run, 4000 + rise), at(inset, 4000), "Heavy");
			EXPECT_EQ(detectRooms(store).size(), 2U);
			EXPECT_TRUE(judge(low, "Heavy").ok());
		}
	}

	// Each base walled whole, back to back along the join: two rooms, and none in the slot between the two walls.
	TEST_F(StructureJoinsTest, TwoWholeRoomsBackToBackStayTwo) {
		for (const double degrees : {0.0, 20.0}) {
			lay(degrees);
			threeWalls(false);
			threeWalls(true);
			const double inset = insetOf("Standard");
			wall(west, at(-inset, inset), at(-inset, kSide - inset));
			EXPECT_EQ(detectRooms(store).size(), 2U);
			const SegmentId last = wall(east, at(inset, inset), at(inset, kSide - inset));
			EXPECT_EQ(detectRooms(store).size(), 2U);
			EXPECT_TRUE(judge(last).ok());
		}
	}

	// A wall that closes a loop round both bases is built from outside it.
	TEST_F(StructureJoinsTest, TheLastWallOfARoomAcrossAJoinIsBuiltFromOutside) {
		lay();
		threeWalls(false);
		const double	inset = insetOf("Standard");
		const SegmentId open = wall(east, at(inset, inset), at(kSide - inset, inset));
		wall(east, at(kSide - inset, inset), at(kSide - inset, kSide - inset));
		EXPECT_EQ(wallStands(store, open).size(), 2U);
		const SegmentId last = wall(east, at(kSide - inset, kSide - inset), at(inset, kSide - inset), "Standard", false);
		const std::vector<WallStand> stands = wallStands(store, last);
		ASSERT_EQ(stands.size(), 1U);
		EXPECT_GT(stands.front().outward.y, 0.9F);
		// So is the one that shuts a base whose walls run beside the other's.
		wall(west, at(-inset, inset), at(-inset, kSide - inset));
		store.setSegmentState(last, FoundationState::Built);
		const SegmentId beside = wall(east, at(inset, inset), at(inset, kSide - inset), "Standard", false);
		EXPECT_EQ(wallStands(store, beside).size(), 2U) << "both sides are rooms";
	}

	// A window is solid to nav and open to sight, and a doorway is open to both.
	TEST_F(StructureJoinsTest, NavAndSightEachGetTheirOwnPieces) {
		lay();
		const double	inset = insetOf("Standard");
		const SegmentId one = wall(west, at(-inset, inset), at(-inset, kSide - inset));
		const SegmentId other = wall(east, at(inset, inset), at(inset, kSide - inset));
		for (const SegmentId id : {one, other}) {
			for (const auto& [type, along] : {std::pair{"Window", 0.3F}, std::pair{"Door", 0.7F}}) {
				const OpeningId placed = store.addOpening(id, along, type, "Wood", ConstructionRegistry::Get().defaultOpeningThickness());
				ASSERT_NE(placed, kInvalidOpening);
				store.setOpeningState(placed, FoundationState::Built);
			}
		}
		const world::Frame&				 frame = structureOf(west).frame;
		const std::vector<StructureJoin> nav = navJoins(store, structureOf(west), SeamWalls::Built);
		const std::vector<StructureJoin> sight = sightJoins(store, structureOf(west));
		const auto						 between = [&](double along) {
			  return *inFrame(frame, construction::test::at(at(0, inset + along * (kSide - 2 * inset))));
		};
		EXPECT_TRUE(covers(nav, between(0.5)));
		EXPECT_TRUE(covers(sight, between(0.5)));
		EXPECT_TRUE(covers(nav, between(0.3)));
		EXPECT_FALSE(covers(sight, between(0.3)));
		EXPECT_FALSE(covers(nav, between(0.7)));
		EXPECT_FALSE(covers(sight, between(0.7)));
		EXPECT_TRUE(std::ranges::all_of(sight, &StructureJoin::opaque));
		EXPECT_TRUE(std::ranges::none_of(nav, &StructureJoin::opaque));
		EXPECT_TRUE(navJoins(store, structureOf(east), SeamWalls::Built).empty()) << "each once";
	}

	// Two wall graphs of one structure that come together with no corner shared are joined for sight, and only for sight.
	TEST_F(StructureJoinsTest, SightJoinsAStructuresOwnWalls) {
		lay();
		const CommitResult beside = store.commitFoundation(
			construction::test::points({at(-2 * kSide, 0), at(-kSide, 0), at(-kSide, kSide), at(-2 * kSide, kSide)}), "Wood"
		);
		ASSERT_TRUE(beside.ok());
		ASSERT_EQ(store.get(beside.id)->structure, store.get(west)->structure);
		const double inset = insetOf("Standard");
		wall(west, at(-kSide + inset, inset), at(-kSide + inset, kSide - inset));
		wall(beside.id, at(-kSide - inset, inset), at(-kSide - inset, kSide - inset));
		const std::vector<StructureJoin> sight = sightJoins(store, structureOf(west));
		ASSERT_EQ(sight.size(), 1U);
		EXPECT_TRUE(sight.front().opaque);
		EXPECT_TRUE(covers(sight, *inFrame(structureOf(west).frame, construction::test::at(at(-kSide, kSide / 2)))));
		EXPECT_TRUE(navJoins(store, structureOf(west), SeamWalls::Built).empty());
	}

	// A gap a piece can bridge is no gap. A wider one no one could walk through is refused.
	TEST_F(StructureJoinsTest, AGapTooWideToJoinAndTooNarrowToWalkIsRefused) {
		const double		half = static_cast<double>(halfOf("Standard"));
		const double		inset = insetOf("Standard");
		const std::int64_t	clearance = ConstructionRegistry::Get().constraints().minParallelClearanceMm;
		const std::int64_t	safety = snap_guides::kFlushInsetSafetyMm;
		for (const auto& [gap, allowed] : {std::pair{std::int64_t{4}, true},
										   std::pair{geometry::globe::kJoinGapMillimeters - 2, true},
										   std::pair{geometry::globe::kJoinGapMillimeters + 2, false},
										   std::pair{clearance / 2, false},
										   std::pair{clearance, true}}) {
			SCOPED_TRACE(gap);
			lay();
			wall(west, at(-inset, inset), at(-inset, kSide - inset));
			const double	side = static_cast<double>(gap - safety) + half;
			const SegmentId beside = wall(east, at(side, inset), at(side, kSide - inset));
			EXPECT_EQ(judge(beside).ok(), allowed);
			// The same with an end against the wall.
			lay();
			wall(west, at(-inset, inset), at(-inset, kSide - inset));
			const SegmentId against = wall(east, at(static_cast<double>(gap - safety), kSide / 2), at(kSide / 2, kSide / 2));
			EXPECT_EQ(judge(against).ok(), allowed || gap - safety <= safety + static_cast<std::int64_t>(half)) << "a free end near its floor's edge runs on";
		}
	}

	// Floors of two structures may miss each other by as much as their walls can be joined over; those of one may not.
	TEST_F(StructureJoinsTest, FloorsOfTwoStructuresNeedNotTouchExactly) {
		for (const auto& [apart, allowed] : {std::pair{0.0, true}, std::pair{20.0, true}, std::pair{60.0, false}}) {
			SCOPED_TRACE(apart);
			lay(0.0, 2000.0);
			const world::Frame&	   frame = structureOf(east).frame;
			const geometry::Ring   ring = *inFrame(frame, construction::test::points(rectangle(apart, 2000.0)));
			const ValidationResult verdict = ConstructionValidator(ConstructionRegistry::Get().constraints(), store, frame).validateRing(ring);
			EXPECT_EQ(verdict.code, allowed ? ValidationCode::Ok : ValidationCode::TooCloseToFoundation);
		}
		lay(0.0, 2000.0);
		const world::Frame&	   frame = structureOf(west).frame;
		const geometry::Ring   ring = *inFrame(frame, construction::test::points({at(-kSide, kSide + 20), at(0, kSide + 20), at(0, 2 * kSide), at(-kSide, 2 * kSide)}));
		EXPECT_EQ(
			ConstructionValidator(ConstructionRegistry::Get().constraints(), store, frame).validateRing(ring).code, ValidationCode::TooCloseToFoundation
		);
	}

	// The ground a join makes solid is drawn with the wall of the structure begun first, up against the other's.
	TEST_F(StructureJoinsTest, AJoinIsDrawnShut) {
		lay();
		threeWalls(false);
		threeWalls(true);
		const std::vector<WallGraphShape> first = wallGraphShapes(store, structureOf(west), 0.1);
		const std::vector<WallGraphShape> second = wallGraphShapes(store, structureOf(east), 0.1);
		ASSERT_EQ(first.size(), 1U);
		ASSERT_EQ(second.size(), 1U);
		EXPECT_EQ(first.front().segments.size(), 3U);
		EXPECT_EQ(second.front().segments.size(), 3U);
		EXPECT_TRUE(second.front().fills.empty());
		// What the two free ends leave open, each half a wall short of the edge.
		double drawn = 0.0;
		for (const geometry::WallFill& fill : first.front().fills) {
			drawn += geometry::signedAreaDoubled(fill.ring).toDouble() / 2.0;
		}
		const double thickness = 2.0 * static_cast<double>(halfOf("Standard"));
		EXPECT_NEAR(drawn, 2.0 * thickness * 2.0 * insetOf("Standard"), 2.0 * thickness * 4.0);
		// And items keep off it.
		const std::vector<std::vector<glm::vec2>> outlines = wallOutlines(store, structureOf(west).frame, WallsOf::Built);
		EXPECT_EQ(outlines.size(), 2U * 5U + 2U);
	}

} // namespace
