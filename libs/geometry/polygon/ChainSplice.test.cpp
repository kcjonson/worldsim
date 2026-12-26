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

namespace {

	using geometry::RegionPolygon;
	using geometry::Vec2d;

	Ring turned(const std::vector<Vec2d>& corners, double degrees) {
		const double radians = degrees * 3.14159265358979323846 / 180.0;
		Ring		 ring;
		for (const Vec2d& corner : corners) {
			ring.push_back(
				{geometry::roundHalfUp(corner.x * std::cos(radians) - corner.y * std::sin(radians) + 700.0),
				 geometry::roundHalfUp(corner.x * std::sin(radians) + corner.y * std::cos(radians) - 31000.0)}
			);
		}
		return ring;
	}

	// 12 m by 14 m, 144 square metres round a hole of 4 m by 6 m from (4, 4) to (8, 10).
	RegionPolygon holed(double degrees) {
		return {
			turned({{0, 0}, {12000, 0}, {12000, 14000}, {0, 14000}}, degrees),
			{turned({{4000, 4000}, {4000, 10000}, {8000, 10000}, {8000, 4000}}, degrees)}
		};
	}

} // namespace

TEST(ChainSplice, AChainOnAnyRingOfARegionAddsOrTakesOffOnePieceOfIt) {
	struct Case {
		const char*		   name;
		std::vector<Vec2d> chain;
		ChainSide		   side;
		double			   left;
		std::size_t		   leftHoles;
		double			   piece;
		std::size_t		   pieceHoles;
	};
	const std::vector<Case> cases{
		{"across the hole, filling its smaller part", {{4000, 6000}, {8000, 6000}}, ChainSide::Outside, 152, 1, 8, 0},
		{"off one edge of the hole", {{4000, 5000}, {5000, 5000}, {5000, 8000}, {4000, 8000}}, ChainSide::Outside, 147, 1, 3, 0},
		{"off the outer edge", {{12000, 5000}, {13000, 5000}, {13000, 8000}, {12000, 8000}}, ChainSide::Outside, 147, 1, 3, 0},
		{"from the hole into the region", {{4000, 5000}, {2000, 5000}, {2000, 8000}, {4000, 8000}}, ChainSide::Inside, 138, 1, 6, 0},
		{"from the hole out along the outer edge", {{4000, 5000}, {0, 5000}, {0, 8000}, {4000, 8000}}, ChainSide::Inside, 132, 0, 12, 0},
		{"all round the hole",
		 {{4000, 6000}, {2000, 6000}, {2000, 12000}, {10000, 12000}, {10000, 2000}, {2000, 2000}, {2000, 5000}, {4000, 5000}},
		 ChainSide::Inside,
		 90,
		 1,
		 54,
		 0},
		{"a corner clear of the hole", {{3000, 0}, {3000, 3000}, {0, 3000}}, ChainSide::Inside, 135, 1, 9, 0},
		{"taking in the hole", {{3000, 0}, {3000, 11000}, {9000, 11000}, {9000, 0}}, ChainSide::Inside, 102, 0, 42, 1},
		{"into the hole", {{5000, 0}, {5000, 5000}, {7000, 5000}, {7000, 0}}, ChainSide::Inside, 136, 0, 8, 0},
		{"into the hole along its edges",
		 {{4000, 0}, {4000, 4000}, {4000, 10000}, {8000, 10000}, {8000, 0}},
		 ChainSide::Inside,
		 128,
		 0,
		 16,
		 0},
		{"through the hole", {{0, 8000}, {12000, 8000}}, ChainSide::Inside, 80, 0, 64, 0},
		{"keeping the greater area, not the greater outline",
		 {{3000, 14000}, {3000, 3800}, {12000, 3800}},
		 ChainSide::Inside,
		 76.2,
		 0,
		 67.8,
		 1},
	};
	for (const double degrees : {0.0, 17.3, -61.9, 133.3}) {
		const RegionPolygon region = holed(degrees);
		for (const Case& each : cases) {
			for (const bool backwards : {false, true}) {
				SCOPED_TRACE(std::string(each.name) + ", " + std::to_string(degrees) + " degrees" + (backwards ? ", backwards" : ""));
				Ring chain = turned(each.chain, degrees);
				if (backwards) {
					std::reverse(chain.begin(), chain.end());
				}
				const geometry::RegionSplice result = geometry::spliceChain(region, chain);
				ASSERT_EQ(result.status, ChainSpliceStatus::Ok);
				EXPECT_EQ(result.side, each.side);
				EXPECT_NEAR(geometry::regionAreaSquareMeters(result.outline), each.left, 0.03);
				EXPECT_NEAR(geometry::regionAreaSquareMeters(result.piece), each.piece, 0.03);
				EXPECT_EQ(result.outline.holes.size(), each.leftHoles);
				EXPECT_EQ(result.piece.holes.size(), each.pieceHoles);
				for (const RegionPolygon& part : {result.outline, result.piece}) {
					EXPECT_GT(geometry::signedAreaSquareMeters(part.outer), 0.0);
					EXPECT_TRUE(geometry::isSimple(part.outer).pass);
					for (const Ring& hole : part.holes) {
						EXPECT_LT(geometry::signedAreaSquareMeters(hole), 0.0);
						EXPECT_TRUE(geometry::isSimple(hole).pass);
					}
				}
				EXPECT_EQ(geometry::ringsInteriorOverlap(result.outline, result.piece), each.side == ChainSide::Outside);
			}
		}
	}
}

