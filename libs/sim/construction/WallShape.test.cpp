#include "WallShape.h"
#include <construction/ConstructionPoints.test.h>

#include "ConstructionWorld.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>
#include <offset/WallOffset.h>
#include <polygon/Polygon.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <gtest/gtest.h>
#include <initializer_list>
#include <numbers>
#include <string>
#include <tuple>
#include <utility>
#include <test-support/RepoRoot.h>
#include <vector>
#include <construction/StructureFrame.h>

using namespace construction;
using assets::ConstructionRegistry;
using geometry::Vec2i64;

namespace {

	constexpr double kTaperFraction = 0.2;
	// The turns of a whole circle a seam is tried at: a quarter turn is one of them.
	constexpr int kSeamAngles = 288;

	class WallShapeTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
			ASSERT_TRUE(ConstructionRegistry::Get().load(folder.string()));
		}
		void TearDown() override { ConstructionRegistry::Get().clear(); }

		SegmentId wall(Vec2i64 from, Vec2i64 to, FoundationState state, const std::string& thickness = "Standard") {
			const SegmentCommitResult result = world.commitSegment(construction::test::at(from), construction::test::at(to), "Wood", thickness, kInvalidFoundation, world.version());
			EXPECT_TRUE(result.ok());
			world.setSegmentState(result.id, state);
			return result.id;
		}

		const WallGraphShape* shapeHolding(const std::vector<WallGraphShape>& shapes, SegmentId segment) const {
			for (const WallGraphShape& shape : shapes) {
				for (const SegmentId member : shape.segments) {
					if (member == segment) {
						return &shape;
					}
				}
			}
			return nullptr;
		}

		static std::vector<std::uint16_t> stepsOf(const WallGraphShape& shape) {
			std::vector<std::uint16_t> steps;
			for (const std::uint8_t built : shape.built) {
				steps.push_back(built != 0 ? 1 : 0);
			}
			return steps;
		}

		ConstructionWorld world;
	};

	TEST_F(WallShapeTest, FootprintIgnoresOpenings) {
		const SegmentId run = wall({0, 0}, {4000, 0}, FoundationState::Built);
		const std::vector<geometry::OutlineEdge> before = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction).front().footprint;
		const OpeningId door = world.addOpening(run, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, kInvalidOpening);

		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.size(), 1U);
		const WallGraphShape& shape = shapes.front();
		ASSERT_EQ(shape.footprint.size(), before.size());
		for (std::size_t edge = 0; edge < before.size(); ++edge) {
			EXPECT_EQ(shape.footprint[edge].from, before[edge].from);
			EXPECT_EQ(shape.footprint[edge].to, before[edge].to);
		}
		// The door is a notch spec on its built wall: its 0.9 m clear width centred on the 4 m run.
		ASSERT_EQ(shape.notches.size(), 1U);
		EXPECT_EQ(shape.notches.front().opening, door);
		EXPECT_EQ(shape.notches.front().from, (Vec2i64{1550, 0}));
		EXPECT_EQ(shape.notches.front().to, (Vec2i64{2450, 0}));
		EXPECT_EQ(shape.notches.front().wallHalfMm, 100);
		EXPECT_TRUE(shape.notches.front().door);
		EXPECT_FALSE(shape.notches.front().built);
		// The taper is a fifth of the 0.2 m thickness.
		EXPECT_EQ(shape.taperMm.front(), 40);
		EXPECT_EQ(shape.origin, (Vec2i64{0, -100}));
	}

	// A blueprint wall's wireframe draws its openings' lines, so the shape holds them as it holds a built wall's.
	TEST_F(WallShapeTest, AnOpeningOnABlueprintWallIsAnUnbuiltNotch) {
		const SegmentId run = wall({0, 0}, {4000, 0}, FoundationState::Blueprint);
		const OpeningId window = world.addOpening(run, 0.5F, "Window", "Wood", "Regular");
		ASSERT_NE(window, kInvalidOpening);
		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.front().notches.size(), 1U);
		EXPECT_EQ(shapes.front().notches.front().opening, window);
		EXPECT_EQ(shapes.front().notches.front().segment, run);
		EXPECT_FALSE(shapes.front().notches.front().built);
	}

	TEST_F(WallShapeTest, NotchCarriesItsOpeningsThicknessAndHeights) {
		const SegmentId run = wall({0, 0}, {4000, 0}, FoundationState::Built, "Heavy");
		const OpeningId window = world.addOpening(run, 0.25F, "Window", "Wood", "Thin");
		const OpeningId door = world.addOpening(run, 0.75F, "Door", "Wood", "Thick");
		ASSERT_NE(window, kInvalidOpening);
		ASSERT_NE(door, kInvalidOpening);
		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.front().notches.size(), 2U);
		for (const WallNotchSpec& notch : shapes.front().notches) {
			EXPECT_EQ(notch.wallHalfMm, 150);
			EXPECT_EQ(notch.openingHalfMm, notch.door ? 60 : 25);
			EXPECT_EQ(notch.sillMm, notch.door ? 0 : 900);
			EXPECT_EQ(notch.headMm, 2000);
		}

		// The view is rebuilt when an opening's thickness changes: the shape's hash follows it.
		ConstructionWorld other;
		const SegmentCommitResult result = other.commitSegment(construction::test::at({0, 0}), construction::test::at({4000, 0}), "Wood", "Heavy", kInvalidFoundation, other.version());
		ASSERT_TRUE(result.ok());
		other.setSegmentState(result.id, FoundationState::Built);
		ASSERT_NE(other.addOpening(result.id, 0.25F, "Window", "Wood", "Regular"), kInvalidOpening);
		ASSERT_NE(other.addOpening(result.id, 0.75F, "Door", "Wood", "Thick"), kInvalidOpening);
		const std::vector<WallGraphShape> otherShapes = wallGraphShapes(other, construction::piecesInReach(other, construction::test::landingFrame()), kTaperFraction);
		EXPECT_EQ(otherShapes.front().footprintHash, shapes.front().footprintHash);
		EXPECT_NE(otherShapes.front().shapeHash, shapes.front().shapeHash);
	}

	TEST_F(WallShapeTest, BuiltGraphIsOneRegion) {
		wall({0, 0}, {4000, 0}, FoundationState::Built);
		wall({4000, 0}, {4000, 3000}, FoundationState::Built);
		wall({4000, 3000}, {0, 3000}, FoundationState::Built);
		wall({0, 3000}, {0, 0}, FoundationState::Built);

		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.size(), 1U);
		const std::vector<std::uint16_t> steps = stepsOf(shapes.front());
		const std::vector<WallRegion>	 regions = wallRegions(shapes.front(), steps);
		ASSERT_EQ(regions.size(), 1U);
		EXPECT_EQ(regions.front().members.size(), 4U);
		EXPECT_EQ(regions.front().heightSteps, 1);
	}

	TEST_F(WallShapeTest, BuiltAndBlueprintWallsAreTheirOwnRegions) {
		// A built wall with a blueprint at each end, the blueprints not touching each other: three regions, the
		// built one in the middle.
		const SegmentId first = wall({0, 0}, {4000, 0}, FoundationState::Blueprint);
		const SegmentId middle = wall({4000, 0}, {4000, 3000}, FoundationState::Built);
		const SegmentId last = wall({4000, 3000}, {0, 3000}, FoundationState::Blueprint);

		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.size(), 1U);
		const WallGraphShape& shape = shapes.front();
		EXPECT_EQ(shape.segments, (std::vector<SegmentId>{first, middle, last}));
		const std::vector<WallRegion> regions = wallRegions(shape, stepsOf(shape));
		ASSERT_EQ(regions.size(), 3U);
		EXPECT_EQ(regions[0].members, (std::vector<std::size_t>{0}));
		EXPECT_EQ(regions[1].members, (std::vector<std::size_t>{1}));
		EXPECT_EQ(regions[1].heightSteps, 1);
		EXPECT_EQ(regions[2].members, (std::vector<std::size_t>{2}));
		EXPECT_TRUE(regions[0].blueprint);
		EXPECT_FALSE(regions[1].blueprint);
		EXPECT_TRUE(regions[2].blueprint);

		// Finishing a blueprint joins it to the built wall's region.
		world.setSegmentState(first, FoundationState::Built);
		const std::vector<WallGraphShape> after = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		EXPECT_EQ(wallRegions(after.front(), stepsOf(after.front())).size(), 2U);
	}

	// The spec's names for the region tests (walls-with-height 14.7).
	class WallRegions : public WallShapeTest {};

	TEST_F(WallRegions, WallUnderWorkIsItsOwnRegion) {
		// Three built walls in a row, the middle one being torn down: it is a region of its own at its step, and the
		// two beside it, which no longer touch at one height, are two more.
		wall({0, 0}, {3000, 0}, FoundationState::Built);
		wall({3000, 0}, {6000, 0}, FoundationState::Built);
		wall({6000, 0}, {9000, 0}, FoundationState::Built);
		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.size(), 1U);
		const std::vector<WallRegion> regions = wallRegions(shapes.front(), std::vector<std::uint16_t>{50, 20, 50});
		ASSERT_EQ(regions.size(), 3U);
		EXPECT_EQ(regions[1].members, (std::vector<std::size_t>{1}));
		EXPECT_EQ(regions[1].heightSteps, 20);
		EXPECT_FALSE(regions[1].blueprint);
		// Two walls under work at one step are one region.
		const std::vector<WallRegion> together = wallRegions(shapes.front(), std::vector<std::uint16_t>{20, 20, 50});
		ASSERT_EQ(together.size(), 2U);
		EXPECT_EQ(together[0].members, (std::vector<std::size_t>{0, 1}));
	}

	TEST_F(WallRegions, BlueprintIsItsOwnRegion) {
		// A blueprint beside a built wall being torn down, both at one step: two regions, since only the blueprint
		// has a wireframe.
		wall({0, 0}, {3000, 0}, FoundationState::Built);
		wall({3000, 0}, {6000, 0}, FoundationState::Blueprint);
		wall({6000, 0}, {9000, 0}, FoundationState::Blueprint);
		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.size(), 1U);
		const std::vector<WallRegion> regions = wallRegions(shapes.front(), std::vector<std::uint16_t>{20, 20, 20});
		ASSERT_EQ(regions.size(), 2U);
		EXPECT_EQ(regions[0].members, (std::vector<std::size_t>{0}));
		EXPECT_FALSE(regions[0].blueprint);
		EXPECT_EQ(regions[1].members, (std::vector<std::size_t>{1, 2}));
		EXPECT_TRUE(regions[1].blueprint);
		EXPECT_EQ(regions[1].heightSteps, 20);
		EXPECT_FALSE(regions[1].takenDown);
		// One of the two blueprints taken down again is a region of its own, since it has no wireframe.
		const std::vector<WallRegion> cancelled = wallRegions(shapes.front(), std::vector<std::uint16_t>{20, 20, 20}, std::vector<std::uint8_t>{0, 0, 1});
		ASSERT_EQ(cancelled.size(), 3U);
		EXPECT_FALSE(cancelled[0].takenDown);
		EXPECT_FALSE(cancelled[1].takenDown);
		EXPECT_EQ(cancelled[2].members, (std::vector<std::size_t>{2}));
		EXPECT_TRUE(cancelled[2].blueprint);
		EXPECT_TRUE(cancelled[2].takenDown);
	}

	TEST_F(WallRegions, ProgressQuantisesToTheHeightStep) {
		// A 2.5 m wall in 0.05 m steps is 50 steps, and progress goes to the nearest.
		const std::uint16_t full = wallFullHeightSteps(2.5F, 0.05F);
		EXPECT_EQ(full, 50);
		EXPECT_EQ(wallHeightSteps(0.0F, full), 0);
		EXPECT_EQ(wallHeightSteps(0.009F, full), 0);
		EXPECT_EQ(wallHeightSteps(0.011F, full), 1);
		EXPECT_EQ(wallHeightSteps(0.5F, full), 25);
		EXPECT_EQ(wallHeightSteps(0.989F, full), 49);
		EXPECT_EQ(wallHeightSteps(0.991F, full), 50);
		EXPECT_EQ(wallHeightSteps(1.0F, full), 50);
		// Progress outside its range is held to it.
		EXPECT_EQ(wallHeightSteps(-0.5F, full), 0);
		EXPECT_EQ(wallHeightSteps(1.5F, full), 50);
		EXPECT_EQ(wallHeightSteps(std::numeric_limits<float>::infinity(), full), 50);
		// Progress that is no number (no work to do, 0 of 0) is none.
		EXPECT_EQ(wallHeightSteps(std::numeric_limits<float>::quiet_NaN(), full), 0);
		// The ratio is rounded, a step taller than the wall is one step, and the config's ranges give 1000 at most.
		EXPECT_EQ(wallFullHeightSteps(2.5F, 0.3F), 8);
		EXPECT_EQ(wallFullHeightSteps(2.5F, 1.0F), 3);
		EXPECT_EQ(wallFullHeightSteps(0.3F, 1.0F), 1);
		EXPECT_EQ(wallFullHeightSteps(10.0F, 0.01F), kMaxWallHeightSteps);
	}

	TEST_F(WallShapeTest, HashIgnoresUnrelatedGraphs) {
		const SegmentId near = wall({0, 0}, {4000, 0}, FoundationState::Built);
		const SegmentId far = wall({10000, 0}, {14000, 0}, FoundationState::Blueprint);

		const std::vector<WallGraphShape> before = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		world.setSegmentState(far, FoundationState::Built);
		const std::vector<WallGraphShape> after = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);

		EXPECT_EQ(shapeHolding(after, near)->shapeHash, shapeHolding(before, near)->shapeHash);
		EXPECT_NE(shapeHolding(after, far)->shapeHash, shapeHolding(before, far)->shapeHash);
		EXPECT_EQ(shapeHolding(after, far)->footprintHash, shapeHolding(before, far)->footprintHash) << "a state is not the footprint";

		// The taper enters the shape, not the footprint.
		const std::vector<WallGraphShape> tapered = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), 0.3);
		EXPECT_NE(shapeHolding(tapered, near)->shapeHash, shapeHolding(after, near)->shapeHash);
		EXPECT_EQ(shapeHolding(tapered, near)->footprintHash, shapeHolding(after, near)->footprintHash);
	}

	// Section 5.7: 4 m square foundations in a frame turned about its origin, each walled flush on the sides named
	// (0 south, 1 east, 2 north, 3 west, in the frame), as the snap guides place a flush wall: its centre line a half
	// thickness and 2 mm in from the edge.
	class WallSeamShapeTest : public WallShapeTest {
	  protected:
		static constexpr double kSide = 4000.0;

		[[nodiscard]] Vec2i64 at(double along, double across) const {
			const double radians = degrees * std::numbers::pi / 180.0;
			return {
				originMm + std::llround(10000.0 + along * std::cos(radians) - across * std::sin(radians)),
				originMm + std::llround(10000.0 + along * std::sin(radians) + across * std::cos(radians))
			};
		}

		[[nodiscard]] static double halfOf(const std::string& thickness) {
			return static_cast<double>(ConstructionRegistry::Get().getThicknessPreset("Wood", thickness)->halfThicknessMm);
		}

		FoundationId floored(double left, double bottom, double wide = kSide, double tall = kSide) {
			const CommitResult foundation =
				world.commitFoundation(construction::test::points(geometry::Ring{at(left, bottom), at(left + wide, bottom), at(left + wide, bottom + tall), at(left, bottom + tall)}), "Wood");
			EXPECT_TRUE(foundation.ok());
			world.setState(foundation.id, FoundationState::Built);
			return foundation.id;
		}

		SegmentId wallOn(FoundationId host, Vec2i64 from, Vec2i64 to, FoundationState state = FoundationState::Built, const std::string& thickness = "Standard") {
			const SegmentCommitResult result = world.commitSegment(construction::test::at(from), construction::test::at(to), "Wood", thickness, host, world.version());
			EXPECT_TRUE(result.ok());
			world.setSegmentState(result.id, state);
			return result.id;
		}

		std::vector<SegmentId> walled(
			double left, double bottom, std::initializer_list<int> sides, FoundationState state = FoundationState::Built, const std::string& thickness = "Standard"
		) {
			const FoundationId			 host = floored(left, bottom);
			const double				 inset = halfOf(thickness) + 2.0;
			const std::array<Vec2i64, 4> corners{
				at(left + inset, bottom + inset),
				at(left + kSide - inset, bottom + inset),
				at(left + kSide - inset, bottom + kSide - inset),
				at(left + inset, bottom + kSide - inset)
			};
			std::vector<SegmentId> made;
			for (const int side : sides) {
				made.push_back(wallOn(host, corners[static_cast<std::size_t>(side)], corners[static_cast<std::size_t>(side + 1) % 4], state, thickness));
			}
			return made;
		}

		struct Outline {
			std::vector<geometry::Ring> loops;
			double						squareMm = 0.0; // the loops' signed areas summed: what the outline encloses
			double						lengthMm = 0.0; // the loops' lengths summed
			bool						simple = true;

			/// Whether `point` is wall: within one loop more than it is within holes.
			[[nodiscard]] bool covers(const Vec2i64& point) const {
				std::size_t within = 0;
				for (const geometry::Ring& loop : loops) {
					within += geometry::pointInPolygon(point, loop) == geometry::PointInPolygon::Inside ? 1 : 0;
				}
				return within % 2 == 1;
			}
		};
		static Outline outlineOf(const WallGraphShape& shape) {
			Outline		   outline;
			geometry::Ring loop;
			for (const geometry::OutlineEdge& edge : shape.footprint) {
				loop.push_back(edge.from);
				outline.lengthMm += std::hypot(static_cast<double>(edge.to.x - edge.from.x), static_cast<double>(edge.to.y - edge.from.y));
				if (edge.to == loop.front()) {
					outline.squareMm += geometry::signedAreaDoubled(loop).toDouble() * 0.5;
					geometry::Ring forward = loop;
					if (geometry::signedAreaDoubled(forward).sign() < 0) {
						std::reverse(forward.begin(), forward.end());
					}
					outline.simple = outline.simple && geometry::isSimple(forward).pass;
					outline.loops.push_back(std::move(loop));
					loop.clear();
				}
			}
			EXPECT_TRUE(loop.empty()) << "an open loop";
			return outline;
		}

		/// The ground the shape's rings cover, each ring's own area summed: its bands, junctions, and fills. The
		/// outline encloses as much where the rings tile, and less where one lies over another.
		static double ringsSquareMm(const WallGraphShape& shape) {
			double squareMm = 0.0;
			for (const std::vector<geometry::Ring>* rings : {&shape.bands.bands, &shape.bands.junctions}) {
				for (const geometry::Ring& ring : *rings) {
					squareMm += geometry::signedAreaDoubled(ring).toDouble() * 0.5;
				}
			}
			for (const geometry::WallFill& fill : shape.fills) {
				squareMm += geometry::signedAreaDoubled(fill.ring).toDouble() * 0.5;
			}
			return squareMm;
		}

		/// The ground the shape's seam closures make wall: its fills' areas summed, and their outlines' lengths.
		struct Ground {
			double squareMm = 0.0;
			double lengthMm = 0.0;
		};
		static Ground groundOf(const WallGraphShape& shape) {
			Ground ground;
			for (const geometry::WallFill& fill : shape.fills) {
				ground.squareMm += geometry::signedAreaDoubled(fill.ring).toDouble() * 0.5;
				for (std::size_t corner = 0; corner < fill.ring.size(); ++corner) {
					const Vec2i64 from = fill.ring[corner];
					const Vec2i64 to = fill.ring[(corner + 1) % fill.ring.size()];
					ground.lengthMm += std::hypot(static_cast<double>(to.x - from.x), static_cast<double>(to.y - from.y));
				}
			}
			return ground;
		}

		/// Turned, every corner is rounded to its millimetre, and a ring's area moves by up to that along each edge.
		/// The outline encloses what the rings cover to within this for each millimetre of its length: over the three
		/// joins at 288 angles and three pairs of thicknesses the most is 0.16, and over three and four rooms round a
		/// corner 0.13. A ring laid over another, or ground left open between two, is off by its own area.
		static constexpr double kTiledWithinMm = 0.25;
		/// And the ground between walls of one thickness is the area it has unturned, to within this for each
		/// millimetre of the fills' outlines: the walls' faces each round up to 0.7 mm nearer or further, and the
		/// most over the same seams is 0.64, in the slot between walls back to back. Ground short by a patch at a
		/// corner is short by more wherever the ground is not itself such a slot. Walls of two thicknesses are not
		/// held to it. A Light wall that ends level with the corner of a Heavy room is end to end with one or the
		/// other of the corner's two walls, a tie in seamClosures that the rounding of the turn settles, and the two
		/// closures' grounds reach 0.08 m and 0.15 m up the Heavy wall's face from the Light wall's: 35 400 and 47 100
		/// square millimetres for the same two rooms.
		static constexpr double kGroundWithinMm = 1.5;

		/// Two foundations side by side, the left walled in `left` and the right in `right`. Each has its walls on
		/// the three sides away from the seam, and its wall on the seam where `leftClosed` or `rightClosed`.
		void twoRooms(bool leftClosed, bool rightClosed, const std::string& left = "Standard", const std::string& right = "Standard") {
			world = ConstructionWorld();
			if (leftClosed) {
				walled(0.0, 0.0, {0, 1, 2, 3}, FoundationState::Built, left);
			} else {
				walled(0.0, 0.0, {3, 0, 2}, FoundationState::Built, left);
			}
			if (rightClosed) {
				walled(kSide, 0.0, {0, 1, 2, 3}, FoundationState::Built, right);
			} else {
				walled(kSide, 0.0, {0, 1, 2}, FoundationState::Built, right);
			}
		}

		double		 degrees = 0.0;
		std::int64_t originMm = 0;
	};

	// A seam at every angle, between walls of one thickness and of two. The three joins along a shared edge (walls end
	// to end, 204 mm apart; ends 104 mm short of a wall's side; walls back to back, 4 mm apart) each give one shape
	// whose outline is simple and has the loops its rooms have, with the ground between the walls inside it: points
	// across that ground are wall. At a quarter turn nothing is rounded, and the outline encloses the walls and the
	// ground between to the square millimetre. Turned, the outline encloses what the rings cover, and between walls of
	// one thickness the ground is the area it has unturned, each to within the rounding of the corners (kTiledWithinMm,
	// kGroundWithinMm), so ground laid over a wall or short of a corner counts wherever the points above are not. A
	// blueprint wall is joined as a built one is, and is its own region.
	TEST_F(WallSeamShapeTest, ASeamAtAnyAngleIsOneSimpleOutline) {
		struct Join {
			bool		leftClosed;
			bool		rightClosed;
			std::size_t loops;
			std::size_t fills;
			std::size_t seamEnds;
		};
		static constexpr std::array<Join, 3> kJoins{{{false, false, 2, 2, 4}, {true, false, 3, 2, 2}, {true, true, 3, 1, 0}}};
		// What the walls and the ground between them cover, unturned, with every wall `half` thick to a side: the two
		// foundations less 2 mm all round, less the rooms.
		const auto squareMmOf = [](const Join& join, double half) {
			const double room = 3996.0 - 4.0 * half;
			if (join.leftClosed && join.rightClosed) {
				return 7996.0 * 3996.0 - 2.0 * room * room;
			}
			return 7996.0 * 3996.0 - (join.leftClosed ? room * room + (4000.0 - 2.0 * half) * room : (7996.0 - 4.0 * half) * room);
		};
		static constexpr std::array<std::array<const char*, 2>, 3> kThicknesses{{{"Standard", "Standard"}, {"Heavy", "Light"}, {"Light", "Heavy"}}};
		std::size_t notOne = 0;
		std::size_t wrongLoops = 0;
		std::size_t notSimple = 0;
		std::size_t wrongFills = 0;
		std::size_t open = 0;
		std::size_t notTiled = 0;
		std::size_t wrongGround = 0;
		std::size_t seams = 0;
		for (const std::array<const char*, 2>& thickness : kThicknesses) {
			const double left = halfOf(thickness[0]);
			const double right = halfOf(thickness[1]);
			const double thinner = std::min(left, right);
			std::array<double, kJoins.size()> unturned{}; // the ground of each join at the first angle, which is no turn
			for (int step = 0; step < kSeamAngles; ++step) {
				degrees = 360.0 * step / kSeamAngles;
				for (const Join& join : kJoins) {
					twoRooms(join.leftClosed, join.rightClosed, thickness[0], thickness[1]);
					const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
					++seams;
					if (shapes.size() != 1) {
						++notOne;
						continue;
					}
					const WallGraphShape& shape = shapes.front();
					const Outline		  outline = outlineOf(shape);
					wrongLoops += outline.loops.size() == join.loops ? 0 : 1;
					notSimple += outline.simple ? 0 : 1;
					wrongFills += shape.fills.size() == join.fills && shape.seamEnds.size() == join.seamEnds ? 0 : 1;
					// Points over the ground between the walls: across the south and north pairs' ends, or up the seam.
					std::vector<Vec2i64> between;
					if (join.leftClosed && join.rightClosed) {
						for (const double across : {400.0, 1000.0, 2000.0, 3000.0, 3600.0}) {
							between.push_back(at(kSide, across));
						}
					} else {
						const double along = join.leftClosed ? kSide + right * 0.5 + 1.0 : kSide;
						const double span = join.leftClosed ? right : thinner;
						for (const double across : {5.0, span + 2.0, 2.0 * span - 1.0}) {
							between.push_back(at(along, across));
							between.push_back(at(along, kSide - across));
						}
					}
					open += std::all_of(between.begin(), between.end(), [&](const Vec2i64& point) { return outline.covers(point); }) ? 0 : 1;
					const Ground	  ground = groundOf(shape);
					const std::size_t which = static_cast<std::size_t>(&join - kJoins.data());
					if (step == 0) {
						unturned[which] = ground.squareMm;
					}
					notTiled += std::abs(outline.squareMm - ringsSquareMm(shape)) <= kTiledWithinMm * outline.lengthMm ? 0 : 1;
					// Between walls of two thicknesses the ground is not one area: see kGroundWithinMm.
					wrongGround += left != right || std::abs(ground.squareMm - unturned[which]) <= kGroundWithinMm * ground.lengthMm ? 0 : 1;
					if (step % (kSeamAngles / 4) == 0) {
						EXPECT_DOUBLE_EQ(outline.squareMm, ringsSquareMm(shape)) << thickness[0] << " and " << thickness[1] << " at " << degrees;
						if (left == right) {
							EXPECT_DOUBLE_EQ(outline.squareMm, squareMmOf(join, left)) << degrees;
							EXPECT_EQ(wallRegions(shape, stepsOf(shape)).size(), 1U) << "built walls a fill joins are one region";
						}
					}
				}
			}
		}
		EXPECT_EQ(seams, kThicknesses.size() * kJoins.size() * static_cast<std::size_t>(kSeamAngles));
		EXPECT_EQ(notOne, 0U);
		EXPECT_EQ(wrongLoops, 0U);
		EXPECT_EQ(notSimple, 0U);
		EXPECT_EQ(wrongFills, 0U);
		EXPECT_EQ(open, 0U) << "ground between two walls that is not wall";
		EXPECT_EQ(notTiled, 0U) << "outlines that enclose more or less than their rings cover";
		EXPECT_EQ(wrongGround, 0U) << "seams whose ground is not the area it has unturned";

		degrees = 28.7;
		world = ConstructionWorld();
		walled(0.0, 0.0, {3, 0, 2});
		const std::vector<SegmentId>	  planned = walled(kSide, 0.0, {0, 1, 2}, FoundationState::Blueprint);
		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.size(), 1U);
		EXPECT_EQ(shapes.front().fills.size(), 2U);
		EXPECT_EQ(wallRegions(shapes.front(), stepsOf(shapes.front())).size(), 2U);
		const std::uint64_t before = shapes.front().shapeHash;
		world.setSegmentState(planned.front(), FoundationState::Built);
		EXPECT_NE(wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction).front().shapeHash, before);
	}

	// Two foundations that touch at one corner, both walled all round: one shape, one outer loop round both rooms and
	// the ground between their corners.
	TEST_F(WallSeamShapeTest, WallsCornerToCornerAcrossASeamAreOneOutline) {
		for (const double turned : {0.0, 28.7}) {
			SCOPED_TRACE(turned);
			degrees = turned;
			world = ConstructionWorld();
			walled(0.0, 0.0, {0, 1, 2, 3});
			walled(kSide, kSide, {0, 1, 2, 3});
			const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
			ASSERT_EQ(shapes.size(), 1U);
			EXPECT_FALSE(shapes.front().fills.empty());
			const Outline outline = outlineOf(shapes.front());
			EXPECT_EQ(outline.loops.size(), 3U);
			EXPECT_TRUE(outline.simple);
			EXPECT_TRUE(outline.covers(at(kSide, kSide)));
			EXPECT_GT(outline.squareMm, 2.0 * (3996.0 * 3996.0 - 3596.0 * 3596.0) + 8000.0) << "the ground between the corners is wall";
		}
	}

	// Three foundations in an L and four in a block, each walled all round: the closures' grounds touch where the
	// seams cross, and the ground of the closure between two rooms corner to corner reaches over the corner of the
	// room beside both. One shape, an outer loop and each room's inner one, and no ground laid over a wall or over
	// other ground: unturned, the outline encloses exactly what the rings cover, and turned it does to within the
	// rounding of the corners, with the ground between the rooms the area it has unturned.
	TEST_F(WallSeamShapeTest, RoomsRoundOneCornerAreOneOutline) {
		std::size_t wrong = 0;
		std::size_t notTiled = 0;
		std::size_t wrongGround = 0;
		for (const std::size_t rooms : {std::size_t{3}, std::size_t{4}}) {
			double unturned = 0.0;
			for (int step = 0; step < 48; ++step) {
				degrees = 7.5 * step;
				world = ConstructionWorld();
				walled(0.0, 0.0, {0, 1, 2, 3});
				walled(kSide, 0.0, {0, 1, 2, 3});
				walled(0.0, kSide, {0, 1, 2, 3});
				if (rooms == 4) {
					walled(kSide, kSide, {0, 1, 2, 3});
				}
				const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
				if (shapes.size() != 1) {
					++wrong;
					continue;
				}
				const Outline outline = outlineOf(shapes.front());
				const bool	  whole = outline.loops.size() == rooms + 1 && outline.simple && outline.covers(at(kSide, 2000.0)) &&
									  outline.covers(at(2000.0, kSide)) && outline.covers(at(kSide - 50.0, kSide - 50.0));
				wrong += whole ? 0 : 1;
				const Ground ground = groundOf(shapes.front());
				if (step == 0) {
					unturned = ground.squareMm;
				}
				notTiled += std::abs(outline.squareMm - ringsSquareMm(shapes.front())) <= kTiledWithinMm * outline.lengthMm ? 0 : 1;
				wrongGround += std::abs(ground.squareMm - unturned) <= kGroundWithinMm * ground.lengthMm ? 0 : 1;
				if (step % 12 == 0) {
					EXPECT_DOUBLE_EQ(outline.squareMm, ringsSquareMm(shapes.front())) << rooms << " rooms at " << degrees;
				}
			}
		}
		EXPECT_EQ(wrong, 0U);
		EXPECT_EQ(notTiled, 0U) << "outlines that enclose more or less than their rings cover";
		EXPECT_EQ(wrongGround, 0U) << "blocks whose ground is not the area it has unturned";
	}

	// A wall that meets the seam at a slant. Its end against the side of the wall across the seam: its line runs on to
	// that wall's near face along the closure's link, which is square to that wall and not along the slanted one. Its
	// end at the end of a wall across the seam: each line runs on to the other's end.
	TEST_F(WallSeamShapeTest, ASlantedEndRunsOnAlongTheClosuresLink) {
		for (const double slant : {30.0, 55.0}) {
			SCOPED_TRACE(slant);
			const double  radians = slant * std::numbers::pi / 180.0;
			const Vec2i64 far = at(4102.0 + 1500.0 * std::cos(radians), 2000.0 + 1500.0 * std::sin(radians));

			world = ConstructionWorld();
			walled(0.0, 0.0, {1});
			const SegmentId against = wallOn(floored(kSide, 0.0), at(4102.0, 2000.0), far);
			std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
			ASSERT_EQ(shapes.size(), 1U);
			EXPECT_TRUE(outlineOf(shapes.front()).simple);
			EXPECT_EQ(outlineOf(shapes.front()).loops.size(), 1U);
			ASSERT_EQ(shapes.front().seamEnds.size(), 1U);
			EXPECT_EQ(shapes.front().segments[shapes.front().seamEnds.front().segment], against);
			EXPECT_EQ(shapes.front().seamEnds.front().reachTo, at(3998.0, 2000.0)) << "the east wall's near face, square across from the end";

			world = ConstructionWorld();
			const SegmentId straight = wallOn(floored(0.0, 0.0), at(102.0, 102.0), at(3898.0, 102.0));
			const Vec2i64	rising = at(4102.0 + 1500.0 * std::cos(radians), 102.0 + 1500.0 * std::sin(radians));
			const SegmentId slanted = wallOn(floored(kSide, 0.0), at(4102.0, 102.0), rising);
			shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
			ASSERT_EQ(shapes.size(), 1U);
			EXPECT_TRUE(outlineOf(shapes.front()).simple);
			EXPECT_EQ(outlineOf(shapes.front()).loops.size(), 1U);
			ASSERT_EQ(shapes.front().seamEnds.size(), 2U);
			for (const WallSeamEnd& end : shapes.front().seamEnds) {
				const SegmentId wall = shapes.front().segments[end.segment];
				EXPECT_TRUE(wall == straight || wall == slanted);
				EXPECT_EQ(end.reachTo, wall == straight ? at(4102.0, 102.0) : at(3898.0, 102.0));
			}
		}
	}

	// A wall up the seam that stops halfway, and a wall square to the seam whose end stands level with that stop, short
	// of it, or past it. Short of it or level, the end is against the wall's side and runs on to its near face, square
	// across. Past it, seamClosures gives no closure against the side, whose foot would fall off the wall's end: the
	// two ends are end to end and each runs on to the other. So a seam end's reachTo is never on a link at a slant to
	// the wall across, which WallSeamEnd says.
	TEST_F(WallSeamShapeTest, AnEndPastTheEndOfTheWallAcrossIsEndToEndWithIt) {
		for (const double past : {-50.0, 0.0, 30.0, 80.0}) {
			SCOPED_TRACE(past);
			world = ConstructionWorld();
			const SegmentId upTheSeam = wallOn(floored(0.0, 0.0), at(3898.0, 102.0), at(3898.0, 2000.0));
			const SegmentId square = wallOn(floored(kSide, 0.0), at(4102.0, 2000.0 + past), at(6000.0, 2000.0 + past));
			const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
			ASSERT_EQ(shapes.size(), 1U);
			const WallGraphShape& shape = shapes.front();
			ASSERT_EQ(shape.seamEnds.size(), past > 0.0 ? 2U : 1U);
			for (const WallSeamEnd& end : shape.seamEnds) {
				if (shape.segments[end.segment] == upTheSeam) {
					EXPECT_EQ(end.reachTo, at(4102.0, 2000.0 + past));
				} else {
					EXPECT_EQ(shape.segments[end.segment], square);
					EXPECT_EQ(end.reachTo, past > 0.0 ? at(3898.0, 2000.0) : at(3998.0, 2000.0 + past));
				}
			}
		}
	}

	// A blueprint being taken down again beside a built wall, end to end across a seam: still one shape with the
	// ground between, the walls taken down a region of their own.
	TEST_F(WallSeamShapeTest, AWallBeingTakenDownIsJoinedAndItsOwnRegion) {
		walled(0.0, 0.0, {3, 0, 2});
		walled(kSide, 0.0, {0, 1, 2}, FoundationState::Blueprint);
		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.size(), 1U);
		const WallGraphShape& shape = shapes.front();
		EXPECT_EQ(shape.fills.size(), 2U);
		std::vector<std::uint16_t> steps;
		std::vector<std::uint8_t>  takenDown;
		for (const std::uint8_t built : shape.built) {
			steps.push_back(built != 0 ? 4 : 2);
			takenDown.push_back(built != 0 ? 0 : 1);
		}
		const std::vector<WallRegion> regions = wallRegions(shape, steps, takenDown);
		ASSERT_EQ(regions.size(), 2U);
		EXPECT_FALSE(regions[0].blueprint);
		EXPECT_FALSE(regions[0].takenDown);
		EXPECT_TRUE(regions[1].blueprint);
		EXPECT_TRUE(regions[1].takenDown);
		EXPECT_EQ(regions[0].members.size() + regions[1].members.size(), shape.segments.size());
	}

	// Walls end to end across a seam on the south and on the north. With one of the four removed its partner's end is
	// free again, the ground between is gone, and nothing is left that names it. With the north pair's too the two
	// foundations' walls are two shapes.
	TEST_F(WallSeamShapeTest, ARemovedWallTakesItsClosureWithIt) {
		walled(0.0, 0.0, {3, 0, 2});
		const std::vector<SegmentId> right = walled(kSide, 0.0, {0, 1, 2});
		ASSERT_TRUE(world.removeSegment(right[0]));
		std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.size(), 1U);
		const WallGraphShape& joined = shapes.front();
		EXPECT_EQ(joined.segments.size(), 5U);
		EXPECT_EQ(joined.fills.size(), 1U);
		EXPECT_EQ(joined.seamEnds.size(), 2U);
		for (const geometry::WallFill& fill : joined.fills) {
			for (const std::size_t member : fill.segments) {
				EXPECT_LT(member, joined.segments.size());
			}
		}
		for (const WallSeamEnd& end : joined.seamEnds) {
			EXPECT_LT(end.segment, joined.segments.size());
			EXPECT_LT(end.fill, joined.fills.size());
		}
		const Outline outline = outlineOf(joined);
		EXPECT_EQ(outline.loops.size(), 1U);
		EXPECT_TRUE(outline.simple);
		EXPECT_FALSE(outline.covers(at(kSide, 102.0))) << "the ground where the south walls met";
		EXPECT_TRUE(outline.covers(at(kSide, kSide - 102.0)));

		ASSERT_TRUE(world.removeSegment(right[2]));
		shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.size(), 2U);
		for (const WallGraphShape& shape : shapes) {
			EXPECT_TRUE(shape.fills.empty());
			EXPECT_TRUE(shape.seamEnds.empty());
			EXPECT_EQ(outlineOf(shape).loops.size(), 1U);
		}
	}

	// The joins 5 000 km east and north of the origin, near the main sheet's last row, are the joins beside it, moved:
	// every corner of the outline and of the closures' ground stands where it did.
	TEST_F(WallSeamShapeTest, SeamJoinsHoldFarFromTheOrigin) {
		static constexpr std::int64_t kFar = 5'000'000'000;
		for (const double turned : {0.0, 28.7, 47.5}) {
			for (const auto& [leftClosed, rightClosed] : {std::pair{false, false}, std::pair{true, false}, std::pair{true, true}}) {
				SCOPED_TRACE(turned);
				degrees = turned;
				originMm = 0;
				twoRooms(leftClosed, rightClosed);
				// Each read in its structure's frame, whose corner is where the shapes' millimetres start.
				ASSERT_EQ(world.structures().size(), 1U);
				const world::Frame				  nearFrame = world.structures().front().frame;
				const std::vector<WallGraphShape> near = wallGraphShapes(world, world.structures().front(), kTaperFraction);
				originMm = kFar;
				twoRooms(leftClosed, rightClosed);
				ASSERT_EQ(world.structures().size(), 1U);
				const world::Frame				  farFrame = world.structures().front().frame;
				const std::vector<WallGraphShape> far = wallGraphShapes(world, world.structures().front(), kTaperFraction);
				ASSERT_EQ(near.size(), 1U);
				ASSERT_EQ(far.size(), 1U);
				const Vec2i64 corners = construction::test::millimeters(farFrame.point(Vec2i64{0, 0})) -
										construction::test::millimeters(nearFrame.point(Vec2i64{0, 0}));
				const Vec2i64 moved = Vec2i64{kFar, kFar} - corners;
				ASSERT_EQ(far.front().footprint.size(), near.front().footprint.size());
				for (std::size_t edge = 0; edge < near.front().footprint.size(); ++edge) {
					EXPECT_EQ(far.front().footprint[edge].from, near.front().footprint[edge].from + moved);
					EXPECT_EQ(far.front().footprint[edge].to, near.front().footprint[edge].to + moved);
				}
				ASSERT_EQ(far.front().fills.size(), near.front().fills.size());
				for (std::size_t fill = 0; fill < near.front().fills.size(); ++fill) {
					geometry::Ring ring = near.front().fills[fill].ring;
					for (Vec2i64& corner : ring) {
						corner = corner + moved;
					}
					EXPECT_EQ(far.front().fills[fill].ring, ring);
				}
				ASSERT_EQ(far.front().seamEnds.size(), near.front().seamEnds.size());
				for (std::size_t end = 0; end < near.front().seamEnds.size(); ++end) {
					EXPECT_EQ(far.front().seamEnds[end].reachTo, near.front().seamEnds[end].reachTo + moved);
				}
			}
		}
	}

	// What a closure's ground is cut from is what stands beside it. A wall up a seam in `runs` stretches, a wall
	// branching off it at each joint between them, and `closing` walls of the foundation across the seam ending
	// against it: each closure is cut from the same few rings whether the walls they end against are a graph of 11
	// walls or of 95, and twice the closures are cut from twice the rings.
	TEST_F(WallSeamShapeTest, AClosureIsCutFromWhatStandsBesideIt) {
		const auto workOf = [&](int runs, int closing) {
			world = ConstructionWorld();
			const double	   tall = 2000.0 * runs;
			const FoundationId west = floored(0.0, 0.0, kSide, tall);
			const FoundationId east = floored(kSide, 0.0, kSide, tall);
			for (int run = 0; run < runs; ++run) {
				const double from = run == 0 ? 102.0 : 2000.0 * run;
				const double to = run + 1 == runs ? tall - 102.0 : 2000.0 * (run + 1);
				wallOn(west, at(3898.0, from), at(3898.0, to));
				if (run > 0) {
					wallOn(west, at(3898.0, from), at(1000.0, from));
				}
			}
			for (int wall = 0; wall < closing; ++wall) {
				wallOn(east, at(4102.0, 1000.0 + 2000.0 * wall), at(7000.0, 1000.0 + 2000.0 * wall));
			}
			WallShapeWork					  work;
			const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction, &work);
			EXPECT_EQ(shapes.size(), 1U);
			EXPECT_EQ(shapes.front().segments.size(), static_cast<std::size_t>(2 * runs - 1 + closing));
			EXPECT_EQ(shapes.front().fills.size(), static_cast<std::size_t>(closing));
			EXPECT_TRUE(outlineOf(shapes.front()).simple);
			return work;
		};
		const WallShapeWork small = workOf(6, 6);
		const WallShapeWork large = workOf(48, 6);
		const WallShapeWork more = workOf(48, 12);
		EXPECT_EQ(small.closures, 6U);
		EXPECT_EQ(large.closures, 6U);
		EXPECT_EQ(more.closures, 12U);
		EXPECT_EQ(small.mostRingsCutFrom, 2U) << "the closing wall's band and the band it ends against";
		EXPECT_EQ(large.mostRingsCutFrom, small.mostRingsCutFrom);
		EXPECT_EQ(large.ringsCutFrom, small.ringsCutFrom);
		EXPECT_EQ(more.mostRingsCutFrom, small.mostRingsCutFrom);
		EXPECT_EQ(more.ringsCutFrom, 2 * small.ringsCutFrom);
	}

	// A shape of several graphs has the bands resolveWallBands gives its walls resolved together, ring for ring: it
	// is each graph's own bands put in the shape's order, so a shape of accepted graphs is accepted.
	TEST_F(WallSeamShapeTest, AShapeOfSeveralGraphsHasTheBandsOfItsWallsTogether) {
		for (const double turned : {0.0, 28.7}) {
			degrees = turned;
			for (const std::size_t rooms : {std::size_t{2}, std::size_t{4}}) {
				SCOPED_TRACE(rooms);
				world = ConstructionWorld();
				walled(0.0, 0.0, {0, 1, 2, 3}, FoundationState::Built, "Heavy");
				walled(kSide, 0.0, {0, 1, 2});
				if (rooms == 4) {
					walled(0.0, kSide, {0, 1, 2, 3}, FoundationState::Built, "Light");
					walled(kSide, kSide, {1, 2, 3});
				}
				const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
				ASSERT_EQ(shapes.size(), 1U);
				const WallGraphShape&	  shape = shapes.front();
				const geometry::WallBands together = geometry::resolveWallBands(shape.geometrySegments, geometry::kDefaultMiterLimit);
				EXPECT_TRUE(shape.accepted());
				EXPECT_EQ(shape.bands.status, together.status);
				EXPECT_EQ(shape.bands.bands, together.bands);
				EXPECT_EQ(shape.bands.junctions, together.junctions);
				EXPECT_EQ(shape.bands.junctionSegments, together.junctionSegments);
				EXPECT_EQ(shape.bands.trimAtA, together.trimAtA);
				EXPECT_EQ(shape.bands.trimAtB, together.trimAtB);
			}
		}
	}

	TEST_F(WallShapeTest, RejectedGraphHashFollowsItsWalls) {
		// Worlds holding the same rejected graph but for one wall's end: its centrelines come from it, so the shape differs.
		const auto hashOf = [](Vec2i64 legEnd, const std::string& thickness) {
			ConstructionWorld other;
			for (const auto& [from, to] : {std::pair{Vec2i64{10000, 0}, Vec2i64{11000, 0}}, std::pair{Vec2i64{11000, 0}, legEnd}}) {
				const SegmentCommitResult result = other.commitSegment(construction::test::at(from), construction::test::at(to), "Wood", thickness, kInvalidFoundation, other.version());
				EXPECT_TRUE(result.ok());
			}
			const std::vector<WallGraphShape> shapes = wallGraphShapes(other, construction::piecesInReach(other, construction::test::landingFrame()), kTaperFraction);
			EXPECT_EQ(shapes.size(), 1U);
			EXPECT_FALSE(shapes.front().accepted());
			return shapes.front().shapeHash;
		};
		const std::uint64_t first = hashOf({11000, 50}, "Standard");
		EXPECT_EQ(hashOf({11000, 50}, "Standard"), first);
		EXPECT_NE(hashOf({11000, 60}, "Standard"), first) << "a moved wall";
	}

	TEST_F(WallShapeTest, RejectedGraphHasNoFootprint) {
		// A 50 mm leg off a corner: the corner's trim (half the 200 mm thickness) overruns it.
		wall({10000, 0}, {11000, 0}, FoundationState::Built);
		wall({11000, 0}, {11000, 50}, FoundationState::Built);
		const SegmentId fine = wall({0, 0}, {4000, 0}, FoundationState::Built);

		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), kTaperFraction);
		ASSERT_EQ(shapes.size(), 2U);
		for (const WallGraphShape& shape : shapes) {
			const bool holdsFine = shape.segments.front() == fine;
			EXPECT_EQ(shape.accepted(), holdsFine);
			EXPECT_EQ(shape.footprint.empty(), !holdsFine);
		}
	}

} // namespace
