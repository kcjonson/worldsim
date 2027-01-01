#include "PaintedArea.h"

#include "../predicates/Predicates.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <numbers>
#include <random>
#include <vector>

namespace geometry {
	namespace {

		// A field's (FieldStore::shapeRefusal, kFoundationTouchToleranceMm).
		constexpr std::int64_t kTouchMm = 4;

		PaintedAreaArgs brushOf(BrushShape shape, std::int64_t widthMm, std::size_t maxPoints = 1000) {
			return {.shape = shape, .widthMm = widthMm, .touchMm = kTouchMm, .maxPoints = maxPoints};
		}

		PaintedArea paintedAlong(const PaintedAreaArgs& args, const std::vector<Vec2i64>& path) {
			PaintedArea area(args, path.front());
			for (const Vec2i64& point : path) {
				area.moveTo(point);
			}
			return area;
		}

		// What the field store asks of an outline's shape.
		bool storeAccepts(const Ring& ring) {
			if (!isSimple(ring).pass || windingOrder(ring) != Winding::CounterClockwise) {
				return false;
			}
			for (std::size_t edge = 0; edge < ring.size(); ++edge) {
				const std::size_t next = (edge + 1) % ring.size();
				for (std::size_t corner = 0; corner < ring.size(); ++corner) {
					if (corner != edge && corner != next && withinDistanceOfSegment(ring[corner], ring[edge], ring[next], kTouchMm)) {
						return false;
					}
				}
			}
			return true;
		}

	} // namespace

	TEST(PaintedArea, AClickPaintsTheBrush) {
		for (const BrushShape shape : {BrushShape::Circle, BrushShape::Square}) {
			for (const std::int64_t width : {1000, 4000, 20000}) {
				const PaintedOutline dab = PaintedArea(brushOf(shape, width), {700, -300}).outline();
				EXPECT_EQ(dab.ring.size(), shape == BrushShape::Circle ? 32U : 4U) << width;
				EXPECT_TRUE(storeAccepts(dab.ring)) << width;
			}
		}
	}

	TEST(PaintedArea, ABrushWithMoreCornersThanTheLimitIsRefused) {
		const std::vector<Vec2i64> along{{0, 0}, {9000, 0}};
		EXPECT_FALSE(paintedAlong(brushOf(BrushShape::Square, 2000, 4), along).outline().tooManyPoints);
		EXPECT_TRUE(paintedAlong(brushOf(BrushShape::Square, 2000, 3), along).outline().tooManyPoints);
		EXPECT_TRUE(paintedAlong(brushOf(BrushShape::Circle, 2000, 4), along).outline().tooManyPoints);
	}

	TEST(PaintedArea, AFastStrokeLeavesNoGap) {
		const std::vector<Vec2i64> path{{0, 0}, {30000, 4000}, {31000, 40000}};
		const PaintedOutline	   stroke = paintedAlong(brushOf(BrushShape::Circle, 2000), path).outline();
		EXPECT_TRUE(storeAccepts(stroke.ring));
		EXPECT_TRUE(stroke.holes.empty());
		for (const Vec2i64& between : {Vec2i64{15000, 2000}, Vec2i64{30500, 22000}}) {
			EXPECT_EQ(pointInPolygon(between, stroke.ring), PointInPolygon::Inside);
		}
	}

	TEST(PaintedArea, ASlowCurveKeepsCloseAndTakesFewPoints) {
		// Three quarters of a turn 10 m out, 20 mm at a time.
		constexpr double	 kRadiusMm = 10'000.0;
		constexpr double	 kHalfBrushMm = 2'000.0;
		std::vector<Vec2i64> path;
		for (double angle = 0.0; angle < 1.5 * std::numbers::pi; angle += 0.002) {
			path.emplace_back(std::llround(kRadiusMm * std::cos(angle)), std::llround(kRadiusMm * std::sin(angle)));
		}
		const PaintedOutline curve = paintedAlong(brushOf(BrushShape::Circle, 4000), path).outline();
		EXPECT_TRUE(storeAccepts(curve.ring));
		EXPECT_LT(curve.ring.size(), 250U);

		// The path's share, the outline's, and what a 32-sided circle falls short of a round one, with the rounding.
		constexpr double kStrayMm = 10.0 + 10.0 + 9.7 + 2.0;
		std::size_t		 along = 0;
		for (const Vec2i64& corner : curve.ring) {
			const auto x = static_cast<double>(corner.x);
			const auto y = static_cast<double>(corner.y);
			double	   angle = std::atan2(y, x);
			angle += angle < 0.0 ? 2.0 * std::numbers::pi : 0.0;
			if (angle < 0.25 || angle > 1.5 * std::numbers::pi - 0.25) {
				continue; // the round ends
			}
			const double out = std::hypot(x, y) - kRadiusMm;
			EXPECT_NEAR(std::abs(out), kHalfBrushMm, kStrayMm) << corner.x << ", " << corner.y;
			++along;
		}
		EXPECT_GT(along, 50U);
	}

