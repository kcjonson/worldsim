#include "RingBoolean.h"
#include "../arrangement/Arrangement.h"
#include "../core/Vec2i64.h"
#include "../offset/WallOffset.h"
#include "../polygon/Polygon.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <set>
#include <utility>
#include <vector>
#include <gtest/gtest.h>

using namespace geometry;

namespace {

	// Coordinates are in millimeters; 1000 mm = 1 m keeps the golden math in whole
	// meters. Rings are CCW with the closing edge implicit.

	Ring square(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
		return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
	}

	std::int64_t area2(const Ring& r) {
		return static_cast<std::int64_t>(signedAreaDoubled(r).toDouble());
	}

	// Rotate a ring so it starts at its lexicographically smallest vertex, for
	// order-independent golden comparison. Assumes CCW input (preserves winding).
	Ring canonical(Ring r) {
		if (r.empty()) {
			return r;
		}
		std::size_t minIdx = 0;
		for (std::size_t i = 1; i < r.size(); ++i) {
			if (r[i] < r[minIdx]) {
				minIdx = i;
			}
		}
		std::rotate(r.begin(), r.begin() + static_cast<std::ptrdiff_t>(minIdx), r.end());
		return r;
	}

	bool sameRing(const Ring& got, const Ring& want) {
		return canonical(got) == canonical(want);
	}

} // namespace

// ---------------------------------------------------------------------------
// Union: shared-edge cases first (the normal Add case, the riskiest code).
// ---------------------------------------------------------------------------

TEST(UnionRegions, FullSharedEdgeMergesToRectangleCollinearMidpointsDropped) {
	const Ring a = square(0, 0, 1000, 1000);
	const Ring b = square(1000, 0, 2000, 1000);

	const BooleanResult r = unionRegions(a, b);
	ASSERT_EQ(r.status, BooleanStatus::Ok);

	// The shared edge is gone and the collinear midpoints at (1000,0)/(1000,1000)
	// are removed by simplification: a clean 4-vertex 2x1 rectangle.
	EXPECT_EQ(r.region.outer.size(), 4u);
	EXPECT_TRUE(sameRing(r.region.outer, square(0, 0, 2000, 1000)));
	EXPECT_EQ(area2(r.region.outer), 4'000'000);
	EXPECT_TRUE(isSimple(r.region.outer).pass);
}

TEST(UnionRegions, PartialSharedEdgeGivesEightVertexStaircase) {
	const Ring a = square(0, 0, 1000, 1000);
	const Ring b = square(1000, 500, 2000, 1500); // shares x=1000, y in [500,1000]

	const BooleanResult r = unionRegions(a, b);
	ASSERT_EQ(r.status, BooleanStatus::Ok);

	const Ring expected = {
		{0, 0}, {1000, 0}, {1000, 500}, {2000, 500}, {2000, 1500}, {1000, 1500}, {1000, 1000}, {0, 1000},
	};
	EXPECT_EQ(r.region.outer.size(), 8u);
	EXPECT_TRUE(sameRing(r.region.outer, expected));
	EXPECT_EQ(area2(r.region.outer), 4'000'000); // two disjoint-area squares
	EXPECT_TRUE(isSimple(r.region.outer).pass);
}

TEST(UnionRegions, SharedVertexOnlyIsPinchRejection) {
	const Ring a = square(0, 0, 1000, 1000);
	const Ring b = square(1000, 1000, 2000, 2000); // touch only at corner (1000,1000)

	const BooleanResult r = unionRegions(a, b);
	EXPECT_EQ(r.status, BooleanStatus::PinchVertex);
}

