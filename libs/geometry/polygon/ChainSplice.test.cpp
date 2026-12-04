#include "ChainSplice.h"

#include "../boolean/RingBoolean.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

using geometry::ChainSide;
using geometry::ChainSpliceStatus;
using geometry::Int128;
using geometry::Ring;
using geometry::Vec2i64;

namespace {

	// A 10 m square, in mm.
	const Ring kSquare{{0, 0}, {10000, 0}, {10000, 10000}, {0, 10000}};

	// Twice a ring's area, unsigned, in mm^2.
	Int128 doubledArea(const Ring& ring) {
		const Int128 area = geometry::signedAreaDoubled(ring);
		return area.sign() < 0 ? -area : area;
	}

	Int128 doubled(std::int64_t areaSquareMillimeters) {
		return Int128::product(areaSquareMillimeters, 2);
	}

	bool holds(const Ring& ring, Vec2i64 point) {
		return std::find(ring.begin(), ring.end(), point) != ring.end();
	}

	geometry::ChainSplice splice(const Ring& ring, const std::vector<Vec2i64>& chain) {
		return geometry::spliceChain(ring, chain);
	}

} // namespace

TEST(ChainSplice, AnAdditionFromCornerToCornerGrowsTheOutline) {
	const auto result = splice(kSquare, {{0, 0}, {0, -4000}, {10000, -4000}, {10000, 0}});
	ASSERT_TRUE(result.ok());
	EXPECT_EQ(result.side, ChainSide::Outside);
	EXPECT_EQ(result.ring, kSquare) << "corners need no inserting";
	EXPECT_EQ(doubledArea(result.outline), doubled(140'000'000));
	EXPECT_EQ(doubledArea(result.piece), doubled(40'000'000));
	EXPECT_GT(geometry::signedAreaDoubled(result.outline).sign(), 0);
	EXPECT_GT(geometry::signedAreaDoubled(result.piece).sign(), 0);
}

TEST(ChainSplice, AnAdditionMidEdgeInsertsBothEndsIntoTheRing) {
	const auto result = splice(kSquare, {{3000, 0}, {3000, -2000}, {7000, -2000}, {7000, 0}});
	ASSERT_TRUE(result.ok());
	EXPECT_EQ(result.side, ChainSide::Outside);
	EXPECT_EQ(result.ring, (Ring{{0, 0}, {3000, 0}, {7000, 0}, {10000, 0}, {10000, 10000}, {0, 10000}}));
	EXPECT_EQ(doubledArea(result.outline), doubled(108'000'000));
	EXPECT_EQ(doubledArea(result.piece), doubled(8'000'000));
	EXPECT_EQ(result.piece.size(), 4U) << "the piece is the chain closed along the edge between its ends";
}

TEST(ChainSplice, BothEndsOnOneEdgeDrawnEitherWayGoInAlongTheEdge) {
	const auto result = splice(kSquare, {{7000, 0}, {7000, -2000}, {3000, -2000}, {3000, 0}});
	ASSERT_TRUE(result.ok());
	EXPECT_EQ(result.ring, (Ring{{0, 0}, {3000, 0}, {7000, 0}, {10000, 0}, {10000, 10000}, {0, 10000}}));
	EXPECT_EQ(doubledArea(result.outline), doubled(108'000'000));
	EXPECT_EQ(doubledArea(result.piece), doubled(8'000'000));
}

// A point on a slanted edge rounds off the line by a fraction of a millimetre. The splice puts that
// same point into the ring, so the piece and the ring share the stretch exactly and their union is
// the grown outline (the extension's merge).
TEST(ChainSplice, AnEndOnASlantedEdgeSharesItsStretchExactlyWithTheRing) {
	const Ring	  slanted{{0, 0}, {10000, 3000}, {10000, 10000}, {0, 10000}};
	const Vec2i64 offLine{1234, 370};
	ASSERT_NE(geometry::orientation(slanted[0], slanted[1], offLine), geometry::Orientation::Collinear);
	const auto result = splice(slanted, {offLine, {1234, -2000}, {6000, -2000}, {6000, 1800}});
	ASSERT_TRUE(result.ok());
	EXPECT_EQ(result.side, ChainSide::Outside);
	EXPECT_TRUE(holds(result.ring, offLine));
	EXPECT_TRUE(holds(result.piece, offLine));
	EXPECT_TRUE(holds(result.outline, offLine));

	const geometry::BooleanResult merged = geometry::unionRings(result.ring, result.piece);
	ASSERT_TRUE(merged.ok());
	EXPECT_NEAR(doubledArea(merged.ring).toDouble(), doubledArea(result.outline).toDouble(), 2.0 * 10000.0)
		<< "the merge simplifies collinear corners by a millimetre; the area holds";
}

