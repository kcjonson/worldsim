#include "ChainSplice.h"

#include "../boolean/RingBoolean.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <optional>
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
	EXPECT_EQ(result.outline.size(), 4U) << "the corners the chain continues the edges through are left on straight lines";
	EXPECT_EQ(splice(kSquare, {{10000, 0}, {10000, -4000}, {0, -4000}, {0, 0}}).outline.size(), 4U) << "drawn the other way";
	EXPECT_EQ(splice(kSquare, {{0, 10000}, {0, 14000}, {10000, 14000}, {10000, 10000}}).outline.size(), 4U) << "off the top";
	EXPECT_EQ(splice(kSquare, {{10000, 10000}, {10000, 14000}, {0, 14000}, {0, 10000}}).outline.size(), 4U) << "off the top, the other way";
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

	const geometry::BooleanResult merged = geometry::unionRegions(result.ring, result.piece);
	ASSERT_TRUE(merged.ok());
	EXPECT_NEAR(doubledArea(merged.region.outer).toDouble(), doubledArea(result.outline).toDouble(), 2.0 * 10000.0)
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

TEST(ChainSplice, AChainCrossingTheOutlineCrossesIt) {
	EXPECT_EQ(splice(kSquare, {{2000, 0}, {2000, -2000}, {5000, 3000}, {8000, 0}}).status, ChainSpliceStatus::CrossesOutline);
}

// Both points of the segment are outside, so only the crossings tell it passes through the square.
TEST(ChainSplice, ASegmentThroughTheOutlineBetweenTwoPointsOutsideCrossesIt) {
	EXPECT_EQ(
		splice(kSquare, {{2000, 0}, {2000, -2000}, {12000, 9000}, {12000, 5000}, {10000, 5000}}).status, ChainSpliceStatus::CrossesOutline
	);
}

TEST(ChainSplice, AChainAlongAnEdgeLiesOnTheOutline) {
	EXPECT_EQ(splice(kSquare, {{2000, 0}, {8000, 0}}).status, ChainSpliceStatus::LiesOnOutline);
	EXPECT_EQ(splice(kSquare, {{2000, 0}, {10000, 0}, {10000, 3000}}).status, ChainSpliceStatus::LiesOnOutline) << "round a corner";
}

TEST(ChainSplice, EndsOffTheOutlineAreRefusedInOrder) {
	EXPECT_EQ(splice(kSquare, {{2000, -5}, {2000, -2000}, {8000, 0}}).status, ChainSpliceStatus::StartOffOutline);
	EXPECT_EQ(splice(kSquare, {{2000, 0}, {2000, -2000}, {8000, -5}}).status, ChainSpliceStatus::EndOffOutline);
	EXPECT_EQ(splice(kSquare, {{2000, 0}}).status, ChainSpliceStatus::TouchesOutline) << "one point is no chain";
}

// Round the whole square, back to the edge it left: no corner of the square would stay on the
// outline, so the addition wraps around it and is refused.
TEST(ChainSplice, AnAdditionRoundTheWholeOutlineWrapsAround) {
	EXPECT_EQ(
		splice(
			kSquare, {{3000, 0}, {3000, -3000}, {-3000, -3000}, {-3000, 13000}, {13000, 13000}, {13000, -3000}, {7000, -3000}, {7000, 0}}
		)
			.status,
		ChainSpliceStatus::WrapsAround
	);
}

// Round one, two, or three corners, at least one corner stays on the outline: an ordinary addition.
TEST(ChainSplice, AnAdditionRoundOneTwoOrThreeCornersIsNoWrap) {
	const auto roundOne = splice(kSquare, {{8000, 0}, {8000, -2000}, {12000, -2000}, {12000, 2000}, {10000, 2000}});
	ASSERT_TRUE(roundOne.ok());
	EXPECT_EQ(doubledArea(roundOne.outline), doubled(100'000'000 + 2000 * 4000 + 2000 * 2000));
	const auto roundThree =
		splice(kSquare, {{3000, 0}, {3000, -2000}, {12000, -2000}, {12000, 12000}, {-2000, 12000}, {-2000, 5000}, {0, 5000}});
	ASSERT_TRUE(roundThree.ok()) << static_cast<int>(roundThree.status);
	EXPECT_TRUE(holds(roundThree.outline, Vec2i64{0, 0})) << "the corner left on the outline";
	// Corner to corner round the other three sides: both ends stay corners of the new outline.
	const auto cornerToCorner = splice(kSquare, {{0, 0}, {0, -2000}, {12000, -2000}, {12000, 12000}, {-2000, 12000}, {-2000, 0}, {0, 0}});
	EXPECT_EQ(cornerToCorner.status, ChainSpliceStatus::AttachesAtOnePoint);
	const auto aroundTwo = splice(kSquare, {{0, 0}, {0, -2000}, {12000, -2000}, {12000, 12000}, {10000, 12000}, {10000, 10000}});
	ASSERT_TRUE(aroundTwo.ok()) << static_cast<int>(aroundTwo.status);
}

