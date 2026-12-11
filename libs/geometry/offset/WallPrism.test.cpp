#include "WallPrism.h"
#include "WallOffset.h"
#include "../core/Vec2i64.h"
#include "../polygon/Polygon.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

using namespace geometry;

namespace {

	constexpr std::int64_t kLight = 75;
	constexpr std::int64_t kStandard = 100;
	constexpr std::int64_t kHeavy = 150;
	constexpr double	   kTaperFraction = 0.2;

	// Each case is checked square to the screen and turned this far about the origin.
	constexpr std::array<double, 2> kTurnsDegrees{0.0, 37.0};

	Vec2i64 turned(Vec2i64 point, double degrees) {
		const double radians = degrees * std::numbers::pi / 180.0;
		const double x = static_cast<double>(point.x);
		const double y = static_cast<double>(point.y);
		return {std::llround(x * std::cos(radians) - y * std::sin(radians)), std::llround(x * std::sin(radians) + y * std::cos(radians))};
	}

	struct Point {
		double x = 0.0;
		double y = 0.0;
	};

	Point turnedPoint(Point point, double degrees) {
		const double radians = degrees * std::numbers::pi / 180.0;
		return {point.x * std::cos(radians) - point.y * std::sin(radians), point.x * std::sin(radians) + point.y * std::cos(radians)};
	}

	std::vector<WallSegment> turnedSegments(std::vector<WallSegment> segments, double degrees) {
		for (WallSegment& segment : segments) {
			segment.a = turned(segment.a, degrees);
			segment.b = turned(segment.b, degrees);
		}
		return segments;
	}

	std::vector<std::int64_t> tapersOf(const std::vector<WallSegment>& segments) {
		std::vector<std::int64_t> tapers;
		for (const WallSegment& segment : segments) {
			tapers.push_back(std::llround(kTaperFraction * static_cast<double>(2 * segment.halfThicknessMm)));
		}
		return tapers;
	}

	// A graph of one region drawn as a prism: its outline loops, each edge's taper, and the inset.
	struct Prism {
		WallBands							   bands;
		std::vector<std::vector<RegionEdge>>   loops;
		std::vector<std::vector<std::int64_t>> tapers;
		InsetOutline						   inset;
	};

	Prism prismOf(const std::vector<WallSegment>& segments, bool join = true) {
		Prism prism;
		prism.bands = resolveWallBands(segments, kDefaultMiterLimit);
		EXPECT_TRUE(bandsAccepted(prism.bands));
		if (!bandsAccepted(prism.bands)) {
			return prism;
		}
		const std::vector<std::size_t>	 regionOf(segments.size(), 0);
		const std::vector<std::uint32_t> rank(segments.size(), 1);
		prism.loops = wallRegionOutlines(segments, {}, prism.bands, regionOf, rank).regions.front();
		const std::vector<std::int64_t> tapers = tapersOf(segments);
		prism.tapers = edgeTapersMm(segments, prism.bands, prism.loops, tapers);
		if (join) {
			for (std::size_t loop = 0; loop < prism.loops.size(); ++loop) {
				joinCollinearEdges(prism.loops[loop], prism.tapers[loop]);
			}
		}
		std::vector<std::vector<Vec2i64>> points;
		for (const std::vector<RegionEdge>& loop : prism.loops) {
			points.push_back(loopPoints(loop));
		}
		prism.inset = insetOutline(points, prism.tapers);
		return prism;
	}

	bool convex(const Ring& ring) {
		int sign = 0;
		for (std::size_t i = 0; i < ring.size(); ++i) {
			const Vec2i64& a = ring[i];
			const Vec2i64& b = ring[(i + 1) % ring.size()];
			const Vec2i64& c = ring[(i + 2) % ring.size()];
			const int	   turn = cross(b - a, c - b).sign();
			if (turn != 0) {
				if (sign != 0 && turn != sign) {
					return false;
				}
				sign = turn;
			}
		}
		return true;
	}