TEST(ChainSplice, BothEndsOnOnePointAttachAtOnePoint) {
	EXPECT_EQ(splice(kSquare, {{5000, 0}, {4000, -2000}, {6000, -2000}, {5000, 0}}).status, ChainSpliceStatus::AttachesAtOnePoint);
	EXPECT_EQ(splice(kSquare, {{10000, 0}, {11000, -2000}, {9000, -2000}, {10001, 0}}).status, ChainSpliceStatus::AttachesAtOnePoint)
		<< "an end within the tolerance of a corner is the corner";
}

TEST(ChainSplice, AChainAlongTheOutlineBetweenTwoStretchesTouchesIt) {
	const auto result =
		splice(kSquare, {{2000, 0}, {2000, -2000}, {4000, -2000}, {4000, 0}, {6000, 0}, {6000, -2000}, {8000, -2000}, {8000, 0}});
	EXPECT_EQ(result.status, ChainSpliceStatus::TouchesOutline);
}

TEST(ChainSplice, AChainCrossingTheOutlineTouchesIt) {
	EXPECT_EQ(splice(kSquare, {{2000, 0}, {2000, -2000}, {5000, 3000}, {8000, 0}}).status, ChainSpliceStatus::TouchesOutline);
}

// Both points of the segment are outside, so only the crossings tell it passes through the square.
TEST(ChainSplice, ASegmentThroughTheOutlineBetweenTwoPointsOutsideTouchesIt) {
	EXPECT_EQ(
		splice(kSquare, {{2000, 0}, {2000, -2000}, {12000, 9000}, {12000, 5000}, {10000, 5000}}).status, ChainSpliceStatus::TouchesOutline
	);
}

TEST(ChainSplice, AChainAlongAnEdgeTouchesIt) {
	EXPECT_EQ(splice(kSquare, {{2000, 0}, {8000, 0}}).status, ChainSpliceStatus::TouchesOutline);
}

TEST(ChainSplice, EndsOffTheOutlineAreRefusedInOrder) {
	EXPECT_EQ(splice(kSquare, {{2000, -5}, {2000, -2000}, {8000, 0}}).status, ChainSpliceStatus::StartOffOutline);
	EXPECT_EQ(splice(kSquare, {{2000, 0}, {2000, -2000}, {8000, -5}}).status, ChainSpliceStatus::EndOffOutline);
	EXPECT_EQ(splice(kSquare, {{2000, 0}}).status, ChainSpliceStatus::TouchesOutline) << "one point is no chain";
}

// Round the whole square, back to the edge it left: the grown outline is the square and the band
// round it, and the slot between the chain's two ends stays outside. No wrap is refused here; the
// slot's sides meet the foundation's edge clearance where the slot is narrow.
TEST(ChainSplice, AWrapAroundGrowsTheOutlineByTheBandAndLeavesTheSlotOutside) {
	const auto result = splice(
		kSquare, {{3000, 0}, {3000, -3000}, {-3000, -3000}, {-3000, 13000}, {13000, 13000}, {13000, -3000}, {7000, -3000}, {7000, 0}}
	);
	ASSERT_TRUE(result.ok());
	EXPECT_EQ(result.side, ChainSide::Outside);
	EXPECT_EQ(doubledArea(result.outline), doubled(256'000'000 - 12'000'000));
	EXPECT_EQ(doubledArea(result.piece), doubled(244'000'000 - 100'000'000));
	EXPECT_FALSE(holds(result.outline, Vec2i64{0, 0})) << "the square's corners are inside the grown outline";
	EXPECT_EQ(geometry::pointInPolygon({5000, -1000}, result.outline), geometry::PointInPolygon::Outside);
}

TEST(ChainSplice, ACutKeepsTheLargerPart) {
	const auto result = splice(kSquare, {{3000, 0}, {3000, 2000}, {7000, 2000}, {7000, 0}});
	ASSERT_TRUE(result.ok());
	EXPECT_EQ(result.side, ChainSide::Inside);
	EXPECT_EQ(doubledArea(result.outline), doubled(92'000'000));
	EXPECT_EQ(doubledArea(result.piece), doubled(8'000'000));
}