	TEST(PaintedArea, OutAndBackKeepsTheFarEnd) {
		std::vector<Vec2i64> path;
		for (std::int64_t x = 0; x <= 10000; x += 100) {
			path.emplace_back(x, 0);
		}
		for (std::int64_t x = 10000; x >= 0; x -= 100) {
			path.emplace_back(x, 0);
		}
		const PaintedOutline stroke = paintedAlong(brushOf(BrushShape::Square, 2000), path).outline();
		EXPECT_EQ(pointInPolygon({10900, 0}, stroke.ring), PointInPolygon::Inside);
	}

	TEST(PaintedArea, ALoopHasAHoleUntilItsMiddleIsPainted) {
		PaintedArea area = paintedAlong(brushOf(BrushShape::Square, 2000), {{0, 0}, {6000, 0}, {6000, 6000}, {0, 6000}, {0, 0}});
		EXPECT_EQ(area.outline().holes.size(), 1U);
		for (const Vec2i64& point : {Vec2i64{0, 2000}, Vec2i64{6000, 2000}, Vec2i64{6000, 4000}, Vec2i64{0, 4000}}) {
			area.moveTo(point);
		}
		const PaintedOutline filled = area.outline();
		EXPECT_TRUE(filled.holes.empty());
		EXPECT_EQ(signedAreaDoubled(filled.ring), Int128(2 * 8000 * 8000));
	}

	TEST(PaintedArea, ARingShutToWithinAHairHasAHole) {
		// The way in is 10 mm wide.
		const PaintedOutline ring =
			paintedAlong(brushOf(BrushShape::Square, 2000), {{0, 0}, {10000, 0}, {10000, 10000}, {0, 10000}, {0, 2010}}).outline();
		EXPECT_EQ(ring.holes.size(), 1U);
		EXPECT_TRUE(storeAccepts(ring.ring));
	}

	TEST(PaintedArea, FarOutANarrowBrushStillLeavesAGapOpen) {
		// Bare ground 300 mm wide between two passes, with a pixel half a metre wide.
		PaintedAreaArgs args = brushOf(BrushShape::Square, 1000);
		args.pixelMm = 500;
		const PaintedOutline round = paintedAlong(args, {{0, 0}, {10000, 0}, {10000, 1300}, {0, 1300}, {0, 0}}).outline();
		EXPECT_EQ(round.holes.size(), 1U);
	}

	TEST(PaintedArea, PassesSideBySideMakeOneShape) {
		// Out, across, and back beside the first pass, the way back leaning a little, so that the two edges cross, run together, or
		// leave a slit open at the far end.
		for (const BrushShape shape : {BrushShape::Circle, BrushShape::Square}) {
			for (std::int64_t gap = -10; gap <= 40; ++gap) {
				for (const std::int64_t lean : {-7, 0, 7}) {
					std::vector<Vec2i64> path;
					for (std::int64_t x = 0; x <= 20000; x += 500) {
						path.emplace_back(x, 0);
					}
					for (std::int64_t x = 20000; x >= 0; x -= 500) {
						path.emplace_back(x, 2000 + gap + lean * (20000 - x) / 20000);
					}
					const PaintedOutline passes = paintedAlong(brushOf(shape, 2000), path).outline();
					EXPECT_TRUE(storeAccepts(passes.ring)) << "gap " << gap << " lean " << lean;
					// Any wider and the way in can be narrow enough to shut on a slit that isn't.
					if (gap + std::abs(lean) <= 14) {
						EXPECT_TRUE(passes.holes.empty()) << "gap " << gap << " lean " << lean;
					}
					if (shape == BrushShape::Square && gap + std::abs(lean) <= 10) {
						EXPECT_EQ(pointInPolygon({5000, 1000 + gap / 2}, passes.ring), PointInPolygon::Inside)
							<< "gap " << gap << " lean " << lean;
					}
				}
			}
		}
	}

	TEST(PaintedArea, AMissBetweenTwoPassesIsPaintedIn) {
		for (const BrushShape shape : {BrushShape::Circle, BrushShape::Square}) {
			for (const std::int64_t width : {1000, 4000, 20000}) {
				const auto passes = [&](std::int64_t gapMm) {
					return paintedAlong(brushOf(shape, width), {{0, 0}, {10 * width, 0}, {10 * width, width + gapMm}, {0, width + gapMm}}).outline();
				};
				const std::int64_t	 tenth = width / 10;
				const PaintedOutline miss = passes(tenth - 1);
				EXPECT_TRUE(storeAccepts(miss.ring)) << width;
				EXPECT_TRUE(miss.holes.empty()) << width;
				EXPECT_EQ(pointInPolygon({width, width / 2 + tenth / 2}, miss.ring), PointInPolygon::Inside) << width;

				const PaintedOutline wider = passes(tenth * 3 / 2);
				EXPECT_TRUE(storeAccepts(wider.ring)) << width;
				EXPECT_TRUE(wider.holes.empty()) << width;
				EXPECT_EQ(pointInPolygon({width, width / 2 + tenth * 3 / 4}, wider.ring), PointInPolygon::Outside) << width;
			}
		}
	}