	// The loops, their tapers, and their caps, for a failure message.
	std::string describe(const Prism& prism) {
		std::string text;
		for (std::size_t loop = 0; loop < prism.inset.loops.size(); ++loop) {
			const InsetLoop& inset = prism.inset.loops[loop];
			text += "\nloop " + std::to_string(loop) + ":";
			for (std::size_t edge = 0; edge < inset.base.size(); ++edge) {
				text += "\n  (" + std::to_string(inset.base[edge].x) + ", " + std::to_string(inset.base[edge].y) + ") taper " +
						std::to_string(prism.tapers[loop][edge]) + " cap (" + std::to_string(inset.capFrom[edge].x) + ", " +
						std::to_string(inset.capFrom[edge].y) + ")-(" + std::to_string(inset.capTo[edge].x) + ", " +
						std::to_string(inset.capTo[edge].y) + ")" + (inset.dropped[edge] != 0 ? " dropped" : "");
			}
		}
		for (const Ring& cap : prism.inset.cap) {
			text += "\ncap:";
			for (const Vec2i64& point : cap) {
				text += " (" + std::to_string(point.x) + ", " + std::to_string(point.y) + ")";
			}
		}
		return text;
	}

	// What every case holds: each cap ring simple and each face simple. Unclipped, each face is convex, neighbouring
	// faces share their base-to-cap edge exactly, and the faces and the cap tile the footprint; clipped, the cap and
	// every face lie inside the footprint.
	void expectSoundPrism(const Prism& prism, const std::string& label) {
		ASSERT_TRUE(prism.inset.simple) << label << describe(prism);
		double				footprintArea = 0.0;
		double				capArea = 0.0;
		double				faceArea = 0.0;
		const InsetOutline& inset = prism.inset;
		const auto outer = std::max_element(inset.loops.begin(), inset.loops.end(), [](const InsetLoop& left, const InsetLoop& right) {
			return signedAreaDoubled(left.base).toDouble() < signedAreaDoubled(right.base).toDouble();
		});
		// A clipped point on the footprint's edge is rounded to the millimetre, so it may lie a millimetre out.
		const auto nearOrInside = [&](const Vec2i64& point) {
			if (pointInPolygon(point, outer->base) != PointInPolygon::Outside) {
				return true;
			}
			const std::size_t count = outer->base.size();
			for (std::size_t edge = 0; edge < count; ++edge) {
				const Point from{static_cast<double>(outer->base[edge].x), static_cast<double>(outer->base[edge].y)};
				const Point to{static_cast<double>(outer->base[(edge + 1) % count].x), static_cast<double>(outer->base[(edge + 1) % count].y)};
				const Point along{to.x - from.x, to.y - from.y};
				const Point offset{static_cast<double>(point.x) - from.x, static_cast<double>(point.y) - from.y};
				const double reach = std::clamp((offset.x * along.x + offset.y * along.y) / (along.x * along.x + along.y * along.y), 0.0, 1.0);
				if (std::hypot(offset.x - along.x * reach, offset.y - along.y * reach) <= 1.5) {
					return true;
				}
			}
			return false;
		};
		const auto inside = [&](const Ring& ring) { return std::all_of(ring.begin(), ring.end(), nearOrInside); };
		for (const Ring& cap : inset.cap) {
			EXPECT_TRUE(isSimple(cap).pass) << label;
			capArea += signedAreaDoubled(cap).toDouble();
			if (inset.clipped) {
				EXPECT_TRUE(inside(cap)) << label << describe(prism);
			}
		}
		for (std::size_t loopIndex = 0; loopIndex < inset.loops.size(); ++loopIndex) {
			const InsetLoop& loop = inset.loops[loopIndex];
			footprintArea += signedAreaDoubled(loop.base).toDouble();
			const std::size_t count = loop.base.size();
			for (std::size_t edge = 0; edge < count; ++edge) {
				for (const Ring& face : inset.faces[loopIndex][edge]) {
					EXPECT_TRUE(isSimple(face).pass) << label << " face " << edge;
					EXPECT_GE(signedAreaDoubled(face).sign(), 0) << label << " face " << edge;
					faceArea += signedAreaDoubled(face).toDouble();
					if (inset.clipped) {
						EXPECT_TRUE(inside(face)) << label << " face " << edge;
					} else {
						EXPECT_TRUE(convex(face)) << label << " face " << edge;
					}
				}
				if (!inset.clipped) {
					EXPECT_EQ(loop.capTo[edge], loop.capFrom[(edge + 1) % count]) << label << " the faces at vertex " << (edge + 1) % count;
				}
			}
		}
		if (inset.clipped) {
			EXPECT_LT(capArea, footprintArea) << label;
		} else {
			EXPECT_EQ(capArea + faceArea, footprintArea) << label;
		}
	}