TEST(UnionRegions, ProperOverlapGivesLShapeWithExpectedArea) {
	const Ring a = square(0, 0, 1000, 1000);
	const Ring b = square(500, 500, 1500, 1500);

	const BooleanResult r = unionRegions(a, b);
	ASSERT_EQ(r.status, BooleanStatus::Ok);

	// 1,000,000 + 1,000,000 - 250,000 overlap = 1,750,000 -> doubled 3,500,000.
	EXPECT_EQ(area2(r.region.outer), 3'500'000);
	EXPECT_EQ(r.region.outer.size(), 8u); // L-shape
	EXPECT_TRUE(isSimple(r.region.outer).pass);
}

TEST(UnionRegions, IdenticalRingsReturnThatRing) {
	const Ring a = square(0, 0, 1000, 1000);

	const BooleanResult r = unionRegions(a, a);
	ASSERT_EQ(r.status, BooleanStatus::Ok);
	EXPECT_TRUE(sameRing(r.region.outer, a));
	EXPECT_EQ(area2(r.region.outer), 2'000'000);
}

TEST(UnionRegions, BInsideAReturnsA) {
	const Ring a = square(0, 0, 2000, 2000);
	const Ring b = square(500, 500, 1500, 1500);

	const BooleanResult r = unionRegions(a, b);
	ASSERT_EQ(r.status, BooleanStatus::Ok);
	EXPECT_TRUE(sameRing(r.region.outer, a));
	EXPECT_EQ(area2(r.region.outer), 8'000'000);
}

TEST(UnionRegions, DisjointRejected) {
	const Ring a = square(0, 0, 1000, 1000);
	const Ring b = square(2000, 2000, 3000, 3000);

	const BooleanResult r = unionRegions(a, b);
	EXPECT_EQ(r.status, BooleanStatus::Disjoint);
}

TEST(UnionRegions, ConcaveUPlusBarClosingItLeavesAHole) {
	// A U-shape opening upward, plus a bar across the top forming an enclosed
	// void. The void is the hole.
	const Ring u = {
		{0, 0}, {3000, 0}, {3000, 3000}, {2000, 3000}, {2000, 1000}, {1000, 1000}, {1000, 3000}, {0, 3000},
	};
	const Ring bar = square(0, 3000, 3000, 4000); // caps the opening at the top

	const BooleanResult r = unionRegions(u, bar);
	ASSERT_EQ(r.status, BooleanStatus::Ok);
	EXPECT_TRUE(sameRing(r.region.outer, square(0, 0, 3000, 4000)));
	ASSERT_EQ(r.region.holes.size(), 1U);
	EXPECT_EQ(canonical(r.region.holes[0]), (Ring{{1000, 1000}, {1000, 3000}, {2000, 3000}, {2000, 1000}}));
}

namespace {

	// 9 by 9 m round a 3 by 3 m courtyard.
	const RegionPolygon kCourtyard{square(0, 0, 9000, 9000), {{{3000, 3000}, {3000, 6000}, {6000, 6000}, {6000, 3000}}}};

} // namespace

TEST(UnionRegions, AFloorFillingACourtyardWholeLeavesNoHole) {
	const BooleanResult r = unionRegions(kCourtyard, square(3000, 3000, 6000, 6000));
	ASSERT_EQ(r.status, BooleanStatus::Ok);
	EXPECT_TRUE(sameRing(r.region.outer, kCourtyard.outer));
	EXPECT_TRUE(r.region.holes.empty());
}

TEST(UnionRegions, AFloorFillingACourtyardInPartLeavesASmallerHole) {
	const BooleanResult r = unionRegions(square(3000, 3000, 4000, 6000), kCourtyard);
	ASSERT_EQ(r.status, BooleanStatus::Ok);
	EXPECT_TRUE(sameRing(r.region.outer, kCourtyard.outer));
	ASSERT_EQ(r.region.holes.size(), 1U);
	EXPECT_EQ(canonical(r.region.holes[0]), (Ring{{4000, 3000}, {4000, 6000}, {6000, 6000}, {6000, 3000}}));
}