	TEST(PaintedArea, ASlitThatWidensIsPaintedInAsFarAsItIsAMiss) {
		// The way back leans off the first pass, and is 400 mm from it, twice a miss, where it ends. Painted in from the far end,
		// where they meet, to half way.
		const PaintedOutline passes = paintedAlong(brushOf(BrushShape::Square, 2000), {{0, 0}, {40000, 0}, {40000, 2000}, {0, 2400}}).outline();
		EXPECT_TRUE(storeAccepts(passes.ring));
		EXPECT_TRUE(passes.holes.empty());
		EXPECT_EQ(pointInPolygon({22000, 1050}, passes.ring), PointInPolygon::Inside);
		EXPECT_EQ(pointInPolygon({15000, 1050}, passes.ring), PointInPolygon::Outside);
		EXPECT_LT(passes.ring.size(), 20U);
	}

	TEST(PaintedArea, BareGroundWithANarrowWayInStaysOpen) {
		// The way in is 150 mm wide, a miss by itself, on to ground 8 m across, and zooming out doesn't shut it.
		PaintedArea area = paintedAlong(brushOf(BrushShape::Square, 2000), {{0, 0}, {10000, 0}, {10000, 10000}, {0, 10000}, {0, 2150}});
		for (const std::int64_t pixel : {1, 500}) {
			area.setPixel(pixel);
			const PaintedOutline ring = area.outline();
			EXPECT_TRUE(storeAccepts(ring.ring)) << pixel;
			EXPECT_TRUE(ring.holes.empty()) << pixel;
			EXPECT_EQ(pointInPolygon({5000, 5000}, ring.ring), PointInPolygon::Outside) << pixel;
		}
	}

	TEST(PaintedArea, AMissIsPaintedInRoundABend) {
		// Round a corner and back inside it, 190 mm off.
		const PaintedOutline bend =
			paintedAlong(brushOf(BrushShape::Square, 2000), {{0, 0}, {12000, 0}, {12000, 12000}, {9810, 12000}, {9810, 2190}, {0, 2190}}).outline();
		EXPECT_TRUE(storeAccepts(bend.ring));
		EXPECT_TRUE(bend.holes.empty());
		for (const Vec2i64& between : {Vec2i64{1000, 1095}, Vec2i64{10905, 1095}, Vec2i64{10905, 9000}}) {
			EXPECT_EQ(pointInPolygon(between, bend.ring), PointInPolygon::Inside);
		}
	}

	TEST(PaintedArea, AHoleWithSharpCornersIsAsWideAsItsMiddle) {
		// Three straight passes round an even-sided triangle whose middle takes a circle 400 mm across, twice a miss.
		constexpr double	 kOutMm = 1000.0 + 200.0; // from its middle to each pass
		std::vector<Vec2i64> path;
		for (int corner = 0; corner <= 3; ++corner) {
			const double angle = corner * 2.0 * std::numbers::pi / 3.0;
			path.emplace_back(std::llround(2.0 * kOutMm * std::cos(angle)), std::llround(2.0 * kOutMm * std::sin(angle)));
		}
		EXPECT_EQ(paintedAlong(brushOf(BrushShape::Circle, 2000), path).outline().holes.size(), 1U);
	}

	TEST(PaintedArea, AHoleNoWiderThanAMissIsPaintedIn) {
		const auto round = [](std::int64_t acrossMm, std::int64_t alongMm) {
			const std::int64_t x = 2000 + alongMm;
			const std::int64_t y = 2000 + acrossMm;
			return paintedAlong(brushOf(BrushShape::Square, 2000), {{0, 0}, {x, 0}, {x, y}, {0, y}, {0, 0}}).outline().holes.size();
		};
		EXPECT_EQ(round(190, 190), 0U);
		EXPECT_EQ(round(190, 9000), 0U);
		EXPECT_EQ(round(390, 390), 1U) << "as much bare ground to its edge as a miss has, but twice as wide";
		EXPECT_EQ(round(300, 9000), 1U);
	}

	TEST(PaintedArea, ABendInwardIsNoMiss) {
		const PaintedOutline bend = paintedAlong(brushOf(BrushShape::Square, 2000), {{0, 0}, {9000, 0}, {9000, 9000}}).outline();
		EXPECT_EQ(signedAreaDoubled(bend.ring), Int128(2 * (11000 * 2000 + 9000 * 2000)));
	}

