#include "SeamClosure.h"
#include <construction/ConstructionPoints.test.h>

#include "ConstructionValidator.h"
#include "ConstructionWorld.h"
#include "RoomDetection.h"
#include "SnapEngine.h"
#include "SnapGuidesDetail.h"
#include "WallSides.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>
#include <offset/WallOffset.h>
#include <polygon/Polygon.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <construction/StructureFrame.h>

using namespace construction;
using assets::ConstructionRegistry;
using geometry::Vec2i64;

namespace {

	// Two 4 m squares side by side, A on the left and B on the right, sharing one edge: in a frame turned by
	// `degrees` about `origin`, so a pair can be laid out at any angle. Local millimetres map to world millimetres
	// rounded, and the two share the rounded corners of their shared edge exactly.
	struct Frame {
		double origin = 10000.0;
		double degrees = 0.0;

		[[nodiscard]] Vec2i64 at(double along, double across) const {
			const double radians = degrees * std::numbers::pi / 180.0;
			return {
				std::llround(origin + along * std::cos(radians) - across * std::sin(radians)),
				std::llround(origin + along * std::sin(radians) + across * std::cos(radians))
			};
		}
	};

	constexpr double kSide = 4000.0;

	// The turns the sweeps lay the pair at: quarter turns, and angles between them where millimetre rounding falls
	// each way.
	constexpr std::array<double, 9>		 kTurns{0.0, 15.0, 22.0, 28.7, 45.0, 61.3, 68.0, 83.0, 90.0};
	constexpr std::array<const char*, 3> kPresets{"Light", "Standard", "Heavy"};

	// Which walls a foundation of the pair stands: the three away from the seam, or all four.
	enum class Walled : std::uint8_t { ThreeSides, FourSides };

	class SeamClosureTest : public ::testing::Test {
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

		// How far a flush wall's centre line stands in from its foundation's edge.
		static double insetOf(const std::string& preset) { return static_cast<double>(halfOf(preset) + snap_guides::kFlushInsetSafetyMm); }

		// B slid `slide` mm along the seam from A. Slid, B's edge on the seam moves out from A by the least half
		// millimetre that leaves no corner of either inside the other after rounding, so the two touch without
		// overlapping.
		void layPair(const Frame& frame, double slide = 0.0) {
			pairFrame = frame;
			pairSlide = slide;
			const geometry::Ring leftRing{frame.at(0, 0), frame.at(kSide, 0), frame.at(kSide, kSide), frame.at(0, kSide)};
			const auto			 rightRing = [&](double apart) {
				  return geometry::Ring{
					  frame.at(kSide + apart, slide),
					  frame.at(2 * kSide, slide),
					  frame.at(2 * kSide, kSide + slide),
					  frame.at(kSide + apart, kSide + slide)
				  };
			};
			const auto overlap = [&leftRing](const geometry::Ring& right) {
				const auto inside = [](const geometry::Ring& points, const geometry::Ring& ring) {
					return std::ranges::any_of(points, [&ring](const Vec2i64& point) {
						return geometry::pointInPolygon(point, ring) == geometry::PointInPolygon::Inside;
					});
				};
				return inside(right, leftRing) || inside(leftRing, right);
			};
			double apart = 0.0;
			while (slide != 0.0 && overlap(rightRing(apart))) {
				apart += 0.5;
			}
			const CommitResult left = world.commitFoundation(construction::test::points(leftRing), "Wood");
			const CommitResult right = world.commitFoundation(construction::test::points(rightRing(apart)), "Wood");
			ASSERT_TRUE(left.ok());
			ASSERT_TRUE(right.ok());
			first = left.id;
			second = right.id;
			world.setState(first, FoundationState::Built);
			world.setState(second, FoundationState::Built);
		}

		// The flush corners of a foundation's walls, inset a wall's half thickness and the safety from each edge,
		// counter-clockwise from the corner nearest the frame's origin.
		std::array<Vec2i64, 4> flushCorners(bool right, const std::string& preset) const {
			const double inset = insetOf(preset);
			const double left = right ? kSide : 0.0;
			const double bottom = right ? pairSlide : 0.0;
			return {
				pairFrame.at(left + inset, bottom + inset),
				pairFrame.at(left + kSide - inset, bottom + inset),
				pairFrame.at(left + kSide - inset, bottom + kSide - inset),
				pairFrame.at(left + inset, bottom + kSide - inset)
			};
		}

		// The walls a foundation stands, as from-to pairs: three starting and ending at the seam, and the fourth on
		// the seam itself when asked for.
		std::vector<std::array<Vec2i64, 2>> wallsOf(bool right, const std::string& preset, Walled walled) const {
			const std::array<Vec2i64, 4>		corner = flushCorners(right, preset);
			std::vector<std::array<Vec2i64, 2>> walls;
			if (right) {
				walls = {{corner[0], corner[1]}, {corner[1], corner[2]}, {corner[2], corner[3]}};
				if (walled == Walled::FourSides) {
					walls.push_back({corner[3], corner[0]});
				}
			} else {
				walls = {{corner[1], corner[0]}, {corner[0], corner[3]}, {corner[3], corner[2]}};
				if (walled == Walled::FourSides) {
					walls.push_back({corner[2], corner[1]});
				}
			}
			return walls;
		}

		// Commits a wall after the validator accepts it (every wall counted, blueprints too), then builds it.
		// Returns the validator's verdict; a refused wall is not committed.
		ValidationCode wall(const std::array<Vec2i64, 2>& ends, const std::string& preset, FoundationId host, bool build = true) {
			const ConstructionValidator	   validator(ConstructionRegistry::Get().constraints(), world, construction::test::landingFrame());
			const assets::ThicknessPreset* thickness = ConstructionRegistry::Get().getThicknessPreset("Wood", preset);
			const ValidationResult		   verdict = validator.validateWallSegment(ends[0], ends[1], *thickness, host);
			if (!verdict.ok()) {
				return verdict.code;
			}
			const SegmentCommitResult result = world.commitSegment(construction::test::at(ends[0]), construction::test::at(ends[1]), "Wood", preset, host, world.version());
			EXPECT_TRUE(result.ok());
			if (build) {
				for (const SegmentId id : result.createdSegments) {
					world.setSegmentState(id, FoundationState::Built);
				}
			}
			return ValidationCode::Ok;
		}

		// Walls both foundations of the pair; every wall must be accepted.
		void
		wallPair(const std::string& leftPreset, Walled leftWalled, const std::string& rightPreset, Walled rightWalled, bool rightFirst) {
			const auto leftWalls = wallsOf(false, leftPreset, leftWalled);
			const auto rightWalls = wallsOf(true, rightPreset, rightWalled);
			const auto wallAll = [&](const std::vector<std::array<Vec2i64, 2>>& walls, const std::string& preset, FoundationId host) {
				for (const auto& ends : walls) {
					EXPECT_EQ(wall(ends, preset, host), ValidationCode::Ok) << validationReason(wall(ends, preset, host));
				}
			};
			if (rightFirst) {
				wallAll(rightWalls, rightPreset, second);
				wallAll(leftWalls, leftPreset, first);
			} else {
				wallAll(leftWalls, leftPreset, first);
				wallAll(rightWalls, rightPreset, second);
			}
		}

		SegmentId between(const Vec2i64& from, const Vec2i64& to) const {
			const VertexId start = world.vertexAt(construction::test::at(from));
			const VertexId end = world.vertexAt(construction::test::at(to));
			for (const SegmentId id : world.segmentsOfVertex(start)) {
				const WallSegment* segment = world.getSegment(id);
				if ((segment->v0 == start && segment->v1 == end) || (segment->v0 == end && segment->v1 == start)) {
					return id;
				}
			}
			ADD_FAILURE() << "no segment between the two points";
			return kInvalidSegment;
		}