TEST(UnionRegions, AFloorAcrossACourtyardMakesTwoHoles) {
	const BooleanResult r = unionRegions(kCourtyard, square(4000, 3000, 5000, 6000));
	ASSERT_EQ(r.status, BooleanStatus::Ok);
	EXPECT_EQ(r.region.holes.size(), 2U);
}

TEST(UnionRegions, AFloorBesideAFloorWithAHoleKeepsTheHole) {
	const BooleanResult r = unionRegions(kCourtyard, square(9000, 0, 12000, 9000));
	ASSERT_EQ(r.status, BooleanStatus::Ok);
	EXPECT_TRUE(sameRing(r.region.outer, square(0, 0, 12000, 9000)));
	ASSERT_EQ(r.region.holes.size(), 1U);
	EXPECT_TRUE(sameRing(r.region.holes[0], kCourtyard.holes[0]));
}

TEST(UnionRegions, AFloorStandingClearInACourtyardIsDisjoint) {
	EXPECT_EQ(unionRegions(kCourtyard, square(4000, 4000, 5000, 5000)).status, BooleanStatus::Disjoint);
}

TEST(UnionRegions, AHoleMeetingTheOuterRingAtACornerIsAPinch) {
	// The U's slot and the open ground outside meet at (2000, 3000) alone.
	const Ring u = {{0, 0}, {3000, 0}, {3000, 3000}, {2000, 3000}, {2000, 1000}, {1000, 1000}, {1000, 3000}, {0, 3000}};
	EXPECT_EQ(unionRegions(u, square(0, 3000, 2000, 4000)).status, BooleanStatus::PinchVertex);
}

