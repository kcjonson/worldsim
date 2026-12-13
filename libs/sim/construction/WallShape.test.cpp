#include "WallShape.h"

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

using namespace construction;
using assets::ConstructionRegistry;
using geometry::Vec2i64;

namespace {

	constexpr double kTaperFraction = 0.2;

	class WallShapeTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
			ASSERT_TRUE(ConstructionRegistry::Get().load(folder.string()));
		}
		void TearDown() override { ConstructionRegistry::Get().clear(); }

		SegmentId wall(Vec2i64 from, Vec2i64 to, FoundationState state, const std::string& thickness = "Standard") {
			const SegmentCommitResult result = world.commitSegment(from, to, "Wood", thickness, kInvalidFoundation, world.version());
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
		const std::vector<geometry::OutlineEdge> before = wallGraphShapes(world, kTaperFraction).front().footprint;
		const OpeningId door = world.addOpening(run, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, kInvalidOpening);

		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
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
		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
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
		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
		ASSERT_EQ(shapes.front().notches.size(), 2U);
		for (const WallNotchSpec& notch : shapes.front().notches) {
			EXPECT_EQ(notch.wallHalfMm, 150);
			EXPECT_EQ(notch.openingHalfMm, notch.door ? 60 : 25);
			EXPECT_EQ(notch.sillMm, notch.door ? 0 : 900);
			EXPECT_EQ(notch.headMm, 2000);
		}

		// The view is rebuilt when an opening's thickness changes: the shape's hash follows it.
		ConstructionWorld other;
		const SegmentCommitResult result = other.commitSegment({0, 0}, {4000, 0}, "Wood", "Heavy", kInvalidFoundation, other.version());
		ASSERT_TRUE(result.ok());
		other.setSegmentState(result.id, FoundationState::Built);
		ASSERT_NE(other.addOpening(result.id, 0.25F, "Window", "Wood", "Regular"), kInvalidOpening);
		ASSERT_NE(other.addOpening(result.id, 0.75F, "Door", "Wood", "Thick"), kInvalidOpening);
		const std::vector<WallGraphShape> otherShapes = wallGraphShapes(other, kTaperFraction);
		EXPECT_EQ(otherShapes.front().footprintHash, shapes.front().footprintHash);
		EXPECT_NE(otherShapes.front().shapeHash, shapes.front().shapeHash);
	}

	TEST_F(WallShapeTest, BuiltGraphIsOneRegion) {
		wall({0, 0}, {4000, 0}, FoundationState::Built);
		wall({4000, 0}, {4000, 3000}, FoundationState::Built);
		wall({4000, 3000}, {0, 3000}, FoundationState::Built);
		wall({0, 3000}, {0, 0}, FoundationState::Built);

		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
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

		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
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
		const std::vector<WallGraphShape> after = wallGraphShapes(world, kTaperFraction);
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
		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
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
		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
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

		const std::vector<WallGraphShape> before = wallGraphShapes(world, kTaperFraction);
		world.setSegmentState(far, FoundationState::Built);
		const std::vector<WallGraphShape> after = wallGraphShapes(world, kTaperFraction);

		EXPECT_EQ(shapeHolding(after, near)->shapeHash, shapeHolding(before, near)->shapeHash);
		EXPECT_NE(shapeHolding(after, far)->shapeHash, shapeHolding(before, far)->shapeHash);
		EXPECT_EQ(shapeHolding(after, far)->footprintHash, shapeHolding(before, far)->footprintHash) << "a state is not the footprint";

		// The taper enters the shape, not the footprint.
		const std::vector<WallGraphShape> tapered = wallGraphShapes(world, 0.3);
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
				std::llround(10000.0 + along * std::cos(radians) - across * std::sin(radians)),
				std::llround(10000.0 + along * std::sin(radians) + across * std::cos(radians))
			};
		}

		std::vector<SegmentId> walled(double left, double bottom, std::initializer_list<int> sides, FoundationState state = FoundationState::Built) {
			const CommitResult foundation = world.commitFoundation(
				geometry::Ring{at(left, bottom), at(left + kSide, bottom), at(left + kSide, bottom + kSide), at(left, bottom + kSide)}, "Wood"
			);
			EXPECT_TRUE(foundation.ok());
			world.setState(foundation.id, FoundationState::Built);
			const double inset = static_cast<double>(ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm + 2);
			const std::array<Vec2i64, 4> corners{
				at(left + inset, bottom + inset),
				at(left + kSide - inset, bottom + inset),
				at(left + kSide - inset, bottom + kSide - inset),
				at(left + inset, bottom + kSide - inset)
			};
			std::vector<SegmentId> made;
			for (const int side : sides) {
				const SegmentCommitResult result = world.commitSegment(
					corners[static_cast<std::size_t>(side)], corners[static_cast<std::size_t>(side + 1) % 4], "Wood", "Standard", foundation.id, world.version()
				);
				EXPECT_TRUE(result.ok());
				world.setSegmentState(result.id, state);
				made.push_back(result.id);
			}
			return made;
		}

		struct Outline {
			std::size_t loops = 0;
			double		squareMm = 0.0; // the loops' signed areas summed: what the outline encloses
			bool		simple = true;
		};
		static Outline outlineOf(const WallGraphShape& shape) {
			Outline		   outline;
			geometry::Ring loop;
			for (const geometry::OutlineEdge& edge : shape.footprint) {
				loop.push_back(edge.from);
				if (edge.to == loop.front()) {
					++outline.loops;
					outline.squareMm += geometry::signedAreaDoubled(loop).toDouble() * 0.5;
					geometry::Ring forward = loop;
					if (geometry::signedAreaDoubled(forward).sign() < 0) {
						std::reverse(forward.begin(), forward.end());
					}
					outline.simple = outline.simple && geometry::isSimple(forward).pass;
					loop.clear();
				}
			}
			EXPECT_TRUE(loop.empty()) << "an open loop";
			return outline;
		}

		double degrees = 0.0;
	};

	// Two foundations side by side, each walled on the three sides away from the seam: the two walls on the south and
	// the two on the north end 204 mm apart across it. One shape whose outline is a room's, an outer loop and an
	// inner, enclosing the ring of wall whole. Without the closures' ground it is two shapes of one loop each.
	TEST_F(WallSeamShapeTest, WallsEndToEndAcrossASeamAreOneOutline) {
		for (const double turned : {0.0, 28.7}) {
			SCOPED_TRACE(turned);
			degrees = turned;
			world = ConstructionWorld();
			walled(0.0, 0.0, {3, 0, 2});
			walled(kSide, 0.0, {0, 1, 2});
			const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
			ASSERT_EQ(shapes.size(), 1U);
			EXPECT_EQ(shapes.front().fills.size(), 2U);
			EXPECT_EQ(shapes.front().seamEnds.size(), 4U);
			const Outline outline = outlineOf(shapes.front());
			EXPECT_EQ(outline.loops, 2U);
			EXPECT_TRUE(outline.simple);
			EXPECT_NEAR(outline.squareMm, 7996.0 * 3996.0 - 7596.0 * 3596.0, 30000.0);
			EXPECT_EQ(wallRegions(shapes.front(), stepsOf(shapes.front())).size(), 1U) << "built walls a fill joins are one region";
		}
	}

	// The left foundation walled all round, the right on its three other sides: the right's south and north walls end
	// 104 mm short of the left's east wall. One shape, an outer loop and the two rooms' inner ones.
	TEST_F(WallSeamShapeTest, WallsEndingAgainstAWallAcrossASeamAreOneOutline) {
		for (const double turned : {0.0, 28.7}) {
			SCOPED_TRACE(turned);
			degrees = turned;
			world = ConstructionWorld();
			walled(0.0, 0.0, {0, 1, 2, 3});
			walled(kSide, 0.0, {0, 1, 2});
			const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
			ASSERT_EQ(shapes.size(), 1U);
			EXPECT_EQ(shapes.front().fills.size(), 2U);
			EXPECT_EQ(shapes.front().seamEnds.size(), 2U);
			const Outline outline = outlineOf(shapes.front());
			EXPECT_EQ(outline.loops, 3U);
			EXPECT_TRUE(outline.simple);
			EXPECT_NEAR(outline.squareMm, 7996.0 * 3996.0 - 3596.0 * 3596.0 - 3800.0 * 3596.0, 30000.0);
		}
	}

	// Both walled all round: their walls on the seam stand back to back, 4 mm apart. One shape with one outer loop
	// round both, where there were two.
	TEST_F(WallSeamShapeTest, WallsBackToBackAcrossASeamAreOneOutline) {
		for (const double turned : {0.0, 28.7}) {
			SCOPED_TRACE(turned);
			degrees = turned;
			world = ConstructionWorld();
			walled(0.0, 0.0, {0, 1, 2, 3});
			walled(kSide, 0.0, {0, 1, 2, 3});
			const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
			ASSERT_EQ(shapes.size(), 1U);
			EXPECT_FALSE(shapes.front().fills.empty());
			EXPECT_TRUE(shapes.front().seamEnds.empty());
			const Outline outline = outlineOf(shapes.front());
			EXPECT_EQ(outline.loops, 3U);
			EXPECT_TRUE(outline.simple);
			EXPECT_NEAR(outline.squareMm, 7996.0 * 3996.0 - 2.0 * 3596.0 * 3596.0, 30000.0);
		}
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
			const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
			ASSERT_EQ(shapes.size(), 1U);
			EXPECT_FALSE(shapes.front().fills.empty());
			const Outline outline = outlineOf(shapes.front());
			EXPECT_EQ(outline.loops, 3U);
			EXPECT_TRUE(outline.simple);
			EXPECT_GT(outline.squareMm, 2.0 * (3996.0 * 3996.0 - 3596.0 * 3596.0) + 8000.0) << "the ground between the corners is wall";
		}
	}

	// A seam at every angle: the three shapes of closure along a shared edge give one simple outline with the loops
	// its rooms have. A blueprint wall is joined as a built one is, and is its own region.
	TEST_F(WallSeamShapeTest, ASeamAtAnyAngleIsOneSimpleOutline) {
		std::size_t notOne = 0;
		std::size_t wrongLoops = 0;
		std::size_t notSimple = 0;
		for (int step = 0; step < 96; ++step) {
			degrees = 3.75 * step + 0.05;
			// End to end, an end against a wall's side, and back to back: whether each foundation has its wall on the seam.
			for (const auto& [leftClosed, rightClosed, loops] :
				 {std::tuple{false, false, std::size_t{2}}, std::tuple{true, false, std::size_t{3}}, std::tuple{true, true, std::size_t{3}}}) {
				world = ConstructionWorld();
				if (leftClosed) {
					walled(0.0, 0.0, {0, 1, 2, 3});
				} else {
					walled(0.0, 0.0, {3, 0, 2});
				}
				if (rightClosed) {
					walled(kSide, 0.0, {0, 1, 2, 3});
				} else {
					walled(kSide, 0.0, {0, 1, 2});
				}
				const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
				if (shapes.size() != 1) {
					++notOne;
					continue;
				}
				const Outline outline = outlineOf(shapes.front());
				wrongLoops += outline.loops == loops ? 0 : 1;
				notSimple += outline.simple ? 0 : 1;
			}
		}
		EXPECT_EQ(notOne, 0U);
		EXPECT_EQ(wrongLoops, 0U);
		EXPECT_EQ(notSimple, 0U);

		degrees = 28.7;
		world = ConstructionWorld();
		walled(0.0, 0.0, {3, 0, 2});
		const std::vector<SegmentId>	  planned = walled(kSide, 0.0, {0, 1, 2}, FoundationState::Blueprint);
		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
		ASSERT_EQ(shapes.size(), 1U);
		EXPECT_EQ(shapes.front().fills.size(), 2U);
		EXPECT_EQ(wallRegions(shapes.front(), stepsOf(shapes.front())).size(), 2U);
		const std::uint64_t before = shapes.front().shapeHash;
		world.setSegmentState(planned.front(), FoundationState::Built);
		EXPECT_NE(wallGraphShapes(world, kTaperFraction).front().shapeHash, before);
	}

	TEST_F(WallShapeTest, RejectedGraphHashFollowsItsWalls) {
		// Worlds holding the same rejected graph but for one wall's end: its centrelines come from it, so the shape differs.
		const auto hashOf = [](Vec2i64 legEnd, const std::string& thickness) {
			ConstructionWorld other;
			for (const auto& [from, to] : {std::pair{Vec2i64{10000, 0}, Vec2i64{11000, 0}}, std::pair{Vec2i64{11000, 0}, legEnd}}) {
				const SegmentCommitResult result = other.commitSegment(from, to, "Wood", thickness, kInvalidFoundation, other.version());
				EXPECT_TRUE(result.ok());
			}
			const std::vector<WallGraphShape> shapes = wallGraphShapes(other, kTaperFraction);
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

		const std::vector<WallGraphShape> shapes = wallGraphShapes(world, kTaperFraction);
		ASSERT_EQ(shapes.size(), 2U);
		for (const WallGraphShape& shape : shapes) {
			const bool holdsFine = shape.segments.front() == fine;
			EXPECT_EQ(shape.accepted(), holdsFine);
			EXPECT_EQ(shape.footprint.empty(), !holdsFine);
		}
	}

} // namespace