	TEST(PaintedArea, PaintingOverARaggedEdgeBringsItBackUnderTheLimit) {
		std::vector<Vec2i64> comb;
		for (std::int64_t x = 0; x <= 28000; x += 4000) {
			comb.emplace_back(x, 0);
			comb.emplace_back(x, 4000);
			if (x < 28000) {
				comb.emplace_back(x, 0);
			}
		}
		PaintedArea area = paintedAlong(brushOf(BrushShape::Square, 2000, 20), comb);
		EXPECT_TRUE(area.outline().tooManyPoints);
		for (const Vec2i64& point : {Vec2i64{0, 4000}, Vec2i64{0, 2000}, Vec2i64{28000, 2000}}) {
			area.moveTo(point);
		}
		EXPECT_FALSE(area.outline().tooManyPoints);
	}

	TEST(PaintedArea, AnEndlessScribbleStopsGrowing) {
		std::mt19937 rng(1880);
		PaintedArea	 area(brushOf(BrushShape::Circle, 1000, 100), {0, 0});
		for (int step = 0; step < 2000; ++step) {
			area.moveTo({static_cast<std::int64_t>(rng() % 200'000), static_cast<std::int64_t>(rng() % 200'000)});
		}
		const PaintedOutline scribble = area.outline();
		EXPECT_TRUE(scribble.tooManyPoints);
		EXPECT_LE(scribble.ring.size(), 200U);
	}

	// WORLDSIM_STROKES=2000 for the full run, after a change to the class.
	TEST(PaintedArea, AnyStrokeIsAFieldOrHasAHoleOrTooManyPoints) {
		const char* const more = std::getenv("WORLDSIM_STROKES");
		const int		  strokes = more == nullptr ? 300 : std::atoi(more);
		std::mt19937	  rng(20261228);
		const auto	 between = [&rng](std::int64_t low, std::int64_t high) {
			  return low + static_cast<std::int64_t>(rng() % static_cast<std::uint32_t>(high - low + 1));
		};
		int fields = 0;
		int holed = 0;
		int tooMany = 0;
		for (int stroke = 0; stroke < strokes; ++stroke) {
			// One draw to a statement: the order a call's arguments are worked out in is the compiler's.
			const BrushShape shape = rng() % 2 == 0 ? BrushShape::Circle : BrushShape::Square;
			PaintedAreaArgs	 args = brushOf(shape, between(10, 60) * 100, 80);
			args.pixelMm = rng() % 3 == 0 ? between(5, 80) : 0;
			Vec2i64				 at{between(-5000, 5000), between(-5000, 5000)};
			Vec2i64				 run{between(-600, 600), between(-600, 600)};
			PaintedArea			 area(args, at);
			std::vector<Vec2i64> path{at};
			const std::int64_t	 moves = between(5, 90);
			for (std::int64_t move = 0; move < moves; ++move) {
				switch (rng() % 12) {
					case 0: // back beside itself, about a brush away
						at = at + (std::abs(run.x) > std::abs(run.y) ? Vec2i64{0, args.widthMm + between(-15, 15)}
																	 : Vec2i64{args.widthMm + between(-15, 15), 0});
						run = -run;
						break;
					case 1: // back over itself, a hair off
						run = Vec2i64{-run.x + between(-3, 3), -run.y + between(-3, 3)};
						break;
					case 2: // far, or barely at all
						at = at + (rng() % 2 == 0 ? run * 10 : Vec2i64{between(-4, 4), between(-4, 4)});
						break;
					case 3:
						run = {between(-600, 600), between(-600, 600)};
						break;
					case 4: // to somewhere it has been
						at = path[rng() % path.size()];
						at = at + Vec2i64{between(-5, 5), between(-5, 5)};
						break;
					default: // a slow bend
						run = run + Vec2i64{between(-40, 40), between(-40, 40)};
						at = at + run;
						break;
				}
				area.moveTo(at);
				path.push_back(at);
				if (move % 10 != 9 && move + 1 != moves) {
					continue;
				}
				const PaintedOutline shown = area.outline();
				ASSERT_TRUE(storeAccepts(shown.ring)) << "stroke " << stroke << " move " << move;
				if (shown.tooManyPoints) {
					++tooMany;
					break;
				}
				++(shown.holes.empty() ? fields : holed);
				for (const Vec2i64& point : path) {
					ASSERT_EQ(pointInPolygon(point, shown.ring), PointInPolygon::Inside) << "stroke " << stroke << " move " << move;
				}
			}
		}
		EXPECT_GT(fields, strokes / 4);
		EXPECT_GT(holed, strokes / 20);
		EXPECT_GT(tooMany, strokes / 200);
	}

} // namespace geometry