TEST(UnionRegions, NearCollinearCrossingSliverCollapsesButStaysSimple) {
	// B is a thin slab overlapping A's top edge; its bottom edge runs at a very
	// shallow angle (30 mm rise over 60,000 mm) just inside A, so the two side
	// edges cross A's top edge and the bottom-edge crossings round to the grid.
	// Simplification must drop the rounded slivers and leave a simple ring with
	// area matching the true union (A plus the 60,000 x 1,000 bump above it).
	const Ring a = square(0, 0, 100000, 100000);
	const Ring b = {{20000, 99000}, {80000, 99030}, {80000, 101000}, {20000, 101000}};

	const BooleanResult r = unionRegions(a, b);
	ASSERT_EQ(r.status, BooleanStatus::Ok);
	EXPECT_TRUE(isSimple(r.region.outer).pass);

	// True union: 100000^2 + 60000 x 1000 bump = 10,060,000,000. Allow a small
	// rounding band for the collapsed near-collinear sliver.
	const std::int64_t got	= area2(r.region.outer) / 2;
	const std::int64_t want = 10'060'000'000;
	EXPECT_LT(std::llabs(got - want), 100'000);
}

TEST(UnionRegions, InvalidInputRejected) {
	const Ring degenerate = {{0, 0}, {1000, 0}};	  // fewer than 3 vertices
	const Ring a		  = square(0, 0, 1000, 1000);
	EXPECT_EQ(unionRegions(degenerate, a).status, BooleanStatus::InvalidInput);

	const Ring selfIntersecting = {{0, 0}, {1000, 1000}, {1000, 0}, {0, 1000}}; // bowtie
	EXPECT_EQ(unionRegions(selfIntersecting, a).status, BooleanStatus::InvalidInput);
}

// ---------------------------------------------------------------------------
// ringsInteriorOverlap.
// ---------------------------------------------------------------------------

TEST(RingsInteriorOverlap, OverlappingTrue) {
	EXPECT_TRUE(ringsInteriorOverlap(square(0, 0, 1000, 1000), square(500, 500, 1500, 1500)));
}

TEST(RingsInteriorOverlap, EdgeAdjacentFalse) {
	EXPECT_FALSE(ringsInteriorOverlap(square(0, 0, 1000, 1000), square(1000, 0, 2000, 1000)));
}

TEST(RingsInteriorOverlap, VertexAdjacentFalse) {
	EXPECT_FALSE(ringsInteriorOverlap(square(0, 0, 1000, 1000), square(1000, 1000, 2000, 2000)));
}

TEST(RingsInteriorOverlap, ContainmentTrue) {
	EXPECT_TRUE(ringsInteriorOverlap(square(0, 0, 2000, 2000), square(500, 500, 1500, 1500)));
}

TEST(RingsInteriorOverlap, DisjointFalse) {
	EXPECT_FALSE(ringsInteriorOverlap(square(0, 0, 1000, 1000), square(2000, 2000, 3000, 3000)));
}

TEST(RingsInteriorOverlap, PartialSharedEdgeNoInteriorFalse) {
	// Squares sharing only part of an edge: still no shared interior.
	EXPECT_FALSE(ringsInteriorOverlap(square(0, 0, 1000, 1000), square(1000, 500, 2000, 1500)));
}

// ---------------------------------------------------------------------------
// Property checks: area conservation and simplicity over assorted inputs.
// ---------------------------------------------------------------------------

TEST(BooleanProperties, UnionAreaEqualsSumMinusIntersectionAxisAligned) {
	const Ring a = square(0, 0, 1000, 1000);
	const Ring b = square(400, 400, 1400, 1400);

	const BooleanResult u = unionRegions(a, b);
	ASSERT_EQ(u.status, BooleanStatus::Ok);
	// Overlap is 600x600 = 360,000. Union = 2,000,000 - 360,000 = 1,640,000.
	EXPECT_EQ(area2(u.region.outer), 3'280'000);
	EXPECT_TRUE(isSimple(u.region.outer).pass);
}

// ---------------------------------------------------------------------------
// Adversarial cases: bridge shapes, two-stretch shared edges, status reachability.
// ---------------------------------------------------------------------------

TEST(UnionRegions, BridgeAcrossSlotEnclosesAHole) {
	// A is a U with tall prongs (slot interior x in [20,40], y in [20,60]). B is a
	// bar spanning the slot at y in [40,50], sharing a vertical edge stretch on each
	// prong's inner wall (x=20 and x=40, two disjoint shared stretches). The union
	// caps the slot, enclosing the region below the bar as a void.
	Ring a = {{0, 0}, {60, 0}, {60, 60}, {40, 60}, {40, 20}, {20, 20}, {20, 60}, {0, 60}};
	Ring b = {{20, 40}, {40, 40}, {40, 50}, {20, 50}};
	const BooleanResult r = unionRegions(a, b);
	ASSERT_TRUE(r.ok()) << "status=" << static_cast<int>(r.status);
	EXPECT_EQ(r.region.outer.size(), 8U);
	ASSERT_EQ(r.region.holes.size(), 1U);
	EXPECT_EQ(canonical(r.region.holes[0]), (Ring{{20, 20}, {20, 40}, {40, 40}, {40, 20}}));
}

TEST(UnionRegions, TwoDisjointEdgeStretchesNoHoleMerges) {
	// Control: B fills the entire slot mouth (x in [20,40], y in [20,60]), sharing
	// the same two vertical stretches but enclosing nothing. The union is a solid
	// rectangle 60x60 and must succeed.
	Ring a = {{0, 0}, {60, 0}, {60, 60}, {40, 60}, {40, 20}, {20, 20}, {20, 60}, {0, 60}};
	Ring b = square(20, 20, 40, 60);
	const BooleanResult r = unionRegions(a, b);
	ASSERT_TRUE(r.ok()) << "status=" << static_cast<int>(r.status);
	EXPECT_EQ(area2(r.region.outer), 60 * 60 * 2);
}

TEST(RingsInteriorOverlap, AHoleIsNotInterior) {
	EXPECT_FALSE(ringsInteriorOverlap(kCourtyard, square(4000, 4000, 5000, 5000))) << "clear in the hole";
	EXPECT_FALSE(ringsInteriorOverlap(square(3000, 3000, 6000, 6000), kCourtyard)) << "filling the hole";
	EXPECT_TRUE(ringsInteriorOverlap(kCourtyard, square(2000, 4000, 4000, 5000))) << "over the hole's edge";
	EXPECT_TRUE(ringsInteriorOverlap(kCourtyard, square(-1000, -1000, 10000, 10000))) << "round it all, the hole in it";
	EXPECT_TRUE(ringsInteriorOverlap(square(2000, 2000, 7000, 7000), kCourtyard)) << "round the hole";
	EXPECT_TRUE(ringsInteriorOverlap(kCourtyard, square(1000, 1000, 2000, 2000))) << "in the solid part";
}

TEST(RingsInteriorOverlap, RingEntersThroughSharedEdge) {
	// B shares a stretch of a's edge but pokes its interior across into a: the
	// interiors DO overlap, so this must be true (it is not the legal edge-adjacent
	// case). B straddles a's right edge x=100.
	Ring a = square(0, 0, 100, 100);
	Ring b = {{80, 20}, {120, 20}, {120, 60}, {80, 60}};
	EXPECT_TRUE(ringsInteriorOverlap(a, b));
}

// Two 4 m squares turned alike with their edges in line, their corners on whole millimetres: one moved along the other by
// less than its side overlaps it and joins it, and one moved by its whole side only touches it.
TEST(RingsInteriorOverlap, TurnedSquaresInLineOverlapOnlyWhereTheyShareGround) {
	constexpr double					   kSide = 4000.0;
	std::mt19937						   generator(1703);
	std::uniform_real_distribution<double> turn(0.0, 6.283185307179586);
	std::uniform_real_distribution<double> place(-50000.0, 50000.0);
	for (int trial = 0; trial < 20000; ++trial) {
		const double angle = turn(generator);
		const double fromX = place(generator);
		const double fromY = place(generator);
		const auto	 movedBy = [&](double along) {
			 Ring ring;
			 for (const auto& [x, y] : {std::pair{along, 0.0}, {along + kSide, 0.0}, {along + kSide, kSide}, {along, kSide}}) {
				 ring.push_back(
					 {std::llround(fromX + x * std::cos(angle) - y * std::sin(angle)), std::llround(fromY + x * std::sin(angle) + y * std::cos(angle))}
				 );
			 }
			 return ring;
		};
		const Ring first = movedBy(0.0);
		for (const double overlap : {1000.0, 10.0}) {
			const Ring second = movedBy(kSide - overlap);
			ASSERT_TRUE(ringsInteriorOverlap(first, second)) << trial << ": " << overlap << " mm at " << angle;
			ASSERT_TRUE(ringsInteriorOverlap(second, first)) << trial << ": " << overlap << " mm at " << angle;
			ASSERT_TRUE(unionRegions(first, second).ok()) << trial << ": " << overlap << " mm at " << angle;
		}
		ASSERT_FALSE(ringsInteriorOverlap(first, movedBy(kSide))) << trial << ": touching at " << angle;
	}
}

TEST(RingsInteriorOverlap, SharedEdgeStretchOnlyNoInterior) {
	// B sits entirely outside a, flush against a's right edge along a sub-stretch.
	// Edge contact only: no interior overlap.
	Ring a = square(0, 0, 100, 100);
	Ring b = {{100, 20}, {160, 20}, {160, 60}, {100, 60}};
	EXPECT_FALSE(ringsInteriorOverlap(a, b));
}

namespace {

	std::int64_t regionArea2(const std::vector<RegionPolygon>& region) {
		std::int64_t total = 0;
		for (const RegionPolygon& polygon : region) {
			total += area2(polygon.outer);
			for (const Ring& hole : polygon.holes) {
				total += area2(hole);
			}
		}
		return total;
	}

} // namespace

TEST(UnionOfFills, OverlappingSquaresMergeIntoOneOutline) {
	const auto region = unionOfFills({{square(0, 0, 100, 100), square(50, 50, 150, 150)}});
	ASSERT_EQ(region.size(), 1U);
	EXPECT_TRUE(region[0].holes.empty());
	EXPECT_EQ(region[0].outer.size(), 8U);
	EXPECT_EQ(regionArea2(region), (2 * 100 * 100 - 50 * 50) * 2);
}

TEST(UnionOfFills, AnLKeepsItsNotch) {
	const auto region = unionOfFills({{square(0, 0, 300, 100), square(0, 100, 100, 300)}});
	ASSERT_EQ(region.size(), 1U);
	EXPECT_EQ(canonical(region[0].outer), (Ring{{0, 0}, {300, 0}, {300, 100}, {100, 100}, {100, 300}, {0, 300}}));
}

TEST(UnionOfFills, EnclosedGroundIsAHole) {
	// Four bars round a 100 x 100 gap.
	const auto region =
		unionOfFills({{square(0, 0, 300, 100), square(0, 200, 300, 300), square(0, 100, 100, 200), square(200, 100, 300, 200)}});
	ASSERT_EQ(region.size(), 1U);
	ASSERT_EQ(region[0].holes.size(), 1U);
	EXPECT_EQ(area2(region[0].holes[0]), -100 * 100 * 2);
	EXPECT_EQ(regionArea2(region), (300 * 300 - 100 * 100) * 2);
}

TEST(UnionOfFills, ApartRingsStayApart) {
	const auto region = unionOfFills({{square(0, 0, 100, 100)}, {square(200, 0, 300, 100)}});
	EXPECT_EQ(region.size(), 2U);
}

TEST(UnionOfFills, CornerTouchSplitsIntoTwoSimpleRings) {
	const auto region = unionOfFills({{square(0, 0, 100, 100), square(100, 100, 200, 200)}});
	ASSERT_EQ(region.size(), 2U);
	for (const RegionPolygon& polygon : region) {
		EXPECT_EQ(polygon.outer.size(), 4U);
		EXPECT_TRUE(isSimple(polygon.outer).pass);
	}
}

TEST(UnionOfFills, ARingWoundAgainstItsGroupCutsAHoleButNotAnotherGroups) {
	Ring inner = square(25, 25, 75, 75);
	std::reverse(inner.begin(), inner.end());
	const auto holed = unionOfFills({{square(0, 0, 100, 100), inner}});
	ASSERT_EQ(holed.size(), 1U);
	EXPECT_EQ(holed[0].holes.size(), 1U);
	// The same reversed ring as its own group is filled (nonzero), so it fills the first group's hole.
	const auto filled = unionOfFills({{square(0, 0, 100, 100), inner}, {inner}});
	ASSERT_EQ(filled.size(), 1U);
	EXPECT_TRUE(filled[0].holes.empty());
}

TEST(UnionOfFills, AnIslandInAHoleIsItsOwnPolygon) {
	const auto region = unionOfFills(
		{{square(0, 0, 500, 100), square(0, 400, 500, 500), square(0, 100, 100, 400), square(400, 100, 500, 400)}, {square(200, 200, 300, 300)}}
	);
	ASSERT_EQ(region.size(), 2U);
	const std::size_t frame = region[0].holes.empty() ? 1 : 0;
	EXPECT_EQ(region[frame].holes.size(), 1U);
	EXPECT_TRUE(region[1 - frame].holes.empty());
	EXPECT_EQ(area2(region[1 - frame].outer), 100 * 100 * 2);
}

TEST(RegionOfFills, KeepsWhatEveryWithinFillsLessWhatAnyWithoutFills) {
	// Two overlapping squares within, a bar through the overlap without: the overlap less the bar is two pieces.
	const auto region = regionOfFills({{square(0, 0, 300, 300)}, {square(100, 0, 400, 300)}}, {{square(0, 100, 400, 200)}});
	ASSERT_EQ(region.size(), 2U);
	for (const RegionPolygon& polygon : region) {
		EXPECT_EQ(area2(polygon.outer), 200 * 100 * 2);
	}
	// Overlapping cuts in one group, and a cut covering everything, leave nothing.
	EXPECT_TRUE(regionOfFills({{square(0, 0, 100, 100)}}, {{square(-10, -10, 60, 110), square(40, -10, 110, 110)}}).empty());
	EXPECT_TRUE(regionOfFills({}, {{square(0, 0, 100, 100)}}).empty());
}

TEST(UnionOfFills, SameInputSameRingsInTheSameOrder) {
	// Crossing skewed rings in two groups, with separate pieces and a hole, so the face flood and the pinch split
	// both have work to do.
	const std::vector<std::vector<Ring>> groups{
		{{{0, 0}, {700, 130}, {610, 520}, {40, 410}}, {{300, -90}, {980, 260}, {520, 690}}, square(1500, 0, 1600, 100)},
		{square(0, 800, 300, 900), square(0, 900, 100, 1200), square(200, 900, 300, 1200), square(0, 1200, 300, 1300), square(300, 1300, 400, 1400)},
	};
	const auto first = unionOfFills(groups);
	const auto second = unionOfFills(groups);
	ASSERT_EQ(first.size(), second.size());
	ASSERT_GE(first.size(), 3U);
	for (std::size_t i = 0; i < first.size(); ++i) {
		EXPECT_EQ(first[i].outer, second[i].outer) << "piece " << i;
		EXPECT_EQ(first[i].holes, second[i].holes) << "piece " << i;
	}
}

namespace {

	// snapRounded by its definition, every edge against every other and every cell, for corners small enough that the
	// sums fit 64 bits.
	std::vector<std::vector<Ring>> snappedOneByOne(std::vector<std::vector<Ring>> groups) {
		const auto crossed = [](const Vec2i64& a, const Vec2i64& b) {
			return a.x * b.y - a.y * b.x;
		};
		const auto halfUp = [](std::int64_t numerator, std::int64_t denominator) {
			const std::int64_t twice = 2 * numerator + denominator;
			const std::int64_t whole = twice / (2 * denominator);
			return whole - (twice % (2 * denominator) < 0 ? 1 : 0);
		};
		std::vector<std::pair<Vec2i64, Vec2i64>> edges;
		std::set<Vec2i64>						  cells;
		for (const std::vector<Ring>& rings : groups) {
			for (const Ring& ring : rings) {
				for (std::size_t i = 0; i < ring.size(); ++i) {
					edges.emplace_back(ring[i], ring[(i + 1) % ring.size()]);
					cells.insert(ring[i]);
				}
			}
		}
		for (const auto& [from, to] : edges) {
			for (const auto& [otherFrom, otherTo] : edges) {
				const Vec2i64	   run = to - from;
				const Vec2i64	   otherRun = otherTo - otherFrom;
				const std::int64_t whole = crossed(run, otherRun);
				const std::int64_t sign = whole < 0 ? -1 : 1;
				const std::int64_t along = sign * crossed(otherFrom - from, otherRun);
				const std::int64_t alongOther = sign * crossed(otherFrom - from, run);
				if (along > 0 && along < sign * whole && alongOther > 0 && alongOther < sign * whole) {
					cells.insert(from + Vec2i64{halfUp(along * run.x, sign * whole), halfUp(along * run.y, sign * whole)});
				}
			}
		}
		// The square's low sides are in it and its high sides aren't, so of its corners a line may touch the low one alone.
		const auto passesThrough = [&](const Vec2i64& from, const Vec2i64& to, const Vec2i64& cell) {
			if (cell.x < std::min(from.x, to.x) || cell.x > std::max(from.x, to.x) || cell.y < std::min(from.y, to.y) ||
				cell.y > std::max(from.y, to.y)) {
				return false;
			}
			const auto side = [&](std::int64_t x, std::int64_t y) {
				return crossed(to - from, (cell - from) * 2 + Vec2i64{x, y});
			};
			const auto [least, most] = std::minmax({side(-1, -1), side(1, -1), side(1, 1), side(-1, 1)});
			return side(-1, -1) == 0 || (least < 0 && most > 0);
		};
		std::size_t edge = 0;
		for (std::vector<Ring>& rings : groups) {
			for (Ring& ring : rings) {
				Ring snapped;
				for (std::size_t i = 0; i < ring.size(); ++i, ++edge) {
					const auto& [from, to] = edges[edge];
					Ring passed;
					for (const Vec2i64& cell : cells) {
						if (cell != to && passesThrough(from, to, cell)) {
							passed.push_back(cell);
						}
					}
					std::sort(passed.begin(), passed.end(), [&from, run = to - from](const Vec2i64& left, const Vec2i64& right) {
						return dot(left - from, run) < dot(right - from, run);
					});
					snapped.insert(snapped.end(), passed.begin(), passed.end());
				}
				ring = std::move(snapped);
			}
		}
		return groups;
	}

} // namespace

TEST(SnapRounded, NearlyCoincidentEdgesCrossOnlyAtVertices) {
	// WOR-1544: a wall's band, the same band cut shorter, whose long edges are the same lines rounded elsewhere, and a
	// second wall from its start up to 3 degrees off. As they are, the arrangement of one such set (the walls to
	// (4482, -226) and (4395, -97)) rounded crossings for 2,459 passes. Snapped, it finds no vertex they don't have.
	std::mt19937 rng(1544);
	int			 sets = 0;
	int			 withCrossings = 0;
	for (int draw = 0; draw < 3000; ++draw) {
		const Vec2i64	   end{1500 + static_cast<std::int64_t>(rng() % 3500), static_cast<std::int64_t>(rng() % 3000) - 1500};
		const std::int64_t across = static_cast<std::int64_t>(rng() % 160) - 80;
		const Vec2i64	   other{end.x - 100, end.y + across};
		const std::int64_t half = rng() % 2 == 0 ? 75 : 100;
		Ring			   shorter;
		ASSERT_TRUE(trimmedBand({0, 0}, other, half, 0, 1 + static_cast<std::int64_t>(rng() % 900), shorter));
		const std::vector<std::vector<Ring>> groups{{band({0, 0}, end, 150)}, {band({0, 0}, other, half)}, {shorter}};
		const std::vector<std::vector<Ring>> snapped = snapRounded(groups);
		ASSERT_EQ(snapped, snappedOneByOne(groups)) << "draw " << draw;

		std::vector<InputSegment> segments;
		std::set<Vec2i64>		  corners;
		std::size_t				  added = 0;
		for (std::size_t group = 0; group < snapped.size(); ++group) {
			const Ring& before = groups[group].front();
			const Ring& after  = snapped[group].front();
			std::size_t edge   = 0; // the edge of `before` that `after` has reached
			for (std::size_t i = 0; i < after.size(); ++i) {
				segments.push_back({after[i], after[(i + 1) % after.size()], static_cast<std::int64_t>(segments.size())});
				corners.insert(after[i]);
				if (edge < before.size() && after[i] == before[edge]) {
					++edge;
					continue;
				}
				++added;
				ASSERT_LE(distanceToSegment(after[i], before[edge - 1], before[edge % before.size()]), 0.75);
			}
			ASSERT_EQ(edge, before.size()) << "every corner is still there, in order";
		}
		withCrossings += added > 0 ? 1 : 0;
		++sets;
		ASSERT_EQ(buildArrangement(segments).vertices.size(), corners.size()) << "walls to " << end.x << "," << end.y << " and " << other.x << "," << other.y;
	}
	EXPECT_GT(withCrossings, sets / 2);
}