	// Whether some mitre point of the prism (before any clipping) lies within `toleranceMm` of `expected`.
	bool capHasPoint(const Prism& prism, Point expected, double toleranceMm = 1.5) {
		for (const InsetLoop& loop : prism.inset.loops) {
			for (const Vec2i64& point : loop.capFrom) {
				if (std::hypot(static_cast<double>(point.x) - expected.x, static_cast<double>(point.y) - expected.y) <= toleranceMm) {
					return true;
				}
			}
		}
		return false;
	}

	std::string labelOf(const char* name, double degrees) {
		return std::string(name) + " turned " + std::to_string(static_cast<int>(degrees));
	}

} // namespace

TEST(InsetOutline, LCorner) {
	for (const double degrees : kTurnsDegrees) {
		const std::vector<WallSegment> segments =
			turnedSegments({{{0, 0}, {3000, 0}, kStandard}, {{0, 0}, {0, 3000}, kStandard}}, degrees);
		const Prism prism = prismOf(segments);
		expectSoundPrism(prism, labelOf("L", degrees));
		// The outer corner is at (-100, -100); its cap point is 0.04 m in from each face, 0.057 m along the bisector.
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({-60.0, -60.0}, degrees))) << degrees;
		// The inner corner at (100, 100) takes the moved lines' meeting point.
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({60.0, 60.0}, degrees))) << degrees;
		EXPECT_NEAR(std::hypot(40.0, 40.0), 56.6, 0.1);
	}
}

TEST(InsetOutline, TJunction) {
	for (const double degrees : kTurnsDegrees) {
		const std::vector<WallSegment> segments = turnedSegments(
			{{{-3000, 0}, {0, 0}, kStandard}, {{0, 0}, {3000, 0}, kStandard}, {{0, 0}, {0, 3000}, kStandard}}, degrees
		);
		const Prism prism = prismOf(segments);
		expectSoundPrism(prism, labelOf("T", degrees));
		// The stem's moved faces (x = +-60) meet the run's moved south face (y = 60) at the two inner corners.
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({60.0, 60.0}, degrees))) << degrees;
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({-60.0, 60.0}, degrees))) << degrees;
	}
}

TEST(InsetOutline, ThirtyDegreeCorner) {
	const double half = 15.0 * std::numbers::pi / 180.0;
	for (const double degrees : kTurnsDegrees) {
		const Vec2i64				   second{std::llround(3000.0 * std::cos(2.0 * half)), std::llround(3000.0 * std::sin(2.0 * half))};
		const std::vector<WallSegment> segments = turnedSegments({{{0, 0}, {3000, 0}, kStandard}, {{0, 0}, second, kStandard}}, degrees);
		const Prism					   prism = prismOf(segments);
		expectSoundPrism(prism, labelOf("30", degrees));
		// The outer apex is 0.1 / sin 15 behind the vertex on the bisector; its cap point 0.04 / sin 15 = 0.155 m in from it.
		const double apex = 100.0 / std::sin(half);
		const double capPoint = apex - 40.0 / std::sin(half);
		EXPECT_NEAR(apex - capPoint, 154.5, 0.1);
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({-capPoint * std::cos(half), -capPoint * std::sin(half)}, degrees), 2.5)) << degrees;
	}
}