		// Every closure's fill is convex, counter-clockwise, and reaches into both walls' bands.
		void expectFillsJoinTheirWalls() const {
			for (const SeamClosure& closure : seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built)) {
				ASSERT_GE(closure.fill.size(), 3U);
				for (std::size_t corner = 0; corner < closure.fill.size(); ++corner) {
					EXPECT_EQ(
						geometry::orientation(
							closure.fill[corner],
							closure.fill[(corner + 1) % closure.fill.size()],
							closure.fill[(corner + 2) % closure.fill.size()]
						),
						geometry::Orientation::CounterClockwise
					) << "convex and counter-clockwise";
				}
				for (const SegmentId id : {closure.wall, closure.partner}) {
					const WallSegment*	 segment = world.getSegment(id);
					const geometry::Ring band = geometry::band(
						construction::test::millimeters(world.getVertex(segment->v0)->point),
						construction::test::millimeters(world.getVertex(segment->v1)->point),
						ConstructionRegistry::Get().getThicknessPreset(segment->material, segment->thicknessPreset)->halfThicknessMm
					);
					bool reaches = false;
					for (std::size_t corner = 0; corner < closure.fill.size(); ++corner) {
						const Vec2i64& here = closure.fill[corner];
						const Vec2i64& next = closure.fill[(corner + 1) % closure.fill.size()];
						for (const Vec2i64& point : {here, Vec2i64{(here.x + next.x) / 2, (here.y + next.y) / 2}}) {
							reaches = reaches || geometry::pointInPolygon(point, band) == geometry::PointInPolygon::Inside;
						}
					}
					EXPECT_TRUE(reaches) << "the fill reaches into wall " << id;
				}
			}
		}