// A chain from one hole round another that it does not touch: the piece takes the one it goes round, and the rest stay
// in the outline in the region's order, wherever each is stored.
TEST(ChainSplice, AChainFromAHoleRoundAnotherTakesThatOneWithThePiece) {
	const std::vector<Vec2d> own{{4000, 4000}, {4000, 6000}, {6000, 6000}, {6000, 4000}};
	const std::vector<Vec2d> inside{{10000, 4000}, {10000, 6000}, {12000, 6000}, {12000, 4000}};
	const std::vector<Vec2d> beside{{4000, 9000}, {4000, 10000}, {5000, 10000}, {5000, 9000}};
	const std::vector<Vec2d> round{
		{6000, 4500}, {8000, 4500}, {8000, 3000}, {14000, 3000}, {14000, 8000}, {8000, 8000}, {8000, 5500}, {6000, 5500}
	};
	const std::vector<std::vector<std::vector<Vec2d>>> orders{
		{own, inside},
		{inside, own},
		{own, inside, beside},
		{own, beside, inside},
		{inside, own, beside},
		{inside, beside, own},
		{beside, own, inside},
		{beside, inside, own},
	};
	for (const double degrees : {0.0, 17.3}) {
		for (std::size_t order = 0; order < orders.size(); ++order) {
			for (const bool backwards : {false, true}) {
				SCOPED_TRACE("order " + std::to_string(order) + ", " + std::to_string(degrees) + " degrees" + (backwards ? ", backwards" : ""));
				RegionPolygon		region{turned({{0, 0}, {20000, 0}, {20000, 12000}, {0, 12000}}, degrees), {}};
				std::vector<double> leftHoleAreas;
				double				holeArea = 0.0;
				for (const auto& hole : orders[order]) {
					region.holes.push_back(turned(hole, degrees));
					holeArea += hole == beside ? 1.0 : 4.0;
					if (hole != inside) {
						leftHoleAreas.push_back(hole == own ? -36.0 : -1.0);
					}
				}
				Ring chain = turned(round, degrees);
				if (backwards) {
					std::reverse(chain.begin(), chain.end());
				}
				const geometry::RegionSplice result = geometry::spliceChain(region, chain);
				ASSERT_EQ(result.status, ChainSpliceStatus::Ok);
				EXPECT_EQ(result.side, ChainSide::Inside);
				EXPECT_EQ(result.outline.outer, region.outer);
				ASSERT_EQ(result.outline.holes.size(), leftHoleAreas.size());
				for (std::size_t index = 0; index < leftHoleAreas.size(); ++index) {
					EXPECT_NEAR(geometry::signedAreaSquareMeters(result.outline.holes[index]), leftHoleAreas[index], 0.03);
				}
				EXPECT_EQ(result.piece.holes, (std::vector<Ring>{turned(inside, degrees)}));
				EXPECT_NEAR(geometry::regionAreaSquareMeters(result.piece), 28.0, 0.03);
				EXPECT_NEAR(geometry::regionAreaSquareMeters(result.outline), 240.0 - holeArea - 28.0, 0.03);
				EXPECT_FALSE(geometry::ringsInteriorOverlap(result.outline, result.piece));
			}
		}
	}
}