TEST(InsetOutline, TwentyDegreeCornerAtAVertex) {
	const double half = 10.0 * std::numbers::pi / 180.0;
	for (const double degrees : kTurnsDegrees) {
		const Vec2i64				   second{std::llround(3000.0 * std::cos(2.0 * half)), std::llround(3000.0 * std::sin(2.0 * half))};
		const std::vector<WallSegment> segments = turnedSegments({{{0, 0}, {3000, 0}, kStandard}, {{0, 0}, second, kStandard}}, degrees);
		const Prism					   prism = prismOf(segments);
		expectSoundPrism(prism, labelOf("20", degrees));
		// The inner faces meet 0.1 / sin 10 out along the bisector; the inner cap point is where the moved inner faces
		// meet, 0.04 / sin 10 = 0.23 m further from the vertex's inside.
		const double innerFoot = 100.0 / std::sin(half);
		const double innerCap = 60.0 / std::sin(half);
		EXPECT_NEAR(innerFoot - innerCap, 230.3, 0.1);
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({innerCap * std::cos(half), innerCap * std::sin(half)}, degrees), 3.0)) << degrees;
		// The footprint squares the outer side off: two corners there, so more than the four of a mitred corner.
		std::size_t outerEdges = 0;
		for (const InsetLoop& loop : prism.inset.loops) {
			outerEdges = std::max(outerEdges, loop.base.size());
		}
		EXPECT_GE(outerEdges, 7U) << degrees;
		// The wedge between the squared tip and the inner corner is narrower than the two insets, so the cap
		// splits there into one cap a wall.
		EXPECT_TRUE(prism.inset.clipped) << degrees;
		EXPECT_EQ(prism.inset.cap.size(), 2U) << degrees;
	}
}

TEST(InsetOutline, RecedingTipDrops) {
	// A sharp tip squared off 20 mm across, as the footprint squares a sharp corner: moved in 40 mm, the two long
	// sides meet before the tip edge's ends, so the tip recedes past its own length, drops, and its face is the
	// triangle from its base to the point the sides' moved lines meet.
	for (const double degrees : kTurnsDegrees) {
		const std::vector<Vec2i64> tip{
			turned({0, -10}, degrees), turned({3000, -300}, degrees), turned({3000, 300}, degrees), turned({0, 10}, degrees)
		};
		const InsetOutline inset = insetOutline({tip}, {{40, 40, 40, 40}});
		ASSERT_TRUE(inset.simple) << degrees;
		EXPECT_FALSE(inset.clipped) << degrees;
		const InsetLoop& loop = inset.loops.front();
		EXPECT_NE(loop.dropped[3], 0) << degrees;
		EXPECT_EQ(faceFootprint(loop, 3).size(), 3U) << degrees;
		EXPECT_EQ(capRing(loop).size(), 3U) << degrees;
		// Each side closes on the axis by 0.29 / 3 a millimetre along it; moved in, it lies 40 * hypot(1, slope) mm
		// further across, so it meets the axis (40 * hypot(1, slope) - 10) / slope = 0.312 m from the tip.
		const double slope = 290.0 / 3000.0;
		const Point	 meeting = turnedPoint({(40.0 * std::hypot(1.0, slope) - 10.0) / slope, 0.0}, degrees);
		EXPECT_NEAR(static_cast<double>(loop.capFrom[3].x), meeting.x, 3.0) << degrees;
		EXPECT_NEAR(static_cast<double>(loop.capFrom[3].y), meeting.y, 3.0) << degrees;
	}
}

TEST(InsetOutline, ObtuseCorner) {
	const double half = 67.5 * std::numbers::pi / 180.0;
	for (const double degrees : kTurnsDegrees) {
		const Vec2i64				   second{std::llround(3000.0 * std::cos(2.0 * half)), std::llround(3000.0 * std::sin(2.0 * half))};
		const std::vector<WallSegment> segments = turnedSegments({{{0, 0}, {3000, 0}, kStandard}, {{0, 0}, second, kStandard}}, degrees);
		const Prism					   prism = prismOf(segments);
		expectSoundPrism(prism, labelOf("135", degrees));
		// The outer mitre point moves 0.04 / sin 67.5 along the bisector.
		const double apex = 100.0 / std::sin(half);
		const double capPoint = apex - 40.0 / std::sin(half);
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({-capPoint * std::cos(half), -capPoint * std::sin(half)}, degrees), 2.0)) << degrees;
	}
}