		ConstructionWorld world;
		Frame			  pairFrame;
		double			  pairSlide = 0.0;
		FoundationId	  first = kInvalidFoundation;
		FoundationId	  second = kInvalidFoundation;
	};

	// The owner's case: each square walled on its three sides away from the seam, the two top walls ending 0.204 m
	// apart. One room, joined by two closures end to end. Drawn through the tool and walked through,
	// DrawingSeamRoomTest.ThreeWallsOnEachSquareMakeOneSealedRoom.
	TEST_F(SeamClosureTest, ThreeWallsEachSideOfTheSeamMakeOneRoom) {
		layPair({});
		wallPair("Standard", Walled::ThreeSides, "Standard", Walled::ThreeSides, false);
		const std::vector<SeamClosure> closures = seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built);
		ASSERT_EQ(closures.size(), 2U);
		for (const SeamClosure& closure : closures) {
			EXPECT_EQ(closure.shape, SeamClosureShape::EndToEnd);
			ASSERT_EQ(closure.links.size(), 1U);
			EXPECT_EQ(std::abs(closure.links.front().to.x - closure.links.front().from.x), 204);
		}
		const std::vector<RoomFace> rooms = detectRooms(world);
		ASSERT_EQ(rooms.size(), 1U);
		EXPECT_EQ(rooms.front().boundingSegmentIds.size(), 6U) << "the six walls, and no link";
		expectFillsJoinTheirWalls();
		EXPECT_TRUE(seamState(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built, ConstructionRegistry::Get().constraints().minParallelClearanceMm).unclosed.empty());
	}

	// A walled whole and B on three sides: B's ends, level with A's corners, close end to end with A's walls in line
	// with them. Two rooms, A's seam wall the second room's fourth side.
	TEST_F(SeamClosureTest, ANeighboursWallClosesTheRoomItsWallEndsMeet) {
		layPair({});
		wallPair("Standard", Walled::FourSides, "Standard", Walled::ThreeSides, true);
		const std::vector<SeamClosure> closures = seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built);
		ASSERT_EQ(closures.size(), 2U);
		for (const SeamClosure& closure : closures) {
			EXPECT_EQ(closure.links.size(), 1U);
		}
		EXPECT_EQ(detectRooms(world).size(), 2U);
		expectFillsJoinTheirWalls();
	}

	// Both walled whole: two rooms, and one closure back to back filling the slot between the seam walls.
	TEST_F(SeamClosureTest, WallsBackToBackAcrossTheSeamCloseTheSlotBetweenThem) {
		layPair({});
		wallPair("Standard", Walled::FourSides, "Standard", Walled::FourSides, false);
		const std::vector<SeamClosure> closures = seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built);
		ASSERT_EQ(closures.size(), 1U);
		EXPECT_EQ(closures.front().shape, SeamClosureShape::BackToBack);
		EXPECT_EQ(closures.front().links.size(), 2U) << "a cap across each end of the slot";
		EXPECT_EQ(detectRooms(world).size(), 2U);
		expectFillsJoinTheirWalls();
	}

	// Back to back, an opening anywhere on the stretch the two walls share is refused, in either order: a door or a
	// window in one seam wall first refuses the other.
	TEST_F(SeamClosureTest, NoOpeningInWallsBackToBack) {
		for (const char* type : {"Door", "Window"}) {
			SCOPED_TRACE(type);
			world = ConstructionWorld{};
			layPair({});
			wallPair("Standard", Walled::FourSides, "Standard", Walled::FourSides, false);
			const std::array<Vec2i64, 4> leftCorner = flushCorners(false, "Standard");
			const std::array<Vec2i64, 4> rightCorner = flushCorners(true, "Standard");
			{
				const ConstructionValidator validator(ConstructionRegistry::Get().constraints(), world, construction::test::landingFrame());
				for (const SegmentId seamWall : {between(leftCorner[2], leftCorner[1]), between(rightCorner[3], rightCorner[0])}) {
					EXPECT_EQ(validator.validateOpening(seamWall, 0.5F, type, "Wood", "Regular").code, ValidationCode::OpeningOntoWall);
				}
			}
			world.removeSegment(between(rightCorner[3], rightCorner[0]));
			const OpeningId opening = world.addOpening(between(leftCorner[2], leftCorner[1]), 0.5F, type, "Wood", "Regular");
			ASSERT_NE(opening, kInvalidOpening);
			world.setOpeningState(opening, FoundationState::Built);
			EXPECT_EQ(wall({rightCorner[3], rightCorner[0]}, "Standard", second), ValidationCode::WallEndsOnOpening);
		}
	}

	// A wall ending near the neighbour's wall but not where a closure would close the gap is refused.
	TEST_F(SeamClosureTest, AWallThatStopsShortOfTheNeighboursWallIsRefused) {
		layPair({});
		wallPair("Standard", Walled::ThreeSides, "Standard", Walled::ThreeSides, false);
		const std::array<Vec2i64, 4> rightCorner = flushCorners(true, "Standard");
		world.removeSegment(between(rightCorner[2], rightCorner[3]));
		const Vec2i64 shortEnd = pairFrame.at(kSide + 300.0, kSide - 102.0);
		EXPECT_EQ(wall({rightCorner[2], shortEnd}, "Standard", second), ValidationCode::MissesNeighboursWall);
		EXPECT_EQ(validationReason(ValidationCode::MissesNeighboursWall), "doesn't meet the neighbour's wall");
	}

	// An extension and the foundation it extends are one foundation: no closure between their walls, and the
	// same-foundation rules apply. Merging leaves none behind.
	TEST_F(SeamClosureTest, AnExtensionIsNoSeam) {
		const Frame		   frame;
		const CommitResult target =
			world.commitFoundation(construction::test::points({frame.at(0, 0), frame.at(kSide, 0), frame.at(kSide, kSide), frame.at(0, kSide)}), "Wood");
		ASSERT_TRUE(target.ok());
		world.setState(target.id, FoundationState::Built);
		const CommitResult extension = world.commitExtension(
			target.id, construction::test::points({frame.at(kSide, 0), frame.at(2 * kSide, 0), frame.at(2 * kSide, kSide), frame.at(kSide, kSide)})
		);
		ASSERT_TRUE(extension.ok());
		EXPECT_FALSE(areSeamPartners(construction::test::landingFrame(), world, *world.get(target.id), *world.get(extension.id)));
		first = target.id;
		second = extension.id;
		pairFrame = frame;
		for (const auto& ends : wallsOf(false, "Standard", Walled::ThreeSides)) {
			ASSERT_EQ(wall(ends, "Standard", first), ValidationCode::Ok);
		}
		world.setState(extension.id, FoundationState::Built);
		ASSERT_EQ(world.mergeExtension(extension.id), CommitStatus::Ok);
		EXPECT_TRUE(seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Every).empty());
	}

	// Demolishing the two walls of a closure, in either order, leaves the closures and rooms of the walls that remain:
	// closures are worked out from what stands, never kept. Building them back in either order restores the room.
	TEST_F(SeamClosureTest, DemolishingAWallTakesItsClosuresWithIt) {
		for (const bool rightFirst : {false, true}) {
			SCOPED_TRACE(rightFirst ? "B's wall first" : "A's wall first");
			world = ConstructionWorld{};
			layPair({});
			wallPair("Standard", Walled::ThreeSides, "Standard", Walled::ThreeSides, false);
			const std::array<Vec2i64, 4>				leftCorner = flushCorners(false, "Standard");
			const std::array<Vec2i64, 4>				rightCorner = flushCorners(true, "Standard");
			const std::array<Vec2i64, 2>				leftTop{leftCorner[3], leftCorner[2]};
			const std::array<Vec2i64, 2>				rightTop{rightCorner[2], rightCorner[3]};
			const std::array<std::array<Vec2i64, 2>, 2> order = rightFirst ? std::array{rightTop, leftTop} : std::array{leftTop, rightTop};
			world.removeSegment(between(order[0][0], order[0][1]));
			EXPECT_EQ(seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built).size(), 1U) << "the bottom closure alone";
			EXPECT_TRUE(detectRooms(world).empty());
			world.removeSegment(between(order[1][0], order[1][1]));
			EXPECT_EQ(seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built).size(), 1U);
			EXPECT_TRUE(detectRooms(world).empty());
			ASSERT_EQ(wall(order[1], "Standard", rightFirst ? first : second), ValidationCode::Ok);
			ASSERT_EQ(wall(order[0], "Standard", rightFirst ? second : first), ValidationCode::Ok);
			EXPECT_EQ(seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built).size(), 2U);
			EXPECT_EQ(detectRooms(world).size(), 1U);
		}
	}

	// A pair already left unclosed (a wall committed short of the neighbour's, past the rule) does not refuse a later
	// wall it has nothing to do with, even one that T-joins the short wall and splits it into new segments.
	TEST_F(SeamClosureTest, AnUnclosedPairAlreadyStandingRefusesNoUnrelatedWall) {
		layPair({});
		wallPair("Standard", Walled::ThreeSides, "Standard", Walled::ThreeSides, false);
		const std::array<Vec2i64, 4> rightCorner = flushCorners(true, "Standard");
		world.removeSegment(between(rightCorner[2], rightCorner[3]));
		const Vec2i64 shortEnd = pairFrame.at(kSide + 300.0, kSide - 102.0);
		ASSERT_TRUE(world.commitSegment(construction::test::at(rightCorner[2]), construction::test::at(shortEnd), "Wood", "Standard", second, world.version()).ok());
		const std::int64_t clearance = ConstructionRegistry::Get().constraints().minParallelClearanceMm;
		ASSERT_EQ(seamState(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Every, clearance).unclosed.size(), 1U);
		EXPECT_EQ(
			wall({pairFrame.at(kSide + 2000.0, 102.0), pairFrame.at(kSide + 2000.0, kSide - 102.0)}, "Standard", second), ValidationCode::Ok
		) << "a partition from B's bottom wall to its short top wall";
		EXPECT_EQ(seamState(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Every, clearance).unclosed.size(), 1U) << "the same pair, by its new segment";
	}

	// Cutting part of B's floor away keeps the closures while the two foundations still meet, and drops them once a
	// cut along the seam parts them.
	TEST_F(SeamClosureTest, ACutKeepsTheClosuresWhileTheFoundationsStillMeet) {
		for (const bool alongTheSeam : {false, true}) {
			SCOPED_TRACE(alongTheSeam ? "cut along the seam" : "cut away from the seam");
			world = ConstructionWorld{};
			const Frame		   frame;
			const CommitResult left =
				world.commitFoundation(construction::test::points({frame.at(0, 0), frame.at(kSide, 0), frame.at(kSide, kSide), frame.at(0, kSide)}), "Wood");
			const CommitResult right = world.commitFoundation(
				construction::test::points({frame.at(kSide, 0), frame.at(3 * kSide, 0), frame.at(3 * kSide, kSide), frame.at(kSide, kSide)}), "Wood"
			);
			ASSERT_TRUE(left.ok() && right.ok());
			first = left.id;
			second = right.id;
			pairFrame = frame;
			world.setState(first, FoundationState::Built);
			world.setState(second, FoundationState::Built);
			for (const auto& ends : wallsOf(false, "Standard", Walled::FourSides)) {
				ASSERT_EQ(wall(ends, "Standard", first), ValidationCode::Ok);
			}
			const std::array<std::array<Vec2i64, 2>, 3> uOpenToTheSeam{{
				{frame.at(kSide + 102.0, 102.0), frame.at(kSide + 3898.0, 102.0)},
				{frame.at(kSide + 3898.0, 102.0), frame.at(kSide + 3898.0, kSide - 102.0)},
				{frame.at(kSide + 3898.0, kSide - 102.0), frame.at(kSide + 102.0, kSide - 102.0)},
			}};
			for (const auto& ends : uOpenToTheSeam) {
				ASSERT_EQ(wall(ends, "Standard", second), ValidationCode::Ok);
			}
			ASSERT_EQ(seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built).size(), 2U);
			const double		 from = alongTheSeam ? kSide : 2 * kSide;
			const double		 to = alongTheSeam ? kSide + 50.0 : 3 * kSide;
			const geometry::Ring piece{frame.at(from, 0), frame.at(to, 0), frame.at(to, kSide), frame.at(from, kSide)};
			const geometry::Ring outline =
				alongTheSeam ? geometry::Ring{frame.at(to, 0), frame.at(3 * kSide, 0), frame.at(3 * kSide, kSide), frame.at(to, kSide)}
							 : geometry::Ring{frame.at(kSide, 0), frame.at(from, 0), frame.at(from, kSide), frame.at(kSide, kSide)};
			const RemovalCommitResult removal = world.commitRemoval(second, construction::test::points(piece), construction::test::points(outline));
			ASSERT_TRUE(removal.ok());
			ASSERT_EQ(world.completeRemoval(removal.id), CommitStatus::Ok);
			EXPECT_EQ(areSeamPartners(construction::test::landingFrame(), world, *world.get(first), *world.get(second)), !alongTheSeam);
			EXPECT_EQ(seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built).size(), alongTheSeam ? 0U : 2U);
		}
	}

	// A square filling the notch of an L meets it along two edges at the L's reflex corner. Walled whole, in either
	// order, every wall is accepted: the square's walls back to back with the L's along both edges, closed up to the
	// corner, two rooms.
	TEST_F(SeamClosureTest, ASquareInTheNotchOfAnLClosesAtTheReflexCorner) {
		for (const bool squareFirst : {false, true}) {
			world = ConstructionWorld{};
			const CommitResult shape =
				world.commitFoundation(construction::test::points(geometry::Ring{{0, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}, {4000, 8000}, {0, 8000}}), "Wood");
			const CommitResult notch =
				world.commitFoundation(construction::test::points(geometry::Ring{{4000, 4000}, {8000, 4000}, {8000, 8000}, {4000, 8000}}), "Wood");
			ASSERT_TRUE(shape.ok() && notch.ok());
			const std::vector<std::array<Vec2i64, 2>> lWalls{
				{{{102, 102}, {7898, 102}}},
				{{{7898, 102}, {7898, 3898}}},
				{{{7898, 3898}, {3898, 3898}}},
				{{{3898, 3898}, {3898, 7898}}},
				{{{3898, 7898}, {102, 7898}}},
				{{{102, 7898}, {102, 102}}},
			};
			const std::vector<std::array<Vec2i64, 2>> squareWalls{
				{{{4102, 4102}, {7898, 4102}}},
				{{{7898, 4102}, {7898, 7898}}},
				{{{7898, 7898}, {4102, 7898}}},
				{{{4102, 7898}, {4102, 4102}}},
			};
			const auto wallAll = [this](const std::vector<std::array<Vec2i64, 2>>& walls, FoundationId host) {
				for (const auto& ends : walls) {
					EXPECT_EQ(wall(ends, "Standard", host), ValidationCode::Ok) << ends[0].x << "," << ends[0].y;
				}
			};
			if (squareFirst) {
				wallAll(squareWalls, notch.id);
				wallAll(lWalls, shape.id);
			} else {
				wallAll(lWalls, shape.id);
				wallAll(squareWalls, notch.id);
			}
			EXPECT_EQ(detectRooms(world).size(), 2U);
			EXPECT_EQ(seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built).size(), 2U) << "back to back along each edge of the notch";
			expectFillsJoinTheirWalls();
		}
	}
	// The compact sweep: the pair turned to every angle the drawing tests use, thicknesses alike and mixed, walled
	// three ways, A first and B first. Every wall accepted, the rooms counted, every closure's fill joining its walls,
	// and no two walls across the seam within the clearance with nothing between them.
	TEST_F(SeamClosureTest, EveryTurnAndThicknessClosesTheSeam) {
		struct Layout {
			Walled		left;
			Walled		right;
			std::size_t rooms;
		};
		const std::array<Layout, 4> layouts{
			{{Walled::ThreeSides, Walled::ThreeSides, 1},
			 {Walled::FourSides, Walled::ThreeSides, 2},
			 {Walled::ThreeSides, Walled::FourSides, 2},
			 {Walled::FourSides, Walled::FourSides, 2}}
		};
		const std::array<std::array<const char*, 2>, 4> presets{
			{{"Standard", "Standard"}, {"Light", "Heavy"}, {"Heavy", "Light"}, {"Light", "Standard"}}
		};
		for (const double degrees : kTurns) {
			for (const auto& [leftPreset, rightPreset] : presets) {
				for (const Layout& layout : layouts) {
					for (const bool rightFirst : {false, true}) {
						SCOPED_TRACE(
							testing::Message() << degrees << " degrees, " << leftPreset << "/" << rightPreset << ", walled "
											   << static_cast<int>(layout.left) << static_cast<int>(layout.right)
											   << (rightFirst ? ", B first" : "")
						);
						world = ConstructionWorld{};
						layPair({.degrees = degrees});
						wallPair(leftPreset, layout.left, rightPreset, layout.right, rightFirst);
						EXPECT_EQ(detectRooms(world).size(), layout.rooms);
						EXPECT_TRUE(seamState(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built, ConstructionRegistry::Get().constraints().minParallelClearanceMm)
										.unclosed.empty());
						expectFillsJoinTheirWalls();
					}
				}
			}
		}
	}

	// The turns the corner sweeps take: kTurns, and a stride from 0.7 degrees that is no divisor of a quarter turn, so
	// each turn lands on roundings of its own.
	std::vector<double> cornerTurns() {
		std::vector<double> turns(kTurns.begin(), kTurns.end());
		for (double degrees = 0.7; degrees < 360.0; degrees += 29.3) {
			turns.push_back(degrees);
		}
		return turns;
	}

	// What the corner probes allow for rounding: they start this far in from a wall's sides, and a ray may leave this
	// much of its way uncovered, the slivers between rounded corners.
	constexpr double kProbeInsetMm = 2.0;
	constexpr double kUncoveredAllowanceMm = 1.0;
	constexpr double kProbeStepMm = 2.0;

	// How far a fill corner may stand off every wall's band: the millimetre rounding of the walls' corners and the
	// fill's, with room to spare.
	constexpr double kOffTheWallsAllowanceMm = 2.0;
	// How far a fill corner beside a lone seam wall may stand off the foundations: a level end's side foot reaches up to
	// the slack less the flush safety past the foundation's edge, plus a millimetre of rounding.
	constexpr double kOffTheFoundationsAllowanceMm = static_cast<double>(kSeamSlackMm - snap_guides::kFlushInsetSafetyMm) + 1.0;

	struct Point {
		double x = 0.0;
		double y = 0.0;
	};

	Point pointOf(const Vec2i64& point) {
		return {static_cast<double>(point.x), static_cast<double>(point.y)};
	}

	// Where the ray from `origin` along the unit `direction` runs inside the convex `outline`, as distances along it.
	std::optional<std::pair<double, double>> rayInside(const Point& origin, const Point& direction, const std::vector<Point>& outline) {
		double doubledArea = 0.0;
		for (std::size_t corner = 0; corner < outline.size(); ++corner) {
			const Point& here = outline[corner];
			const Point& next = outline[(corner + 1) % outline.size()];
			doubledArea += here.x * next.y - here.y * next.x;
		}
		const double winding = doubledArea > 0.0 ? 1.0 : -1.0;
		double		 enter = -std::numeric_limits<double>::infinity();
		double		 leave = std::numeric_limits<double>::infinity();
		for (std::size_t corner = 0; corner < outline.size(); ++corner) {
			const Point& here = outline[corner];
			const Point& next = outline[(corner + 1) % outline.size()];
			const double edgeX = next.x - here.x;
			const double edgeY = next.y - here.y;
			const double inside = winding * (edgeX * (origin.y - here.y) - edgeY * (origin.x - here.x));
			const double rate = winding * (edgeX * direction.y - edgeY * direction.x);
			if (rate == 0.0) {
				if (inside < 0.0) {
					return std::nullopt;
				}
				continue;
			}
			const double crossing = -inside / rate;
			if (rate > 0.0) {
				enter = std::max(enter, crossing);
			} else {
				leave = std::min(leave, crossing);
			}
		}
		if (!(enter < leave)) {
			return std::nullopt;
		}
		return std::pair{enter, leave};
	}

	// How far `point` lies outside every one of `outlines`: 0 inside or on one, else the distance to the nearest edge.
	double distanceOutside(const Vec2i64& point, const std::vector<geometry::Ring>& outlines) {
		double nearest = std::numeric_limits<double>::infinity();
		for (const geometry::Ring& outline : outlines) {
			if (geometry::pointInPolygon(point, outline) != geometry::PointInPolygon::Outside) {
				return 0.0;
			}
			for (std::size_t corner = 0; corner < outline.size(); ++corner) {
				nearest = std::min(nearest, geometry::distanceToSegment(point, outline[corner], outline[(corner + 1) % outline.size()]));
			}
		}
		return nearest;
	}

	// How far the farthest corner of `fill` lies outside every one of `outlines`.
	double farthestOutside(const geometry::Ring& fill, const std::vector<geometry::Ring>& outlines) {
		double farthest = 0.0;
		for (const Vec2i64& corner : fill) {
			farthest = std::max(farthest, distanceOutside(corner, outlines));
		}
		return farthest;
	}

	// A free end beside the corner of a neighbour's walls, or beside the end of its lone seam wall.
	class SeamCornerTest : public SeamClosureTest {
	  protected:
		struct Layout {
			const char* walledPreset = "Standard"; // the neighbour's walls
			const char* openPreset = "Standard";   // the walls of the foundation walled on three sides
			double		slide = 0.0;			   // B along the seam
			bool		seamWallAlone = false;
			bool		openOnTheRight = true;

			[[nodiscard]] bool matches(const char* walled, const char* open, double slid, bool alone) const {
				return std::string(walledPreset) == walled && std::string(openPreset) == open && slide == slid && seamWallAlone == alone;
			}

			// WOR-1417: a Light free end past the end of a Heavy lone seam wall has nothing to close against at some
			// turns, and where it closes its wall lies wholly past the seam wall's end, so no ray from it meets that wall.
			[[nodiscard]] bool lightPastAHeavyLoneSeamWall() const { return matches("Heavy", "Light", 0.0, true); }

			// WOR-1419: a free end level with a thinner lone seam wall's end closes against its side, and the feet of
			// the free wall's cap reach past the seam wall's end and off both foundations.
			[[nodiscard]] bool thickerClosingOnALoneSeamWall() const {
				return matches("Light", "Heavy", insetOf("Light") - insetOf("Heavy"), true) ||
					   matches("Light", "Standard", insetOf("Light") - insetOf("Standard"), true) ||
					   matches("Standard", "Heavy", insetOf("Standard") - insetOf("Heavy"), true);
			}
		};

		// Lays the pair turned `degrees`, the neighbour's walls first, every wall through the validator.
		void lay(const Layout& layout, double degrees) {
			world = ConstructionWorld{};
			layPair({.degrees = degrees}, layout.slide);
			std::vector<std::array<Vec2i64, 2>> neighbourWalls = wallsOf(!layout.openOnTheRight, layout.walledPreset, Walled::FourSides);
			if (layout.seamWallAlone) {
				neighbourWalls = {neighbourWalls.back()};
			}
			for (const auto& ends : neighbourWalls) {
				ASSERT_EQ(wall(ends, layout.walledPreset, neighbourOf(layout)), ValidationCode::Ok);
			}
			for (const auto& ends : wallsOf(layout.openOnTheRight, layout.openPreset, Walled::ThreeSides)) {
				ASSERT_EQ(wall(ends, layout.openPreset, layout.openOnTheRight ? second : first), ValidationCode::Ok);
			}
		}

		[[nodiscard]] FoundationId neighbourOf(const Layout& layout) const { return layout.openOnTheRight ? first : second; }

		[[nodiscard]] SegmentId seamWallOf(const Layout& layout) const {
			const std::array<Vec2i64, 2> ends = wallsOf(!layout.openOnTheRight, layout.walledPreset, Walled::FourSides).back();
			return between(ends[0], ends[1]);
		}

		// The free ends of the foundation walled on three sides, at the seam.
		[[nodiscard]] std::array<Vec2i64, 2> freeEndsOf(const Layout& layout) const {
			const std::array<Vec2i64, 4> corner = flushCorners(layout.openOnTheRight, layout.openPreset);
			return layout.openOnTheRight ? std::array{corner[0], corner[3]} : std::array{corner[1], corner[2]};
		}

		// A wall's band, carried on past an end where other walls meet by its half thickness: the ground the junction
		// there covers.
		[[nodiscard]] std::vector<Point> bandOf(const WallSegment& segment) const {
			const Point	 start = pointOf(construction::test::millimeters(world.getVertex(segment.v0)->point));
			const Point	 end = pointOf(construction::test::millimeters(world.getVertex(segment.v1)->point));
			const auto	 half = static_cast<double>(halfOf(segment.thicknessPreset));
			const double length = std::hypot(end.x - start.x, end.y - start.y);
			const Point	 along{(end.x - start.x) / length, (end.y - start.y) / length};
			const double beforeStart = world.segmentsOfVertex(segment.v0).size() >= 2 ? half : 0.0;
			const double pastEnd = world.segmentsOfVertex(segment.v1).size() >= 2 ? half : 0.0;
			const Point	 from{start.x - along.x * beforeStart, start.y - along.y * beforeStart};
			const Point	 to{end.x + along.x * pastEnd, end.y + along.y * pastEnd};
			const Point	 across{-along.y * half, along.x * half};
			return {
				{from.x - across.x, from.y - across.y},
				{to.x - across.x, to.y - across.y},
				{to.x + across.x, to.y + across.y},
				{from.x + across.x, from.y + across.y}
			};
		}

		// The longest stretch of a ray from the closing wall's free end, straight on out of it, that neither the fill nor
		// any wall's band covers before the ray meets a band of a wall on `neighbour`. The rays run kProbeInsetMm in from
		// the wall's sides and every kProbeStepMm across it, and meet within the reach a closure end to end has. None when
		// no ray meets one.
		[[nodiscard]] std::optional<double> longestUncovered(const SeamClosure& closure, FoundationId neighbour) const {
			const WallSegment&				closing = *world.getSegment(closure.wall);
			const Point						endPoint = pointOf(construction::test::millimeters(world.getVertex(closure.end)->point));
			const Point						otherEnd = pointOf(construction::test::millimeters(world.getVertex(closing.v0 == closure.end ? closing.v1 : closing.v0)->point));
			const double					length = std::hypot(endPoint.x - otherEnd.x, endPoint.y - otherEnd.y);
			const Point						outward{(endPoint.x - otherEnd.x) / length, (endPoint.y - otherEnd.y) / length};
			const auto						half = static_cast<double>(halfOf(closing.thicknessPreset));
			std::vector<std::vector<Point>> covering{{}};
			for (const Vec2i64& corner : closure.fill) {
				covering.front().push_back(pointOf(corner));
			}
			std::vector<std::vector<Point>> neighbourBands;
			double							widestNeighbourHalf = 0.0;
			for (const WallSegment& segment : world.segments()) {
				covering.push_back(bandOf(segment));
				if (segment.hostFoundation == neighbour) {
					neighbourBands.push_back(covering.back());
					widestNeighbourHalf = std::max(widestNeighbourHalf, static_cast<double>(halfOf(segment.thicknessPreset)));
				}
			}
			const auto			  safety = static_cast<double>(snap_guides::kFlushInsetSafetyMm);
			const double		  reach = (half + safety) + (widestNeighbourHalf + safety) + static_cast<double>(kSeamSlackMm);
			std::optional<double> longest;
			for (double offset = kProbeInsetMm - half; offset <= half - kProbeInsetMm; offset += kProbeStepMm) {
				const Point origin{endPoint.x - outward.y * offset, endPoint.y + outward.x * offset};
				double		meets = std::numeric_limits<double>::infinity();
				for (const std::vector<Point>& band : neighbourBands) {
					const auto inside = rayInside(origin, outward, band);
					if (inside && inside->first < reach && inside->second - std::max(inside->first, 0.0) > kUncoveredAllowanceMm) {
						meets = std::min(meets, std::max(inside->first, 0.0));
					}
				}
				if (!std::isfinite(meets) || meets <= 0.0) {
					continue;
				}
				std::vector<std::pair<double, double>> covered;
				for (const std::vector<Point>& outline : covering) {
					if (const auto inside = rayInside(origin, outward, outline)) {
						covered.push_back(*inside);
					}
				}
				std::ranges::sort(covered);
				double reached = 0.0;
				double uncovered = 0.0;
				for (const auto& [from, to] : covered) {
					if (reached >= meets) {
						break;
					}
					if (from > reached) {
						uncovered += std::min(from, meets) - reached;
					}
					reached = std::max(reached, to);
				}
				if (reached < meets) {
					uncovered += meets - reached;
				}
				longest = std::max(longest.value_or(0.0), uncovered);
			}
			return longest;
		}

		// How far the fill's farthest corner lies outside both foundations.
		[[nodiscard]] double fillOverrun(const SeamClosure& closure) const {
			return farthestOutside(closure.fill, {construction::test::millimeters(world.get(first)->ring), construction::test::millimeters(world.get(second)->ring)});
		}

		// How far the fill's farthest corner lies outside every wall's band: the ground walls stand on.
		[[nodiscard]] double fillOffTheWalls(const SeamClosure& closure) const {
			std::vector<geometry::Ring> bands;
			for (const WallSegment& segment : world.segments()) {
				bands.push_back(
					geometry::band(construction::test::millimeters(world.getVertex(segment.v0)->point), construction::test::millimeters(world.getVertex(segment.v1)->point), halfOf(segment.thicknessPreset))
				);
			}
			return farthestOutside(closure.fill, bands);
		}

		// Whether the fill holds both corners of `seamWall`'s band at its end `at`: the fill and the band then meet
		// along the band's whole end, and their outline steps in at no reflex corner there.
		[[nodiscard]] bool fillMeetsTheWholeEnd(const SeamClosure& closure, SegmentId seamWall, const Vec2i64& at) const {
			const WallSegment& segment = *world.getSegment(seamWall);
			geometry::Ring	   band =
				geometry::band(construction::test::millimeters(world.getVertex(segment.v0)->point), construction::test::millimeters(world.getVertex(segment.v1)->point), halfOf(segment.thicknessPreset));
			std::ranges::sort(band, [&at](const Vec2i64& one, const Vec2i64& other) {
				return dot(one - at, one - at) < dot(other - at, other - at);
			});
			return geometry::pointInPolygon(band[0], closure.fill) != geometry::PointInPolygon::Outside &&
				   geometry::pointInPolygon(band[1], closure.fill) != geometry::PointInPolygon::Outside;
		}
	};

	// A free end beside a neighbour's corner, or beside the end of its lone seam wall: level with it, past it, or short
	// of it, whatever the two walls' thicknesses and wherever B slides along the seam. Every free end closes but one past
	// the lone seam wall's end, and the fill and the bands cover every ray from the end to the neighbour's wall. The fill
	// stands on the walls' ground with A walled whole, and on the foundations beside a lone seam wall no thinner than the
	// closing one. With A walled whole an end to end closure takes the corner's wall in line with the free one, never
	// the seam wall. Level, with the thicknesses alike, it closes end to end with the wall in line, or against the lone
	// seam wall's side with the foot at its end. Wherever it closes on the lone seam wall's end, the fill meets that
	// wall's band end whole. The same at every turn.
	TEST_F(SeamCornerTest, AWallEndBesideTheNeighboursCornerClosesWithNoNotchAtEveryTurn) {
		std::vector<Layout> layouts;
		for (const bool seamWallAlone : {false, true}) {
			for (const char* preset : kPresets) {
				for (const bool openOnTheRight : {true, false}) {
					layouts.push_back(
						{.walledPreset = preset, .openPreset = preset, .seamWallAlone = seamWallAlone, .openOnTheRight = openOnTheRight}
					);
				}
				for (const char* other : kPresets) {
					if (other != preset) {
						layouts.push_back({.walledPreset = preset, .openPreset = other, .seamWallAlone = seamWallAlone});
					}
				}
			}
			for (const double slide : {3.0, 5.0, 10.0, 40.0, -3.0, -5.0, -10.0, -40.0}) {
				layouts.push_back({.slide = slide, .seamWallAlone = seamWallAlone});
			}
			// The closing wall thicker than the corner's walls, slid level with the corner.
			for (const auto& [walled, open] :
				 std::array<std::pair<const char*, const char*>, 3>{{{"Light", "Heavy"}, {"Standard", "Heavy"}, {"Light", "Standard"}}}) {
				layouts.push_back(
					{.walledPreset = walled, .openPreset = open, .slide = insetOf(walled) - insetOf(open), .seamWallAlone = seamWallAlone}
				);
			}
		}
		for (const Layout& layout : layouts) {
			for (const double degrees : cornerTurns()) {
				SCOPED_TRACE(
					testing::Message() << layout.walledPreset << " walls " << (layout.seamWallAlone ? "on the seam alone" : "whole") << ", "
									   << layout.openPreset << " on three sides" << (layout.openOnTheRight ? "" : " (mirrored)")
									   << ", slid " << layout.slide << ", " << degrees << " degrees"
				);
				lay(layout, degrees);
				if (HasFatalFailure()) {
					return;
				}
				const std::vector<SeamClosure> closures = seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built);
				const SegmentId				   seamWall = seamWallOf(layout);
				const bool					   level = std::string(layout.walledPreset) == layout.openPreset && layout.slide == 0.0;
				for (const Vec2i64& freePoint : freeEndsOf(layout)) {
					const VertexId freeEnd = world.vertexAt(construction::test::at(freePoint));
					const auto	   closure = std::ranges::find_if(closures, [&](const SeamClosure& each) {
						return each.end == freeEnd && each.shape != SeamClosureShape::CornerToCorner;
					});
					if (closure == closures.end()) {
						EXPECT_TRUE(layout.lightPastAHeavyLoneSeamWall()) << "no closure";
						continue;
					}
					const std::optional<double> uncovered = longestUncovered(*closure, neighbourOf(layout));
					EXPECT_TRUE(uncovered.has_value() || layout.lightPastAHeavyLoneSeamWall()) << "no ray met the neighbour's walls";
					EXPECT_LE(uncovered.value_or(0.0), kUncoveredAllowanceMm) << "a notch";
					if (!layout.seamWallAlone) {
						// Every fill corner on some wall's ground: what holds the end to end corner feet to their walls'
						// segments, a foot past a wall's end standing on no band.
						EXPECT_LE(fillOffTheWalls(*closure), kOffTheWallsAllowanceMm) << "a fill corner off the walls";
					} else if (!layout.thickerClosingOnALoneSeamWall()) {
						EXPECT_LE(fillOverrun(*closure), kOffTheFoundationsAllowanceMm) << "a fill corner off the foundations";
					}
					if (!layout.seamWallAlone && closure->shape == SeamClosureShape::EndToEnd) {
						EXPECT_NE(closure->partner, seamWall) << "end to end with the wall in line";
					}
					const WallSegment& seamSegment = *world.getSegment(seamWall);
					const Vec2i64&	   linkEnd = closure->links.front().to;
					if (level) {
						EXPECT_EQ(closure->shape, layout.seamWallAlone ? SeamClosureShape::EndToWallSide : SeamClosureShape::EndToEnd);
						EXPECT_EQ(closure->partner == seamWall, layout.seamWallAlone);
						if (layout.seamWallAlone) {
							EXPECT_TRUE(linkEnd == construction::test::millimeters(world.getVertex(seamSegment.v0)->point) || linkEnd == construction::test::millimeters(world.getVertex(seamSegment.v1)->point))
								<< "the foot at the seam wall's end";
						}
					}
					if (layout.seamWallAlone &&
						(linkEnd == construction::test::millimeters(world.getVertex(seamSegment.v0)->point) || linkEnd == construction::test::millimeters(world.getVertex(seamSegment.v1)->point))) {
						EXPECT_TRUE(fillMeetsTheWholeEnd(*closure, seamWall, linkEnd)) << "a step at the seam wall's end";
					}
				}
			}
		}
	}

	// A's wall at 70 degrees from the seam's normal, ending flush with the seam, and B's wall straight across to it,
	// its end level with A's: exactly, and 3 mm further along the seam. The two close end to end at every turn.
	TEST_F(SeamCornerTest, AnEndLevelWithAnAngledWallsEndClosesEndToEndAtEveryTurn) {
		constexpr double kSlantDegrees = 70.0;
		constexpr double kAngledLengthMm = 1500.0;
		constexpr double kAngledEndAcrossMm = 2000.0;
		constexpr double kStraightLengthMm = 2000.0;
		constexpr double kFurtherAlongMm = 3.0;
		const double	 slant = kSlantDegrees * std::numbers::pi / 180.0;
		const double	 inset = insetOf("Standard");
		// B's end projects onto A's line at A's end where across = 2000 - 2 * inset / tan(70 degrees), 1926 mm for
		// Standard. 3 mm further along the seam, at 1929, it projects 3 sin(70 degrees), 2.8 mm, past: inside the slack.
		const double levelAcross = std::round(kAngledEndAcrossMm - 2.0 * inset / std::tan(slant));
		for (const double across : {levelAcross, levelAcross + kFurtherAlongMm}) {
			for (const double degrees : cornerTurns()) {
				SCOPED_TRACE(testing::Message() << "B's end at " << across << ", " << degrees << " degrees");
				world = ConstructionWorld{};
				layPair({.degrees = degrees});
				const std::array<Vec2i64, 2> angled{
					pairFrame.at(kSide - inset - kAngledLengthMm * std::cos(slant), kAngledEndAcrossMm - kAngledLengthMm * std::sin(slant)),
					pairFrame.at(kSide - inset, kAngledEndAcrossMm)
				};
				const std::array<Vec2i64, 2> straight{
					pairFrame.at(kSide + inset + kStraightLengthMm, across), pairFrame.at(kSide + inset, across)
				};
				ASSERT_EQ(wall(angled, "Standard", first), ValidationCode::Ok);
				ASSERT_EQ(wall(straight, "Standard", second), ValidationCode::Ok);
				const std::vector<SeamClosure> closures = seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built);
				ASSERT_EQ(closures.size(), 1U);
				EXPECT_EQ(closures.front().shape, SeamClosureShape::EndToEnd);
				EXPECT_EQ(closures.front().partner, between(angled[0], angled[1]));
			}
		}
	}

	// Squares laid straight from (x, y, width, height) in metres, every wall flush on its edges and built, committed
	// directly: what rooms make of a walled block, whatever order the tool took the walls in.
	class SeamBlockTest : public SeamClosureTest {
	  protected:
		FoundationId square(double x, double y, double width, double height) {
			const CommitResult result = world.commitFoundation(
				construction::test::points({Vec2i64{std::llround(x * 1000), std::llround(y * 1000)},
				 Vec2i64{std::llround((x + width) * 1000), std::llround(y * 1000)},
				 Vec2i64{std::llround((x + width) * 1000), std::llround((y + height) * 1000)},
				 Vec2i64{std::llround(x * 1000), std::llround((y + height) * 1000)}}),
				"Wood"
			);
			EXPECT_TRUE(result.ok());
			world.setState(result.id, FoundationState::Built);
			return result.id;
		}

		// The wall flush along edge `edge` of `host` (0 bottom, 1 right, 2 top, 3 left), its end pulled back
		// `shortMm` from the corner it runs to.
		void flushWall(FoundationId host, std::size_t edge, std::int64_t shortMm = 0, const char* preset = "Standard") {
			const geometry::Ring& ring = construction::test::millimeters(world.get(host)->ring);
			const std::int64_t	  half = halfOf(preset);
			const Vec2i64		  from = outerFaceFlushCorner(ring, edge, half);
			Vec2i64				  to = outerFaceFlushCorner(ring, (edge + 1) % ring.size(), half);
			if (shortMm > 0) {
				const Vec2i64 direction = to - from;
				const double  length = std::hypot(static_cast<double>(direction.x), static_cast<double>(direction.y));
				to = {
					std::llround(static_cast<double>(to.x) - static_cast<double>(direction.x) * static_cast<double>(shortMm) / length),
					std::llround(static_cast<double>(to.y) - static_cast<double>(direction.y) * static_cast<double>(shortMm) / length)
				};
			}
			const SegmentCommitResult result = world.commitSegment(construction::test::at(from), construction::test::at(to), "Wood", preset, host, world.version());
			ASSERT_TRUE(result.ok());
			for (const SegmentId id : result.createdSegments) {
				world.setSegmentState(id, FoundationState::Built);
			}
		}

		void walledWhole(FoundationId host) {
			for (std::size_t edge = 0; edge < 4; ++edge) {
				flushWall(host, edge);
			}
		}

		// The room holding every one of `points`, and no other room holding any.
		[[nodiscard]] bool oneRoomHolds(const std::vector<Vec2i64>& points) const {
			int holding = 0;
			for (const RoomFace& room : detectRooms(world)) {
				const auto inside = [&room](const Vec2i64& point) {
					return pointInRoom(point, room.ring, room.holes) == geometry::PointInPolygon::Inside;
				};
				if (std::ranges::all_of(points, inside)) {
					++holding;
				} else if (std::ranges::any_of(points, inside)) {
					return false;
				}
			}
			return holding == 1;
		}
	};

	// A 3 by 3 block of squares, each walled whole, every wall back to back with a neighbour's: nine rooms, the
	// slots between them none. With the wall between two in its middle row left out, one room spans both.
	TEST_F(SeamBlockTest, ABlockOfSquaresWalledWholeIsARoomEach) {
		for (const bool middleOpen : {false, true}) {
			SCOPED_TRACE(middleOpen ? "the middle two open to each other" : "every square walled whole");
			world = ConstructionWorld{};
			std::vector<FoundationId> squares;
			for (int row = 0; row < 3; ++row) {
				for (int column = 0; column < 3; ++column) {
					squares.push_back(square(3.0 * column, 3.0 * row, 3.0, 3.0));
				}
			}
			for (std::size_t index = 0; index < squares.size(); ++index) {
				for (std::size_t edge = 0; edge < 4; ++edge) {
					const bool between = middleOpen && ((index == 4 && edge == 1) || (index == 5 && edge == 3));
					if (!between) {
						flushWall(squares[index], edge);
					}
				}
			}
			EXPECT_EQ(detectRooms(world).size(), middleOpen ? 8U : 9U);
			if (middleOpen) {
				EXPECT_TRUE(oneRoomHolds({{4500, 4500}, {7500, 4500}}));
			}
		}
	}

	// In a dense block, every wall back to back with a neighbour's, a room across two squares A and B under a wide E,
	// its outline running along A's top wall, a cap, a piece of E's bottom wall, a cap, and B's top wall stopped short
	// of the seam: a room, though all its walls stand back to back somewhere. And B's left wall stopped part way up
	// the seam, back to back with A's right wall below that: B's outline carries the cap at its free end, still a room.
	TEST_F(SeamBlockTest, ARoomWhoseWallsAllStandBackToBackIsARoom) {
		for (const bool apart : {false, true}) {
			SCOPED_TRACE(apart ? "A and B apart, B's left wall part way up" : "A and B one room under E");
			world = ConstructionWorld{};
			const FoundationId a = square(0, 0, 3, 3);
			const FoundationId b = square(3, 0, 3, 3);
			for (const FoundationId neighbour :
				 {square(-3, 0, 3, 3), square(0, -3, 3, 3), square(3, -3, 3, 3), square(6, 0, 3, 3), square(0, 3, 6, 3)}) {
				walledWhole(neighbour);
			}
			flushWall(a, 0);
			flushWall(a, 2);
			flushWall(a, 3);
			flushWall(b, 0);
			flushWall(b, 1);
			if (apart) {
				flushWall(a, 1);
				flushWall(b, 2);
				flushWall(b, 3, 1500); // from B's top left corner down, stopped half way
			} else {
				flushWall(b, 2, 300);
			}
			EXPECT_EQ(detectRooms(world).size(), apart ? 7U : 6U);
			if (apart) {
				EXPECT_TRUE(oneRoomHolds({{1500, 1500}}));
				EXPECT_TRUE(oneRoomHolds({{4500, 1500}}));
			} else {
				EXPECT_TRUE(oneRoomHolds({{1500, 1500}, {4500, 1500}}));
			}
		}
	}

	// Two squares that meet, the last wall of one its seam wall, back to back with the neighbour's seam wall
	// already built, while the neighbour is open along its far side: that wall shuts in its own square only, so
	// its builders stand on the neighbour's open ground, past the neighbour's wall. The same whichever square's
	// seam wall is the last one, so whichever of the two back to back walls is built first.
	TEST_F(SeamBlockTest, ASeamWallClosingItsSquareIsBuiltFromTheNeighboursOpenGround) {
		for (const bool aLast : {true, false}) {
			SCOPED_TRACE(aLast ? "A's seam wall last" : "B's seam wall last");
			world = ConstructionWorld{};
			const FoundationId a = square(0, 0, 4, 4);
			const FoundationId b = square(4, 0, 4, 4);
			const FoundationId closing = aLast ? a : b;
			const FoundationId open = aLast ? b : a;
			const std::size_t  seamEdge = aLast ? 1 : 3;
			const std::size_t  openEdge = 2;
			for (std::size_t edge = 0; edge < 4; ++edge) {
				if (edge != seamEdge) {
					flushWall(closing, edge);
				}
				if (edge != openEdge) {
					flushWall(open, edge);
				}
			}
			flushWall(closing, seamEdge);
			const SegmentId last = world.segments().back().id;
			world.setSegmentState(last, FoundationState::Blueprint);

			const WallClosure closure(world, last);
			ASSERT_EQ(closure.stands().size(), 1U) << "one side has a way out";
			EXPECT_EQ(closure.stands().front().outward.x > 0.0F, aLast) << "toward the neighbour";
			const glm::vec2 inClosing = aLast ? glm::vec2{2.0F, 2.0F} : glm::vec2{6.0F, 2.0F};
			const glm::vec2 inOpen = aLast ? glm::vec2{6.0F, 2.0F} : glm::vec2{2.0F, 2.0F};
			EXPECT_TRUE(closure.shutsIn(world::WorldPoint{} + inClosing));
			EXPECT_FALSE(closure.shutsIn(world::WorldPoint{} + inOpen));
			EXPECT_TRUE(closure.stands().front().onSide(world::WorldPoint{} + inOpen));
		}
	}

	// Two flush walls back to back, the second up to the seam slack further from the seam than flush, still close
	// the slot between them: the bands up to 8 mm apart. A millimetre past the slack, they do not.
	TEST_F(SeamBlockTest, WallsBackToBackCloseOutToTheSlack) {
		for (std::int64_t further = 0; further <= kSeamSlackMm + 1; ++further) {
			SCOPED_TRACE(testing::Message() << further << " mm further from the seam");
			world = ConstructionWorld{};
			const FoundationId a = square(0, 0, 3, 3);
			const FoundationId b = square(3, 0, 3, 3);
			flushWall(a, 1);
			const std::int64_t		  inset = halfOf("Standard") + 2 + further;
			const SegmentCommitResult result =
				world.commitSegment(construction::test::at({3000 + inset, 2000}), construction::test::at({3000 + inset, 1000}), "Wood", "Standard", b, world.version());
			ASSERT_TRUE(result.ok());
			world.setSegmentState(result.id, FoundationState::Built);
			const std::vector<SeamClosure> closures = seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built);
			const bool					   backToBack =
				std::ranges::any_of(closures, [](const SeamClosure& closure) { return closure.shape == SeamClosureShape::BackToBack; });
			EXPECT_EQ(backToBack, further <= kSeamSlackMm);
		}
	}

	// Four squares at a point, two walls ending at their own corners there and the walls of two foundations
	// meeting at it: the links between diagonal corners cross, and the pockets they cut with the walls and the links
	// of ends against walls are covered by bands and fills. Closed ground, no room.
	TEST_F(SeamBlockTest, PocketsWhereCornerLinksCrossAreNoRooms) {
		const FoundationId northWest = square(0, 0, 3, 3);
		const FoundationId northEast = square(3, 0, 3, 3);
		const FoundationId southWest = square(0, 3, 3, 3);
		const FoundationId southEast = square(3, 3, 3, 3);
		flushWall(northWest, 2, 0, "Light");
		flushWall(northEast, 3, 0, "Heavy");
		flushWall(southWest, 1, 0, "Heavy");
		flushWall(southEast, 3, 0, "Light");
		flushWall(southEast, 0, 0, "Light");
		ASSERT_GE(
			std::ranges::count_if(
				seamClosures(world, construction::piecesInReach(world, construction::test::landingFrame()), SeamWalls::Built),
				[](const SeamClosure& closure) { return closure.shape == SeamClosureShape::CornerToCorner; }
			),
			2
		);
		EXPECT_TRUE(detectRooms(world).empty());
	}

	// A 3 by 3 block part walled, as a sweep left it, where walls back to back, ends against walls and corner
	// closures meet round two four-way points: the pockets there, a few millimetres of slot past each closure's
	// fill, are closed ground. One room, the middle column's.
	TEST_F(SeamBlockTest, PocketsAtAPartWalledFourWayPointAreNoRooms) {
		for (int row = 0; row < 3; ++row) {
			for (int column = 0; column < 3; ++column) {
				square(1.0 + 3.0 * column, 10.0 + 3.0 * row, 3.0, 3.0);
			}
		}
		struct PlannedWall {
			Vec2i64		from;
			Vec2i64		to;
			const char* preset;
		};
		const std::vector<PlannedWall> walls{
			{{3848, 12848}, {1152, 12848}, "Heavy"},
			{{7102, 15898}, {7102, 13102}, "Standard"},
			{{1152, 18848}, {1152, 16152}, "Heavy"},
			{{1152, 16152}, {3848, 16152}, "Heavy"},
			{{3898, 13102}, {3898, 15898}, "Standard"},
			{{3898, 15898}, {1102, 15898}, "Standard"},
			{{1102, 13102}, {3898, 13102}, "Standard"},
			{{4102, 12898}, {4102, 10102}, "Standard"},
			{{4102, 10102}, {6898, 10102}, "Standard"},
			{{6848, 13152}, {6848, 15848}, "Heavy"},
			{{6848, 15848}, {4152, 15848}, "Heavy"},
			{{9848, 10152}, {9848, 12848}, "Heavy"},
			{{7152, 12848}, {7152, 10152}, "Heavy"},
			{{6898, 16102}, {6898, 18898}, "Standard"},
			{{9848, 16152}, {9848, 18848}, "Heavy"},
		};
		for (const PlannedWall& planned : walls) {
			const auto host = std::ranges::find_if(world.foundations(), [&planned](const Foundation& foundation) {
				return geometry::pointInPolygon(planned.from, construction::test::millimeters(foundation.ring)) == geometry::PointInPolygon::Inside;
			});
			ASSERT_NE(host, world.foundations().end());
			const SegmentCommitResult result =
				world.commitSegment(construction::test::at(planned.from), construction::test::at(planned.to), "Wood", planned.preset, host->id, world.version());
			ASSERT_TRUE(result.ok());
			for (const SegmentId id : result.createdSegments) {
				world.setSegmentState(id, FoundationState::Built);
			}
		}
		EXPECT_EQ(detectRooms(world).size(), 1U);
		EXPECT_TRUE(oneRoomHolds({{5500, 13000}}));
	}

} // namespace