TEST(ChainSplice, TheSmallerPartIsAlwaysTheCut) {
	const auto result = splice(kSquare, {{1000, 0}, {1000, 9000}, {9000, 9000}, {9000, 0}});
	ASSERT_TRUE(result.ok());
	EXPECT_EQ(result.side, ChainSide::Inside);
	EXPECT_EQ(doubledArea(result.outline), doubled(72'000'000)) << "the drawn notch is the larger part, so it stays";
	EXPECT_EQ(doubledArea(result.piece), doubled(28'000'000));
	EXPECT_TRUE(holds(result.piece, Vec2i64{0, 10000}));
}

TEST(ChainSplice, AStraightCutAcrossACornerTakesTheCorner) {
	const auto result = splice(kSquare, {{8000, 0}, {10000, 2000}});
	ASSERT_TRUE(result.ok());
	EXPECT_EQ(result.side, ChainSide::Inside);
	EXPECT_EQ(doubledArea(result.piece), doubled(2'000'000));
	EXPECT_TRUE(holds(result.piece, Vec2i64{10000, 0}));
}

TEST(ChainSplice, AnEqualHalvesTieKeepsTheHalfWithTheLeastCornerWhicheverWayItIsDrawn) {
	for (const std::vector<Vec2i64>& chain :
		 {std::vector<Vec2i64>{{5000, 0}, {5000, 10000}}, std::vector<Vec2i64>{{5000, 10000}, {5000, 0}}}) {
		const auto result = splice(kSquare, chain);
		ASSERT_TRUE(result.ok());
		EXPECT_EQ(doubledArea(result.outline), doubled(50'000'000));
		EXPECT_TRUE(holds(result.outline, Vec2i64{0, 0}));
		EXPECT_TRUE(holds(result.piece, Vec2i64{10000, 0}));
	}
}

TEST(ChainSplice, AClockwiseRingSplicesAsItsCounterClockwiseSelf) {
	Ring clockwise = kSquare;
	std::reverse(clockwise.begin(), clockwise.end());
	const auto result = splice(clockwise, {{3000, 0}, {3000, -2000}, {7000, -2000}, {7000, 0}});
	ASSERT_TRUE(result.ok());
	EXPECT_EQ(doubledArea(result.outline), doubled(108'000'000));
	EXPECT_GT(geometry::signedAreaDoubled(result.ring).sign(), 0);
}

TEST(ChainSplice, AChainBeingDrawnStaysOffTheOutlineAfterItsStart) {
	const auto outside = geometry::followChain(kSquare, std::vector<Vec2i64>{{3000, 0}, {3000, -2000}, {7000, -2000}});
	ASSERT_TRUE(outside.ok());
	EXPECT_EQ(outside.side, ChainSide::Outside);

	const auto inside = geometry::followChain(kSquare, std::vector<Vec2i64>{{3000, 0}, {3000, 2000}});
	ASSERT_TRUE(inside.ok());
	EXPECT_EQ(inside.side, ChainSide::Inside);

	EXPECT_TRUE(geometry::followChain(kSquare, std::vector<Vec2i64>{{3000, 0}}).ok());
	EXPECT_EQ(geometry::followChain(kSquare, std::vector<Vec2i64>{{3000, 50}}).status, ChainSpliceStatus::StartOffOutline);
	EXPECT_EQ(
		geometry::followChain(kSquare, std::vector<Vec2i64>{{3000, 0}, {3000, -2000}, {5000, 2000}}).status,
		ChainSpliceStatus::TouchesOutline
	) << "crossing to the other side";
	EXPECT_EQ(
		geometry::followChain(kSquare, std::vector<Vec2i64>{{3000, 0}, {3000, -2000}, {5000, 0}}).status, ChainSpliceStatus::TouchesOutline
	) << "a free end on the outline";
}

TEST(ChainSplice, APointOnTheOutlineIsWithinTheTolerance) {
	EXPECT_TRUE(geometry::pointOnOutline(kSquare, {5000, 0}));
	EXPECT_TRUE(geometry::pointOnOutline(kSquare, {5000, 1}));
	EXPECT_FALSE(geometry::pointOnOutline(kSquare, {5000, 2}));
	EXPECT_TRUE(geometry::pointOnOutline(kSquare, {10000, 10000}));
}