TEST(InsetOutline, LightMeetsHeavy) {
	for (const double degrees : kTurnsDegrees) {
		// Straight: the Light cap is 0.045 m off the centreline, the Heavy cap 0.09 m, and the step between them is the
		// Heavy band's exposed end moved 0.06 m into the Heavy band.
		const std::vector<WallSegment> straight =
			turnedSegments({{{-2000, 0}, {0, 0}, kLight}, {{0, 0}, {2000, 0}, kHeavy}}, degrees);
		const Prism run = prismOf(straight);
		expectSoundPrism(run, labelOf("straight", degrees));
		for (const double side : {-1.0, 1.0}) {
			EXPECT_TRUE(capHasPoint(run, turnedPoint({60.0, side * 45.0}, degrees))) << degrees;
			EXPECT_TRUE(capHasPoint(run, turnedPoint({60.0, side * 90.0}, degrees))) << degrees;
		}

		// A corner the Heavy wall owns: the junction's edge in line with the Light wall's outer face takes the Light
		// taper, so the Light cap runs straight into the corner.
		const std::vector<WallSegment> corner =
			turnedSegments({{{0, 0}, {0, 2000}, kHeavy}, {{-2000, 0}, {0, 0}, kLight}}, degrees);
		const Prism bend = prismOf(corner, false);
		expectSoundPrism(bend, labelOf("corner", degrees));
		const Point lineFrom = turnedPoint({-2000.0, -75.0}, degrees);
		const Point lineTo = turnedPoint({0.0, -75.0}, degrees);
		const auto	offLine = [&](const Vec2i64& point) {
			 const double alongX = lineTo.x - lineFrom.x;
			 const double alongY = lineTo.y - lineFrom.y;
			 return std::abs(alongX * (static_cast<double>(point.y) - lineFrom.y) - alongY * (static_cast<double>(point.x) - lineFrom.x)) /
					std::hypot(alongX, alongY);
		};
		std::size_t onOuterFace = 0;
		for (std::size_t loop = 0; loop < bend.loops.size(); ++loop) {
			for (std::size_t edge = 0; edge < bend.loops[loop].size(); ++edge) {
				const RegionEdge& outline = bend.loops[loop][edge];
				if (offLine(outline.from) <= 1.0 && offLine(outline.to) <= 1.0) {
					EXPECT_EQ(bend.tapers[loop][edge], 30) << degrees;
					++onOuterFace;
				}
			}
		}
		EXPECT_GE(onOuterFace, 2U) << "the junction has an edge in line with the Light face, turned " << degrees;
	}
}

TEST(InsetOutline, FreeEndIsAFace) {
	// A wall running north to south: its south end is a face like any other, as wide on the screen as its inset
	// and the lift together (0.04 + 0.2 at the short wall's lift).
	constexpr double kLiftMm = 200.0;
	const Prism		 prism = prismOf({{{0, 0}, {0, 3000}, kStandard}});
	expectSoundPrism(prism, "free end");
	bool found = false;
	for (const InsetLoop& loop : prism.inset.loops) {
		for (std::size_t edge = 0; edge < loop.base.size(); ++edge) {
			const Vec2i64 from = loop.base[edge];
			const Vec2i64 to = loop.base[(edge + 1) % loop.base.size()];
			if (from.y != 3000 || to.y != 3000) {
				continue;
			}
			found = true;
			const Ring face = faceFootprint(loop, edge);
			ASSERT_EQ(face.size(), 4U);
			// On the screen the cap edge rises by the lift: the face runs from y 3000 up to the cap edge at 2960 - 200.
			const double capY = static_cast<double>(loop.capFrom[edge].y) - kLiftMm;
			EXPECT_NEAR(3000.0 - capY, 240.0, 0.5);
		}
	}
	EXPECT_TRUE(found);
}

TEST(InsetOutline, ShortEdgeDrops) {
	// A square with one corner cut by a 14 mm chamfer: moved in 40 mm, the chamfer runs backwards, so it drops and
	// its face is the triangle to where the two sides beside it meet.
	const std::vector<std::vector<Vec2i64>> loops{{{0, 0}, {1000, 0}, {1000, 990}, {990, 1000}, {0, 1000}}};
	const InsetOutline						inset = insetOutline(loops, {{40, 40, 40, 40, 40}});
	ASSERT_TRUE(inset.simple);
	const InsetLoop& loop = inset.loops.front();
	EXPECT_NE(loop.dropped[2], 0);
	EXPECT_EQ(loop.capFrom[2], (Vec2i64{960, 960}));
	EXPECT_EQ(faceFootprint(loop, 2).size(), 3U);
	EXPECT_EQ(capRing(loop).size(), 4U);
}