// A chain point left on a straight line is no corner: a cut straight across from edge to edge through
// a third point leaves the four corners a two-point cut leaves.
TEST(ChainSplice, AChainPointOnAStraightLineLeavesNoCorner) {
	const auto threePoints = splice(kSquare, {{4000, 0}, {4000, 5000}, {4000, 10000}});
	ASSERT_TRUE(threePoints.ok());
	EXPECT_EQ(threePoints.outline.size(), 4U);
	EXPECT_EQ(threePoints.outline, splice(kSquare, {{4000, 0}, {4000, 10000}}).outline);
}

// Ring index 0, the square's first corner, lies on the stretch between the two ends.
TEST(ChainSplice, TheRingsFirstCornerBetweenTheEndsIsCarriedRound) {
	const auto result = splice(kSquare, {{0, 2000}, {-2000, 2000}, {-2000, -2000}, {2000, -2000}, {2000, 0}});
	ASSERT_TRUE(result.ok());
	EXPECT_EQ(result.side, ChainSide::Outside);
	EXPECT_EQ(doubledArea(result.piece), doubled(16'000'000 - 4'000'000));
	EXPECT_TRUE(holds(result.piece, Vec2i64{0, 0}));
	EXPECT_FALSE(holds(result.outline, Vec2i64{0, 0}));
	EXPECT_EQ(doubledArea(result.outline), doubled(112'000'000));
}

// A U, the notch between its prongs filled by a chain across the notch's mouth.
TEST(ChainSplice, AnAdditionFillingAConcaveNotch) {
	const Ring u{{0, 0}, {9000, 0}, {9000, 9000}, {6000, 9000}, {6000, 3000}, {3000, 3000}, {3000, 9000}, {0, 9000}};
	const auto result = splice(u, {{3000, 9000}, {6000, 9000}});
	ASSERT_TRUE(result.ok()) << static_cast<int>(result.status);
	EXPECT_EQ(result.side, ChainSide::Outside);
	EXPECT_EQ(doubledArea(result.outline), doubled(81'000'000));
	EXPECT_EQ(result.outline.size(), 4U);
	const auto lower = splice(u, {{3000, 6000}, {6000, 6000}});
	ASSERT_TRUE(lower.ok()) << "across the notch lower down, from one inner wall to the other";
	EXPECT_EQ(lower.side, ChainSide::Outside);
	EXPECT_EQ(doubledArea(lower.outline), doubled(63'000'000 + 9'000'000));
}

// Found in doubles and rounded to the millimetre, an attach on a slanted edge 40 km from the origin is
// on the outline; the float metres the tools then hold it in are the validator's to recover.
TEST(ChainSplice, AnAttachOnASlantedEdgeFortyKilometresOutIsOnTheOutline) {
	const Ring far{{40000000, 40000000}, {40010000, 40003000}, {40010000, 40010000}, {40000000, 40010000}};
	for (int step = 1; step < 100; ++step) {
		const double				 x = 40000000.0 + 100.0 * step + 0.37 * step;
		const std::optional<Vec2i64> attach =
			geometry::attachPoint(far, geometry::Vec2d{x, 40000000.0 + 0.3 * (x - 40000000.0) + 0.4}, 500.0, 300.0);
		ASSERT_TRUE(attach.has_value()) << step;
		EXPECT_TRUE(geometry::pointOnOutline(far, *attach)) << step << ": " << attach->x << ", " << attach->y;
	}
}

// The corner is judged from the rounded foot, the point the outline holds: a foot just over the catch
// that rounds to under it takes the corner, so no end the tool lands is closer than the catch.
TEST(ChainSplice, AnAttachJudgesTheCornerFromTheRoundedFoot) {
	const Ring slanted{{0, 0}, {10000, 5000}, {10000, 10000}, {0, 10000}};
	for (int tenth = 0; tenth < 200; ++tenth) {
		const double				 along = 499.0 + 0.015 * tenth; // the foot's distance from the corner (0, 0)
		const double				 x = along / std::sqrt(1.25);
		const std::optional<Vec2i64> attach = geometry::attachPoint(slanted, geometry::Vec2d{x, 0.5 * x}, 500.0, 300.0);
		ASSERT_TRUE(attach.has_value());
		if (*attach != Vec2i64{0, 0}) {
			EXPECT_GE(attach->x * attach->x + attach->y * attach->y, 500 * 500) << along;
		}
	}
}

TEST(ChainSplice, AnAttachWithinTheCornerCatchLandsOnTheCorner) {
	EXPECT_EQ(geometry::attachPoint(kSquare, {10000.0, 300.0}, 500.0, 300.0), (Vec2i64{10000, 0})) << "0.3 m up the edge from the corner";
	EXPECT_EQ(geometry::attachPoint(kSquare, {10000.0, 700.0}, 500.0, 300.0), (Vec2i64{10000, 700}));
	EXPECT_EQ(geometry::attachPoint(kSquare, {10400.0, 5000.0}, 500.0, 300.0), std::nullopt) << "beyond the edge catch";
}

TEST(ChainSplice, PointsOnAnEdgeGoIntoTheRingCornersAndStrangersDoNot) {
	const std::vector<Vec2i64> points{{3000, 0}, {7000, 0}, {10000, 0}, {5000, 5000}, {3000, 0}};
	EXPECT_EQ(geometry::withPointsOnOutline(kSquare, points), (Ring{{0, 0}, {3000, 0}, {7000, 0}, {10000, 0}, {10000, 10000}, {0, 10000}}));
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
		ChainSpliceStatus::CrossesOutline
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