TEST(ChainSplice, AChainOnARegionIsRefusedWhereItMakesNoOnePiece) {
	struct Case {
		const char*		   name;
		std::vector<Vec2d> chain;
		ChainSpliceStatus  status;
	};
	const std::vector<Case> cases{
		{"from the outer edge to the hole's", {{0, 5000}, {4000, 5000}}, ChainSpliceStatus::EndsOnAnotherRing},
		{"from the hole's edge to the outer", {{4000, 5000}, {2000, 6000}, {0, 6000}}, ChainSpliceStatus::EndsOnAnotherRing},
		{"wholly inside the region", {{1000, 1000}, {3000, 1000}, {3000, 3000}}, ChainSpliceStatus::StartOffOutline},
		{"from the hole's edge past the outer",
		 {{4000, 5000}, {-1000, 5000}, {-1000, 8000}, {4000, 8000}},
		 ChainSpliceStatus::CrossesOutline},
		{"an addition out of the hole",
		 {{4000, 5000}, {5000, 5000}, {5000, 12000}, {7000, 12000}, {7000, 10000}},
		 ChainSpliceStatus::CrossesOutline},
		{"along the hole's edge", {{4000, 5000}, {4000, 8000}}, ChainSpliceStatus::LiesOnOutline},
		{"through the hole and out of it", {{5000, 0}, {5000, 12000}, {7000, 12000}, {7000, 0}}, ChainSpliceStatus::TakesTwoParts},
		{"from one outer edge to the other by way of the hole",
		 {{4000, 5000},
		  {0, 5000},
		  {0, 3000},
		  {2000, 3000},
		  {2000, 1000},
		  {10000, 1000},
		  {10000, 3000},
		  {12000, 3000},
		  {12000, 5000},
		  {8000, 5000}},
		 ChainSpliceStatus::LeavesTwoParts},
	};
	for (const double degrees : {0.0, 17.3, -61.9, 133.3}) {
		for (const Case& each : cases) {
			EXPECT_EQ(geometry::spliceChain(holed(degrees), turned(each.chain, degrees)).status, each.status)
				<< each.name << ", " << degrees;
		}
	}
}

TEST(ChainSplice, AChainBeingDrawnOnAHoleKnowsItsSideOfTheRegion) {
	const RegionPolygon region = holed(17.3);
	const auto			follow = [&](const std::vector<Vec2d>& chain) {
		 return geometry::followChain(region, turned(chain, 17.3));
	};
	EXPECT_EQ(follow({{4000, 5000}, {5000, 5000}}).side, ChainSide::Outside);
	EXPECT_EQ(follow({{4000, 5000}, {2000, 5000}}).side, ChainSide::Inside);
	EXPECT_TRUE(follow({{4000, 5000}, {2000, 5000}}).ok());
	EXPECT_TRUE(follow({{4000, 5000}, {0, 5000}, {0, 8000}}).ok()) << "along the outer edge";
	EXPECT_EQ(follow({{4000, 5000}, {-1000, 5000}}).status, ChainSpliceStatus::CrossesOutline);
	EXPECT_EQ(follow({{0, 5000}, {6000, 5000}}).side, ChainSide::Inside) << "over the hole's edge";
	EXPECT_EQ(follow({{1000, 1000}}).status, ChainSpliceStatus::StartOffOutline);

	const Vec2i64 beside = turned({{4100, 6000}}, 17.3)[0];
	const auto	  landed = geometry::attachPoint(region, Vec2d{static_cast<double>(beside.x), static_cast<double>(beside.y)}, 300.0, 300.0);
	ASSERT_TRUE(landed.has_value());
	EXPECT_EQ(landed->ringIndex, 1U);
	EXPECT_EQ(geometry::ringHolding(region, landed->point), std::optional<std::size_t>(1));
}