TEST(WallRegions, SeamsWithoutSlivers) {
	// Two walls in two regions at a corner turned so their rings round the shared corners apart: each region is
	// closed, every seam has its reverse in the other region, and the two regions together are the footprint.
	for (const double degrees : {0.0, 37.0, 13.0}) {
		const std::vector<WallSegment> segments =
			turnedSegments({{{0, 0}, {3000, 0}, kStandard}, {{0, 0}, {1000, 2900}, kHeavy}, {{0, 0}, {-2500, 700}, kLight}}, degrees);
		const WallBands bands = resolveWallBands(segments, kDefaultMiterLimit);
		ASSERT_TRUE(bandsAccepted(bands));
		const std::vector<std::size_t>	 regionOf{0, 1, 1};
		const std::vector<std::uint32_t> rank{2, 1, 1};
		const WallRegionOutlines		 regions = wallRegionOutlines(segments, {}, bands, regionOf, rank);
		ASSERT_EQ(regions.regions.size(), 2U);

		std::vector<RegionEdge> seams[2];
		double regionArea = 0.0;
		for (std::size_t region = 0; region < 2; ++region) {
			for (const std::vector<RegionEdge>& loop : regions.regions[region]) {
				for (std::size_t edge = 0; edge < loop.size(); ++edge) {
					EXPECT_EQ(loop[edge].to, loop[(edge + 1) % loop.size()].from) << "region " << region << " is closed";
					if (loop[edge].kind == RegionEdgeKind::Seam) {
						seams[region].push_back(loop[edge]);
					}
				}
				regionArea += signedAreaDoubled(loopPoints(loop)).toDouble();
			}
		}
		EXPECT_FALSE(seams[0].empty());
		ASSERT_EQ(seams[0].size(), seams[1].size());
		for (const RegionEdge& seam : seams[0]) {
			const bool reversed = std::any_of(seams[1].begin(), seams[1].end(), [&](const RegionEdge& other) {
				return other.from == seam.to && other.to == seam.from;
			});
			EXPECT_TRUE(reversed) << degrees;
		}
		double footprintArea = 0.0;
		const WallPiecesAndOutline whole = wallPiecesAndOutline(segments, {}, bands);
		std::vector<Vec2i64>	   points;
		for (std::size_t edge = 0; edge < whole.outline.size(); ++edge) {
			points.push_back(whole.outline[edge].from);
			if (whole.outline[edge].to == points.front()) {
				footprintArea += signedAreaDoubled(points).toDouble();
				points.clear();
			}
		}
		EXPECT_EQ(regionArea, footprintArea) << degrees;
	}
}

TEST(WallRegions, JunctionGoesToTheGreatestProgress) {
	const std::vector<WallSegment> segments{{{0, 0}, {3000, 0}, kStandard}, {{0, 0}, {0, 3000}, kStandard}};
	const WallBands				   bands = resolveWallBands(segments, kDefaultMiterLimit);
	ASSERT_TRUE(bandsAccepted(bands));
	ASSERT_EQ(bands.junctions.size(), 1U);
	const std::vector<std::size_t> regionOf{0, 1};
	// The taller wall owns its corner, so its cap reaches it.
	EXPECT_EQ(wallRegionOutlines(segments, {}, bands, regionOf, std::vector<std::uint32_t>{3, 7}).junctionOwner.front(), 1U);
	EXPECT_EQ(wallRegionOutlines(segments, {}, bands, regionOf, std::vector<std::uint32_t>{7, 3}).junctionOwner.front(), 0U);
	// Tied, the lowest index.
	const WallRegionOutlines tied = wallRegionOutlines(segments, {}, bands, regionOf, std::vector<std::uint32_t>{5, 5});
	EXPECT_EQ(tied.junctionOwner.front(), 0U);
	double ownerArea = 0.0;
	for (const std::vector<RegionEdge>& loop : tied.regions[0]) {
		ownerArea += signedAreaDoubled(loopPoints(loop)).toDouble();
	}
	EXPECT_EQ(ownerArea, signedAreaDoubled(bands.bands[0]).toDouble() + signedAreaDoubled(bands.junctions[0]).toDouble());
}
