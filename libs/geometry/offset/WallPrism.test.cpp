#include "WallPrism.h"
#include "WallOffset.h"
#include "../boolean/RingBoolean.h"
#include "../core/Vec2i64.h"
#include "../polygon/Polygon.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using namespace geometry;

namespace {

	constexpr std::int64_t kLightHalf = 75;
	constexpr std::int64_t kStandardHalf = 100;
	constexpr std::int64_t kHeavyHalf = 150;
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

	// Each junction to the lowest wall meeting there.
	std::vector<std::size_t> lowestWallAtEachJunction(const WallBands& bands) {
		std::vector<std::size_t> owners;
		for (const std::vector<std::size_t>& meeting : bands.junctionSegments) {
			owners.push_back(*std::min_element(meeting.begin(), meeting.end()));
		}
		return owners;
	}

	// With `lightUntapered`, a Light wall's edges take no taper, as a seam's, a free end's, and a line wall's edge at a
	// standing wall's junction do in the view (walls-with-height 5.3 and 7.5): straight faces beside sloped ones.
	std::vector<std::int64_t> tapersOf(const std::vector<WallSegment>& segments, bool lightUntapered = false) {
		std::vector<std::int64_t> tapers;
		for (const WallSegment& segment : segments) {
			const bool untapered = lightUntapered && segment.halfThicknessMm == kLightHalf;
			tapers.push_back(untapered ? 0 : std::llround(kTaperFraction * static_cast<double>(2 * segment.halfThicknessMm)));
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

	Prism prismOf(const std::vector<WallSegment>& segments, bool join = true, bool lightUntapered = false) {
		Prism prism;
		prism.bands = resolveWallBands(segments, kDefaultMiterLimit);
		EXPECT_TRUE(everyCornerFits(prism.bands));
		if (!everyCornerFits(prism.bands)) {
			return prism;
		}
		const std::vector<std::size_t> regionOf(segments.size(), 0);
		prism.loops = wallRegionOutlines(segments, {}, prism.bands, regionOf, lowestWallAtEachJunction(prism.bands)).regions.front();
		const std::vector<std::int64_t> tapers = tapersOf(segments, lightUntapered);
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

	// A door or window on segment `segment`, its clear width from `fromMm` to `toMm` along the segment from its
	// first end.
	struct TestOpening {
		std::size_t	 segment = 0;
		std::int64_t fromMm = 0;
		std::int64_t toMm = 0;
		std::int64_t openingHalfMm = 0;
		bool		 through = false;
	};

	struct NotchedPrism {
		Prism					  prism;
		std::vector<std::uint8_t> placed;
	};

	// As prismOf, with the openings notched into the outline of the region `regionOf` names 0 (section 5.2): a
	// through opening is cut out of the bands as a gap and its jambs named.
	NotchedPrism notchedPrismOf(
		const std::vector<WallSegment>& segments, const std::vector<TestOpening>& openings, std::vector<std::size_t> regionOf = {}
	) {
		NotchedPrism out;
		Prism&		 prism = out.prism;
		prism.bands = resolveWallBands(segments, kDefaultMiterLimit);
		EXPECT_TRUE(everyCornerFits(prism.bands));
		if (!everyCornerFits(prism.bands)) {
			return out;
		}
		if (regionOf.empty()) {
			regionOf.assign(segments.size(), 0);
		}
		std::vector<std::vector<WallGap>> gaps(segments.size());
		std::vector<OutlineNotch>		  notches;
		for (const TestOpening& opening : openings) {
			const WallSegment& wall = segments[opening.segment];
			const double	   length = std::hypot(static_cast<double>(wall.b.x - wall.a.x), static_cast<double>(wall.b.y - wall.a.y));
			const auto		   along = [&](std::int64_t distanceMm) {
				const double fraction = static_cast<double>(distanceMm) / length;
				return Vec2i64{
					std::llround(static_cast<double>(wall.a.x) + static_cast<double>(wall.b.x - wall.a.x) * fraction),
					std::llround(static_cast<double>(wall.a.y) + static_cast<double>(wall.b.y - wall.a.y) * fraction)
				};
			};
			if (opening.through) {
				gaps[opening.segment].push_back({opening.fromMm, opening.toMm});
			}
			notches.push_back(
				{.segment = opening.segment,
				 .from = along(opening.fromMm),
				 .to = along(opening.toMm),
				 .wallHalfMm = wall.halfThicknessMm,
				 .openingHalfMm = opening.openingHalfMm,
				 .through = opening.through}
			);
		}
		const NotchedOutline notched =
			notchOutline(wallRegionOutlines(segments, gaps, prism.bands, regionOf, lowestWallAtEachJunction(prism.bands)).regions.front(), notches);
		prism.loops = notched.loops;
		out.placed = notched.placed;
		prism.tapers = edgeTapersMm(segments, prism.bands, prism.loops, tapersOf(segments));
		std::vector<std::vector<Vec2i64>> points;
		for (std::size_t loop = 0; loop < prism.loops.size(); ++loop) {
			joinCollinearEdges(prism.loops[loop], prism.tapers[loop]);
			points.push_back(loopPoints(prism.loops[loop]));
		}
		prism.inset = insetOutline(points, prism.tapers);
		return out;
	}

	// The loop edges of one kind that name notch `notch`.
	std::vector<RegionEdge> notchEdges(const Prism& prism, RegionEdgeKind kind, std::size_t notch) {
		std::vector<RegionEdge> edges;
		for (const std::vector<RegionEdge>& loop : prism.loops) {
			for (const RegionEdge& edge : loop) {
				if (edge.kind == kind && edge.notch == notch) {
					edges.push_back(edge);
				}
			}
		}
		return edges;
	}

	bool loopsHavePoint(const Prism& prism, Point expected, double toleranceMm = 1.5) {
		for (const InsetLoop& loop : prism.inset.loops) {
			for (const Vec2i64& point : loop.base) {
				if (std::hypot(static_cast<double>(point.x) - expected.x, static_cast<double>(point.y) - expected.y) <= toleranceMm) {
					return true;
				}
			}
		}
		return false;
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

	Ring inMicrometres(Ring ring) {
		for (Vec2i64& point : ring) {
			point = {point.x * 1000, point.y * 1000};
		}
		return ring;
	}

	// Each piece of a region in micrometres must be a sliver under a millimetre thick: the rounding of a cut point
	// to the millimetre leaves those along a long edge, and anything thicker is a real hole or a piece drawn twice.
	void expectOnlySlivers(const std::vector<RegionPolygon>& region, const std::string& what) {
		for (const RegionPolygon& piece : region) {
			double doubled = signedAreaDoubled(piece.outer).toDouble();
			double perimeter = 0.0;
			const auto addPerimeter = [&](const Ring& ring) {
				for (std::size_t index = 0; index < ring.size(); ++index) {
					const Vec2i64 along = ring[(index + 1) % ring.size()] - ring[index];
					perimeter += std::hypot(static_cast<double>(along.x), static_cast<double>(along.y));
				}
			};
			addPerimeter(piece.outer);
			for (const Ring& hole : piece.holes) {
				doubled += signedAreaDoubled(hole).toDouble();
				addPerimeter(hole);
			}
			const double areaSquareMm = doubled / 2.0 / 1e6;
			const double thicknessMm = perimeter > 0.0 ? doubled / perimeter / 1000.0 : 0.0;
			EXPECT_LT(thicknessMm, 1.0) << what << ": " << areaSquareMm << " square mm, " << thicknessMm << " mm thick";
		}
	}

	// The pieces the view draws, in micrometres: the cap as one group, then each face on an edge with an inset.
	std::vector<std::vector<Ring>> drawnPieces(const Prism& prism) {
		std::vector<std::vector<Ring>> pieces(1);
		for (const Ring& cap : prism.inset.cap) {
			pieces.front().push_back(inMicrometres(cap));
		}
		for (std::size_t loopIndex = 0; loopIndex < prism.inset.faces.size(); ++loopIndex) {
			for (std::size_t edge = 0; edge < prism.inset.faces[loopIndex].size(); ++edge) {
				if (prism.tapers[loopIndex][edge] <= 0) {
					continue;
				}
				std::vector<Ring> scaled;
				for (const Ring& ring : prism.inset.faces[loopIndex][edge]) {
					scaled.push_back(inMicrometres(ring));
				}
				if (!scaled.empty()) {
					pieces.push_back(std::move(scaled));
				}
			}
		}
		return pieces;
	}

	std::vector<Ring> footprintInMicrometres(const Prism& prism) {
		std::vector<Ring> footprint;
		for (const InsetLoop& loop : prism.inset.loops) {
			footprint.push_back(inMicrometres(loop.base));
		}
		return footprint;
	}

	// How far `point` lies off the line through `from` and `to`, in millimetres.
	double offLine(const Vec2i64& from, const Vec2i64& to, const Vec2i64& point) {
		const Point	 along{static_cast<double>(to.x - from.x), static_cast<double>(to.y - from.y)};
		const Point	 offset{static_cast<double>(point.x - from.x), static_cast<double>(point.y - from.y)};
		const double length = std::hypot(along.x, along.y);
		return length > 0.0 ? std::abs(along.x * offset.y - along.y * offset.x) / length : std::hypot(offset.x, offset.y);
	}

	// How much of an edge with no inset its straight face stands on, in millimetres: the ground stretches of its rings.
	double uprightGroundMm(const std::vector<std::vector<RaisedPoint>>& upright) {
		double length = 0.0;
		for (const std::vector<RaisedPoint>& ring : upright) {
			if (ring.size() >= 2 && ring[0].raise == 0.0 && ring[1].raise == 0.0) {
				length += std::hypot(static_cast<double>(ring[1].point.x - ring[0].point.x), static_cast<double>(ring[1].point.y - ring[0].point.y));
			}
		}
		return length;
	}

	// The footprint's area no drawn piece covers, in square millimetres.
	double uncoveredSquareMm(const Prism& prism) {
		double doubled = 0.0;
		for (const RegionPolygon& piece : regionOfFills({footprintInMicrometres(prism)}, drawnPieces(prism))) {
			doubled += signedAreaDoubled(piece.outer).toDouble();
			for (const Ring& hole : piece.holes) {
				doubled += signedAreaDoubled(hole).toDouble();
			}
		}
		return doubled / 2.0 / 1e6;
	}

	// What every case holds, counting only the faces with ground of their own (an edge with no inset has none): each cap ring
	// simple with positive area and each face simple with positive area. Unclipped,
	// each face is convex, neighbouring faces share their base-to-cap edge exactly, and the faces and the cap tile the
	// footprint; clipped, the cap and every face lie inside the footprint.
	void expectSoundPrism(const Prism& prism, const std::string& label) {
		ASSERT_TRUE(prism.inset.simple) << label << describe(prism);
		double				footprintArea = 0.0;
		double				capArea = 0.0;
		double				faceArea = 0.0;
		// Every face the inset makes, drawn or not: unclipped, they and the cap tile the footprint exactly, to the square
		// millimetre. A face on an edge with no inset is a rounding sliver there, and the cap need not cover it.
		double				insetFaceArea = 0.0;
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
		EXPECT_FALSE(inset.cap.empty()) << label;
		// Clipping changes only what the cap's crossing reaches: each piece of a clipped cap is part of the cap rings' own
		// positive fill inside the footprint, never a leftover elsewhere that the faces' cuts left behind.
		if (inset.clipped) {
			std::vector<Ring> capRings;
			std::vector<Ring> footprint;
			for (const InsetLoop& loop : inset.loops) {
				capRings.push_back(capRing(loop));
				footprint.push_back(loop.base);
			}
			const std::vector<RegionPolygon> ownFill = regionOfFills({capRings, footprint}, {}, FillRule::Positive);
			std::vector<Ring> ownRings;
			for (const RegionPolygon& piece : ownFill) {
				ownRings.push_back(piece.outer);
				ownRings.insert(ownRings.end(), piece.holes.begin(), piece.holes.end());
			}
			for (const Ring& cap : inset.cap) {
				if (signedAreaDoubled(cap).sign() > 0) {
					EXPECT_FALSE(regionOfFills({{cap}, ownRings}, {}, FillRule::Positive).empty())
						<< label << ": a cap piece of " << signedAreaDoubled(cap).toDouble() / 2.0 << " square mm the cap rings never reach" << describe(prism);
				}
			}
		}
		for (const Ring& cap : inset.cap) {
			EXPECT_TRUE(isSimple(cap).pass) << label << describe(prism);
			EXPECT_NE(signedAreaDoubled(cap).sign(), 0) << label << describe(prism);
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
					insetFaceArea += signedAreaDoubled(face).toDouble();
				}
				const std::vector<Ring> none;
				for (const Ring& face : prism.tapers[loopIndex][edge] > 0 ? inset.faces[loopIndex][edge] : none) {
					EXPECT_TRUE(isSimple(face).pass) << label << " face " << edge;
					EXPECT_GT(signedAreaDoubled(face).sign(), 0) << label << " face " << edge << describe(prism);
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
				// Only an edge with no inset has a face that stands straight, and that face lies on the edge's line (a
				// dropped edge's runs to the one point its neighbours meet at), between the ground and the cap's height.
				const std::vector<std::vector<RaisedPoint>>& upright = inset.upright[loopIndex][edge];
				if (prism.tapers[loopIndex][edge] > 0) {
					EXPECT_TRUE(upright.empty()) << label << " edge " << edge;
				}
				for (const std::vector<RaisedPoint>& ring : upright) {
					EXPECT_GE(ring.size(), 3U) << label << " edge " << edge;
					for (const RaisedPoint& raised : ring) {
						EXPECT_GE(raised.raise, 0.0) << label << " edge " << edge;
						EXPECT_LE(raised.raise, 1.0) << label << " edge " << edge;
						if (loop.dropped[edge] == 0) {
							EXPECT_LE(offLine(loop.base[edge], loop.base[(edge + 1) % count], raised.point), 2.0) << label << " edge " << edge << describe(prism);
						}
					}
				}
			}
		}
		EXPECT_GT(capArea, 0.0) << label;
		if (inset.clipped) {
			EXPECT_LT(capArea, footprintArea) << label;
		} else {
			EXPECT_EQ(capArea + insetFaceArea, footprintArea) << label;
		}

		// Clipped or not, the cap and the faces tile the footprint, holes included: nothing of it uncovered, nothing drawn
		// twice, nothing past it. Measured in micrometres, so the booleans' own millimetre simplification hides nothing.
		const std::vector<std::vector<Ring>> pieces = drawnPieces(prism);
		const std::vector<Ring>				 footprint = footprintInMicrometres(prism);
		expectOnlySlivers(regionOfFills({footprint}, pieces), label + " uncovered");
		for (const std::vector<Ring>& piece : pieces) {
			expectOnlySlivers(regionOfFills({piece}, {footprint}), label + " past the footprint");
		}
		for (std::size_t first = 0; first < pieces.size(); ++first) {
			for (std::size_t second = first + 1; second < pieces.size(); ++second) {
				expectOnlySlivers(regionOfFills({pieces[first], pieces[second]}, {}), label + " drawn twice");
			}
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
			turnedSegments({{{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, {0, 3000}, kStandardHalf}}, degrees);
		const Prism prism = prismOf(segments);
		expectSoundPrism(prism, labelOf("L", degrees));
		// The outer corner is at (-100, -100); its cap point is 0.04 m in from each face, 0.057 m along the bisector.
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({-60.0, -60.0}, degrees))) << degrees;
		// The inner corner at (100, 100) takes the moved lines' meeting point.
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({60.0, 60.0}, degrees))) << degrees;
	}
}

TEST(InsetOutline, TJunction) {
	for (const double degrees : kTurnsDegrees) {
		const std::vector<WallSegment> segments = turnedSegments(
			{{{-3000, 0}, {0, 0}, kStandardHalf}, {{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, {0, 3000}, kStandardHalf}}, degrees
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
		const std::vector<WallSegment> segments = turnedSegments({{{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, second, kStandardHalf}}, degrees);
		const Prism					   prism = prismOf(segments);
		expectSoundPrism(prism, labelOf("30", degrees));
		// The outer apex is 0.1 / sin 15 behind the vertex on the bisector; its cap point 0.04 / sin 15 = 0.155 m in from it.
		const double apex = 100.0 / std::sin(half);
		const double capPoint = apex - 40.0 / std::sin(half);
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({-capPoint * std::cos(half), -capPoint * std::sin(half)}, degrees), 2.5)) << degrees;
	}
}

TEST(InsetOutline, TwentyDegreeCornerAtAVertex) {
	// The validator holds a drawn chain's own corners to 30 degrees, but a wall started at an existing vertex meets the
	// walls already there at any angle.
	const double half = 10.0 * std::numbers::pi / 180.0;
	for (const double degrees : kTurnsDegrees) {
		const Vec2i64				   second{std::llround(3000.0 * std::cos(2.0 * half)), std::llround(3000.0 * std::sin(2.0 * half))};
		const std::vector<WallSegment> segments = turnedSegments({{{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, second, kStandardHalf}}, degrees);
		const Prism					   prism = prismOf(segments);
		expectSoundPrism(prism, labelOf("20", degrees));
		// The inner faces meet 0.1 / sin 10 out along the bisector; the inner cap point is where the moved inner faces
		// meet, 0.06 / sin 10 = 0.35 m from the vertex (0.04 / sin 10 = 0.23 m short of the footprint's inner corner).
		const double innerCap = 60.0 / std::sin(half);
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({innerCap * std::cos(half), innerCap * std::sin(half)}, degrees), 3.0)) << degrees;
		// The footprint squares the outer side off: two corners there, so more than the four of a mitred corner.
		std::size_t outerEdges = 0;
		for (const InsetLoop& loop : prism.inset.loops) {
			outerEdges = std::max(outerEdges, loop.base.size());
		}
		EXPECT_GE(outerEdges, 7U) << degrees;
		// The wedge between the squared tip and the inner corner is narrower than the two insets, so the cap splits there
		// into one cap a wall.
		EXPECT_TRUE(prism.inset.clipped) << degrees;
		std::vector<double> capAreas;
		for (const Ring& cap : prism.inset.cap) {
			capAreas.push_back(signedAreaDoubled(cap).toDouble() / 2.0);
		}
		std::sort(capAreas.rbegin(), capAreas.rend());
		// Each wall's cap and nothing else: the cuts' rounding leaves no cap of its own.
		ASSERT_EQ(capAreas.size(), 2U) << degrees;
		EXPECT_GT(capAreas[1], 280000.0) << degrees;
		// The new wall 0.7 m long, its inner side clear of the run for 0.12 m (the bands refuse one too short to clear
		// it): its free end, which has no taper, lies within the clipped wedge's reach.
		const Vec2i64 shortEnd{std::llround(700.0 * std::cos(2.0 * half)), std::llround(700.0 * std::sin(2.0 * half))};
		const Prism	  shortWall = prismOf(turnedSegments({{{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, shortEnd, kStandardHalf}}, degrees));
		expectSoundPrism(shortWall, labelOf("20, 0.7 m", degrees));
		EXPECT_TRUE(shortWall.inset.clipped) << degrees;
	}
}

TEST(InsetOutline, UntaperedLightAtTwentyDegreesToHeavy) {
	// A Light wall started at a Heavy run's end at 20 degrees, with no taper: its edges take no inset and no ground, so
	// the clipped cap covers everything of the Light wall the Heavy faces do not, and each of its two long sides stands
	// straight under that cap along all but the join's last 0.3 m.
	const double radians = 20.0 * std::numbers::pi / 180.0;
	for (const double degrees : kTurnsDegrees) {
		const Vec2i64				   light{std::llround(3000.0 * std::cos(radians)), std::llround(3000.0 * std::sin(radians))};
		const std::vector<WallSegment> segments = turnedSegments({{{0, 0}, {3000, 0}, kHeavyHalf}, {{0, 0}, light, kLightHalf}}, degrees);
		const Prism					   prism = prismOf(segments, true, true);
		EXPECT_TRUE(prism.inset.clipped) << degrees;
		expectSoundPrism(prism, labelOf("untapered Light at 20 to Heavy", degrees));
		// Its zero-inset edges' slivers fall to the cap, so nothing is left bare but the rounding along the clip's cuts.
		EXPECT_LT(uncoveredSquareMm(prism), 50.0) << degrees;
		std::size_t longSides = 0;
		for (std::size_t loop = 0; loop < prism.inset.loops.size(); ++loop) {
			const std::vector<Vec2i64>& base = prism.inset.loops[loop].base;
			for (std::size_t edge = 0; edge < base.size(); ++edge) {
				const Vec2i64 along = base[(edge + 1) % base.size()] - base[edge];
				const double  length = std::hypot(static_cast<double>(along.x), static_cast<double>(along.y));
				if (prism.tapers[loop][edge] > 0 || length < 1000.0) {
					continue;
				}
				++longSides;
				// No stretch of the side is stood on twice: a cap ring's spike along it counts for nothing.
				const double stands = uprightGroundMm(prism.inset.upright[loop][edge]);
				EXPECT_GT(stands, length - 300.0) << degrees << " edge " << edge << describe(prism);
				EXPECT_LT(stands, length + 1.0) << degrees << " edge " << edge << describe(prism);
			}
		}
		EXPECT_EQ(longSides, 2U) << degrees;
	}
}

TEST(InsetOutline, TwentyDegreeStemOffARun) {
	// A wall T-joined into a run at 20 degrees: the wedge between the stem and the run is clipped as a corner's is.
	const double radians = 20.0 * std::numbers::pi / 180.0;
	for (const double degrees : kTurnsDegrees) {
		const Vec2i64				   stem{std::llround(3000.0 * std::cos(radians)), std::llround(3000.0 * std::sin(radians))};
		const std::vector<WallSegment> segments = turnedSegments(
			{{{-3000, 0}, {0, 0}, kStandardHalf}, {{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, stem, kStandardHalf}}, degrees
		);
		const Prism prism = prismOf(segments);
		expectSoundPrism(prism, labelOf("20 stem", degrees));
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
		const std::vector<WallSegment> segments = turnedSegments({{{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, second, kStandardHalf}}, degrees);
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
			turnedSegments({{{-2000, 0}, {0, 0}, kLightHalf}, {{0, 0}, {2000, 0}, kHeavyHalf}}, degrees);
		const Prism run = prismOf(straight);
		expectSoundPrism(run, labelOf("straight", degrees));
		for (const double side : {-1.0, 1.0}) {
			EXPECT_TRUE(capHasPoint(run, turnedPoint({60.0, side * 45.0}, degrees))) << degrees;
			EXPECT_TRUE(capHasPoint(run, turnedPoint({60.0, side * 90.0}, degrees))) << degrees;
		}

		// A corner the Heavy wall owns: the junction's edge in line with the Light wall's outer face takes the Light
		// taper, so the Light cap runs straight into the corner.
		const std::vector<WallSegment> corner =
			turnedSegments({{{0, 0}, {0, 2000}, kHeavyHalf}, {{-2000, 0}, {0, 0}, kLightHalf}}, degrees);
		const Prism bend = prismOf(corner, false);
		expectSoundPrism(bend, labelOf("corner", degrees));
		// Each edge lying on a line (both ends within a millimetre of it) takes `taper`; returns how many do.
		const auto tapersOnLine = [&](Point from, Point to, std::int64_t taper) {
			const Point lineFrom = turnedPoint(from, degrees);
			const Point lineTo = turnedPoint(to, degrees);
			const auto	offLine = [&](const Vec2i64& point) {
				 const double alongX = lineTo.x - lineFrom.x;
				 const double alongY = lineTo.y - lineFrom.y;
				 return std::abs(alongX * (static_cast<double>(point.y) - lineFrom.y) - alongY * (static_cast<double>(point.x) - lineFrom.x)) /
						std::hypot(alongX, alongY);
			};
			std::size_t onLine = 0;
			for (std::size_t loop = 0; loop < bend.loops.size(); ++loop) {
				for (std::size_t edge = 0; edge < bend.loops[loop].size(); ++edge) {
					const RegionEdge& outline = bend.loops[loop][edge];
					if (offLine(outline.from) <= 1.0 && offLine(outline.to) <= 1.0) {
						EXPECT_EQ(bend.tapers[loop][edge], taper) << degrees;
						++onLine;
					}
				}
			}
			return onLine;
		};
		EXPECT_GE(tapersOnLine({-2000.0, -75.0}, {0.0, -75.0}, 30), 2U) << "the junction has an edge in line with the Light face, turned " << degrees;
		// The Heavy wall's faces take its own 60 mm.
		EXPECT_GE(tapersOnLine({150.0, 0.0}, {150.0, 2000.0}, 60), 1U) << degrees;
		EXPECT_GE(tapersOnLine({-150.0, 0.0}, {-150.0, 2000.0}, 60), 1U) << degrees;
		// The outer corner (150, -75) caps 60 in from the Heavy face and 30 in from the Light one; the inner corner
		// (-150, 75) the same way.
		EXPECT_TRUE(capHasPoint(bend, turnedPoint({90.0, -45.0}, degrees))) << degrees << describe(bend);
		EXPECT_TRUE(capHasPoint(bend, turnedPoint({-90.0, 45.0}, degrees))) << degrees << describe(bend);
	}
}

TEST(InsetOutline, FreeEndStandsSquare) {
	// A wall tapers across its thickness and not along its length. Running east to west, north to south, and at 37
	// degrees, a Standard wall's two ends have no taper and its two long sides keep theirs, 0.04 m: the cap runs the
	// wall's whole length, 0.12 m wide, and each end's face stands straight on the end's own line.
	for (const double degrees : {0.0, 90.0, 37.0}) {
		const Prism prism = prismOf(turnedSegments({{{0, 0}, {3000, 0}, kStandardHalf}}, degrees));
		expectSoundPrism(prism, labelOf("free end", degrees));
		ASSERT_EQ(prism.inset.loops.size(), 1U) << degrees;
		const InsetLoop& loop = prism.inset.loops.front();
		std::size_t		 ends = 0;
		std::size_t		 sides = 0;
		for (std::size_t edge = 0; edge < loop.base.size(); ++edge) {
			const Vec2i64& from = loop.base[edge];
			const Vec2i64& to = loop.base[(edge + 1) % loop.base.size()];
			const Vec2i64  along = to - from;
			if (std::hypot(static_cast<double>(along.x), static_cast<double>(along.y)) > 1000.0) {
				++sides;
				EXPECT_EQ(prism.tapers.front()[edge], 40) << degrees << " edge " << edge;
				EXPECT_TRUE(prism.inset.upright.front()[edge].empty()) << degrees << " edge " << edge;
				continue;
			}
			++ends;
			EXPECT_EQ(prism.tapers.front()[edge], 0) << degrees << " edge " << edge;
			// The cap reaches the end: its two points there lie on the end's line, 0.04 m in from each long side.
			EXPECT_LE(offLine(from, to, loop.capFrom[edge]), 1.0) << degrees << " edge " << edge;
			EXPECT_LE(offLine(from, to, loop.capTo[edge]), 1.0) << degrees << " edge " << edge;
			const Vec2i64 across = loop.capTo[edge] - loop.capFrom[edge];
			EXPECT_NEAR(std::hypot(static_cast<double>(across.x), static_cast<double>(across.y)), 120.0, 1.5) << degrees << " edge " << edge;
			const std::vector<std::vector<RaisedPoint>>& upright = prism.inset.upright.front()[edge];
			ASSERT_EQ(upright.size(), 1U) << degrees << " edge " << edge;
			EXPECT_NEAR(uprightGroundMm(upright), 200.0, 1.5) << degrees << " edge " << edge;
		}
		EXPECT_EQ(ends, 2U) << degrees;
		EXPECT_EQ(sides, 2U) << degrees;
	}
}

// A seam carries on the line of the face beside it where a lower wall joins a taller one's side, and has no inset. On
// a wall at an angle each corner is on a whole millimetre, so the two are a hair off one line: here by 0.05 degrees,
// which would put the meeting of the seam's line and the face's, moved 25 mm in, 27 m along the wall. The face keeps
// its inset from end to end, and the seam's cap edge stays on the seam and ends at the face's foot.
TEST(InsetOutline, ASeamInLineWithAFaceAtAnAngleLeavesTheFacesInset) {
	// A wall 0.3 m thick at 301.3 degrees, the last 0.3 m of its south-east side a seam.
	const std::vector<Vec2i64>		loop{{1872, -1078}, {4548, -5478}, {4804, -5322}, {4648, -5066}, {2128, -922}};
	const std::vector<std::int64_t> insets{10, 10, 0, 25, 0};
	const InsetOutline				outline = insetOutline({loop}, {insets});
	ASSERT_TRUE(outline.simple);
	EXPECT_FALSE(outline.clipped);
	ASSERT_EQ(outline.loops.size(), 1U);
	const InsetLoop& inset = outline.loops.front();
	EXPECT_NEAR(offLine(loop[3], loop[4], inset.capFrom[3]), 25.0, 1.0);
	EXPECT_NEAR(offLine(loop[3], loop[4], inset.capTo[3]), 25.0, 1.0);
	// The junction's far end is 10 mm in, so the seam's cap edge starts that far along the seam.
	EXPECT_LE(offLine(loop[2], loop[3], inset.capFrom[2]), 1.0);
	EXPECT_EQ(inset.capTo[2], loop[3]);
	EXPECT_EQ(inset.dropped[2], 0U);
	EXPECT_EQ(inset.dropped[3], 0U);
}

TEST(InsetOutline, EveryJoinTheToolMakesDraws) {
	// Every way two walls meet that the drawing tools and the dev verbs can make: a corner and a wall started at an
	// existing corner's vertex from 10 to 175 degrees, and a stem T-joined into a run on either side from 10 to 170 (its
	// angle with the run's other half from 170 to 10), at every pair of presets. Each insets to a drawable prism, clipped where a wedge is narrower than its insets.
	const std::array<std::int64_t, 3> halves{kLightHalf, kStandardHalf, kHeavyHalf};
	for (const double degrees : kTurnsDegrees) {
		for (int angle = 10; angle <= 175; angle += 5) {
			const double  radians = angle * std::numbers::pi / 180.0;
			const Vec2i64 second{std::llround(3000.0 * std::cos(radians)), std::llround(3000.0 * std::sin(radians))};
			const Vec2i64 below{second.x, -second.y};
			for (const std::int64_t first : halves) {
				for (const std::int64_t other : halves) {
					const std::string label =
						labelOf("", degrees) + " at " + std::to_string(angle) + " " + std::to_string(first) + "/" + std::to_string(other);
					expectSoundPrism(prismOf(turnedSegments({{{0, 0}, {3000, 0}, first}, {{0, 0}, second, other}}, degrees)), "corner" + label);
					if (first == kLightHalf || other == kLightHalf) {
						expectSoundPrism(
							prismOf(turnedSegments({{{0, 0}, {3000, 0}, first}, {{0, 0}, second, other}}, degrees), true, true),
							"corner, untapered Light," + label
						);
					}
					// A stem past 170 degrees makes under 10 with the run's other half, a corner swept from the other side.
					for (const Vec2i64& stem : angle <= 170 ? std::vector<Vec2i64>{second, below} : std::vector<Vec2i64>{}) {
						expectSoundPrism(
							prismOf(turnedSegments({{{-3000, 0}, {0, 0}, first}, {{0, 0}, {3000, 0}, first}, {{0, 0}, stem, other}}, degrees)),
							(stem == second ? "stem above" : "stem below") + label
						);
					}
					expectSoundPrism(
						prismOf(turnedSegments({{{0, 0}, {3000, 0}, first}, {{0, 0}, {0, -3000}, first}, {{0, 0}, second, other}}, degrees)),
						"started at a corner" + label
					);
				}
			}
		}
	}
}

TEST(InsetOutline, ChamferBesideAReflexCornerInARoom) {
	// A closed 4 by 3 m room: its inside loop runs clockwise. One inside corner cut by a 14 mm chamfer (10 mm along
	// each side) is a short edge between two corners the wall wraps round; moved 40 mm into the wall it grows, and the
	// loop stays sound.
	const Prism room = prismOf({{{0, 0}, {4000, 0}, kStandardHalf},
								{{4000, 0}, {4000, 3000}, kStandardHalf},
								{{4000, 3000}, {0, 3000}, kStandardHalf},
								{{0, 3000}, {0, 0}, kStandardHalf}});
	ASSERT_EQ(room.loops.size(), 2U);
	std::vector<std::vector<Vec2i64>> points;
	for (const std::vector<RegionEdge>& loop : room.loops) {
		points.push_back(loopPoints(loop));
	}
	const std::size_t inner = signedAreaDoubled(points[0]).sign() < 0 ? 0 : 1;
	ASSERT_LT(signedAreaDoubled(points[inner]).sign(), 0) << "the inside loop runs clockwise";
	const auto corner = std::find(points[inner].begin(), points[inner].end(), Vec2i64{100, 100});
	ASSERT_NE(corner, points[inner].end());
	const std::size_t		   at = static_cast<std::size_t>(corner - points[inner].begin());
	const Vec2i64			   cornerPoint = *corner;
	const Vec2i64			   previous = points[inner][(at + points[inner].size() - 1) % points[inner].size()];
	const Vec2i64			   next = points[inner][(at + 1) % points[inner].size()];
	const auto				   toward = [](Vec2i64 from, Vec2i64 to) {
		  return Vec2i64{from.x + (to.x > from.x ? 10 : to.x < from.x ? -10 : 0), from.y + (to.y > from.y ? 10 : to.y < from.y ? -10 : 0)};
	};
	points[inner][at] = toward(cornerPoint, next);
	points[inner].insert(points[inner].begin() + static_cast<std::ptrdiff_t>(at), toward(cornerPoint, previous));

	Prism chamfered;
	for (const std::vector<Vec2i64>& loop : points) {
		chamfered.tapers.emplace_back(loop.size(), 40);
	}
	chamfered.inset = insetOutline(points, chamfered.tapers);
	expectSoundPrism(chamfered, "chamfered room");
	const InsetLoop& loop = chamfered.inset.loops[inner];
	EXPECT_EQ(loop.dropped[at], 0) << describe(chamfered);
	// The chamfer lies on x + y = 210; moved 40 mm into the wall it is x + y = 210 - 40 * sqrt 2 = 153.4, and it meets the
	// sides' moved lines, y = 60 and x = 60, at (93, 60) and (60, 93).
	const std::array<Vec2i64, 2> capEnds{loop.capFrom[at], loop.capTo[at]};
	EXPECT_NE(std::find(capEnds.begin(), capEnds.end(), Vec2i64{93, 60}), capEnds.end()) << describe(chamfered);
	EXPECT_NE(std::find(capEnds.begin(), capEnds.end(), Vec2i64{60, 93}), capEnds.end()) << describe(chamfered);
}

TEST(InsetOutline, DoorBesideACorner) {
	// A Regular door as near an L's corner as the validator lets it sit: 0.3 m from the band's trimmed end, which is
	// the inner corner at x = 100.
	for (const double degrees : kTurnsDegrees) {
		const std::vector<WallSegment> segments =
			turnedSegments({{{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, {0, 3000}, kStandardHalf}}, degrees);
		const NotchedPrism notched = notchedPrismOf(segments, {{.segment = 0, .fromMm = 400, .toMm = 1300, .openingHalfMm = 40}});
		ASSERT_EQ(notched.placed, (std::vector<std::uint8_t>{1})) << degrees;
		expectSoundPrism(notched.prism, labelOf("door beside a corner", degrees));
		// The corner's own cap points stand, and the notch's beside them: the jamb nearer the corner leans toward it.
		EXPECT_TRUE(capHasPoint(notched.prism, turnedPoint({60.0, 60.0}, degrees))) << degrees;
		EXPECT_TRUE(capHasPoint(notched.prism, turnedPoint({360.0, 40.0}, degrees))) << degrees;
		EXPECT_TRUE(capHasPoint(notched.prism, turnedPoint({360.0, -40.0}, degrees))) << degrees;
	}
}

TEST(WallNotch, StepsInOnBothFaces) {
	for (const double degrees : kTurnsDegrees) {
		const std::vector<WallSegment> segments = turnedSegments({{{0, 0}, {4000, 0}, kStandardHalf}}, degrees);
		const NotchedPrism notched = notchedPrismOf(segments, {{.segment = 0, .fromMm = 1500, .toMm = 2400, .openingHalfMm = 40}});
		const Prism&	   prism = notched.prism;
		ASSERT_EQ(notched.placed, (std::vector<std::uint8_t>{1})) << degrees;
		expectSoundPrism(prism, labelOf("notch", degrees));
		// On each face the outline steps 0.06 m in, from the wall's 0.1 m to the door's 0.04 m, over the clear width.
		for (const double side : {1.0, -1.0}) {
			for (const double along : {1500.0, 2400.0}) {
				EXPECT_TRUE(loopsHavePoint(prism, turnedPoint({along, side * 100.0}, degrees))) << degrees;
				EXPECT_TRUE(loopsHavePoint(prism, turnedPoint({along, side * 40.0}, degrees))) << degrees;
			}
			// The jambs lean back with the wall's 0.04 m taper, so the cap's notch is 0.04 m wider at each end, and
			// 0.02 m deep: from the cap's edge at 0.06 m to the leaf at 0.04 m.
			for (const double along : {1460.0, 2440.0}) {
				EXPECT_TRUE(capHasPoint(prism, turnedPoint({along, side * 60.0}, degrees))) << degrees;
				EXPECT_TRUE(capHasPoint(prism, turnedPoint({along, side * 40.0}, degrees))) << degrees;
			}
		}
		EXPECT_EQ(notchEdges(prism, RegionEdgeKind::Jamb, 0).size(), 4U);
		EXPECT_EQ(notchEdges(prism, RegionEdgeKind::Leaf, 0).size(), 2U);
	}
}

TEST(WallNotch, LeafIsARectangle) {
	const std::vector<WallSegment> segments{{{0, 0}, {4000, 0}, kStandardHalf}};
	const NotchedPrism notched = notchedPrismOf(segments, {{.segment = 0, .fromMm = 1500, .toMm = 2400, .openingHalfMm = 40}});
	const Prism&	   prism = notched.prism;
	ASSERT_TRUE(prism.inset.simple);
	std::size_t leaves = 0;
	for (std::size_t loop = 0; loop < prism.loops.size(); ++loop) {
		const std::size_t count = prism.loops[loop].size();
		for (std::size_t edge = 0; edge < count; ++edge) {
			if (prism.loops[loop][edge].kind != RegionEdgeKind::Leaf) {
				continue;
			}
			++leaves;
			// The leaf stands straight on the clear width: no taper, and its base runs jamb to jamb.
			const InsetLoop& inset = prism.inset.loops[loop];
			EXPECT_EQ(prism.tapers[loop][edge], 0);
			EXPECT_EQ(std::abs(inset.base[(edge + 1) % count].x - inset.base[edge].x), 900);
			EXPECT_EQ(std::abs(inset.base[edge].y), 40);
			EXPECT_TRUE(faceFootprint(inset, edge).empty());
			// The cap's edge over it runs 0.04 m past the clear width at each end, under the leaning jambs, whose
			// faces take that ground: each jamb's face reaches from the clear width's end to the cap edge's.
			EXPECT_EQ(std::abs(inset.capTo[edge].x - inset.capFrom[edge].x), 980);
			for (const std::size_t jamb : {(edge + count - 1) % count, (edge + 1) % count}) {
				EXPECT_EQ(prism.loops[loop][jamb].kind, RegionEdgeKind::Jamb);
				EXPECT_EQ(prism.tapers[loop][jamb], 40);
				const Ring face = faceFootprint(inset, jamb);
				ASSERT_EQ(face.size(), 4U);
				// 0.06 m deep at the ground and 0.02 m at the cap, 0.04 m across: 1600 square mm.
				EXPECT_DOUBLE_EQ(std::abs(signedAreaDoubled(face).toDouble()) / 2.0, 1600.0);
			}
		}
	}
	EXPECT_EQ(leaves, 2U);
}

TEST(WallNotch, FlushOpeningAddsNothing) {
	const std::vector<WallSegment> segments{{{0, 0}, {4000, 0}, kStandardHalf}};
	const Prism		   whole = prismOf(segments);
	const NotchedPrism notched = notchedPrismOf(segments, {{.segment = 0, .fromMm = 1500, .toMm = 2400, .openingHalfMm = kStandardHalf}});
	EXPECT_EQ(notched.placed, (std::vector<std::uint8_t>{0}));
	ASSERT_EQ(notched.prism.loops.size(), whole.loops.size());
	for (std::size_t loop = 0; loop < whole.loops.size(); ++loop) {
		EXPECT_EQ(loopPoints(notched.prism.loops[loop]), loopPoints(whole.loops[loop]));
	}
}

TEST(WallNotch, NotchBesideASeam) {
	// A run of two walls in two regions, a door on the first 0.3 m from the seam between them.
	for (const double degrees : kTurnsDegrees) {
		const std::vector<WallSegment> segments =
			turnedSegments({{{0, 0}, {2000, 0}, kStandardHalf}, {{2000, 0}, {4000, 0}, kStandardHalf}}, degrees);
		const NotchedPrism notched = notchedPrismOf(segments, {{.segment = 0, .fromMm = 800, .toMm = 1700, .openingHalfMm = 40}}, {0, 1});
		const Prism&	   prism = notched.prism;
		ASSERT_EQ(notched.placed, (std::vector<std::uint8_t>{1})) << degrees;
		expectSoundPrism(prism, labelOf("notch beside a seam", degrees));
		std::size_t seams = 0;
		for (const std::vector<RegionEdge>& loop : prism.loops) {
			seams += static_cast<std::size_t>(std::count_if(loop.begin(), loop.end(), [](const RegionEdge& edge) { return edge.kind == RegionEdgeKind::Seam; }));
		}
		EXPECT_EQ(seams, 1U) << degrees;
		// The seam takes no inset, so the cap runs to it, and the jamb beside it leans 0.04 m toward it.
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({2000.0, 60.0}, degrees))) << degrees;
		EXPECT_TRUE(capHasPoint(prism, turnedPoint({1740.0, 40.0}, degrees))) << degrees;
	}
}

TEST(WallNotch, OpeningWiderThanTheCapCutsIt) {
	// A Thick opening, 0.12 m, in a Light wall, whose cap is 0.09 m: the cap has no notch to step into.
	for (const double degrees : kTurnsDegrees) {
		const std::vector<WallSegment> segments = turnedSegments({{{0, 0}, {4000, 0}, kLightHalf}}, degrees);
		const NotchedPrism notched =
			notchedPrismOf(segments, {{.segment = 0, .fromMm = 1500, .toMm = 2400, .openingHalfMm = 60, .through = true}});
		const Prism& prism = notched.prism;
		ASSERT_EQ(notched.placed, (std::vector<std::uint8_t>{1})) << degrees;
		expectSoundPrism(prism, labelOf("opening wider than the cap", degrees));
		// The wall is two pieces, each with a jamb across its whole thickness, and the cap ends at the jambs' inset
		// lines, 0.03 m back from the clear width.
		EXPECT_EQ(prism.loops.size(), 2U) << degrees;
		EXPECT_EQ(notchEdges(prism, RegionEdgeKind::Jamb, 0).size(), 2U) << degrees;
		EXPECT_TRUE(notchEdges(prism, RegionEdgeKind::Leaf, 0).empty()) << degrees;
		EXPECT_EQ(prism.inset.cap.size(), 2U) << degrees;
		for (const double side : {1.0, -1.0}) {
			EXPECT_TRUE(capHasPoint(prism, turnedPoint({1470.0, side * 45.0}, degrees))) << degrees;
			EXPECT_TRUE(capHasPoint(prism, turnedPoint({2430.0, side * 45.0}, degrees))) << degrees;
		}
		// The leaf is its own prism, 0.06 m to each side of the centreline: 0.015 m proud of the cap's 0.045 m.
		for (const Ring& cap : prism.inset.cap) {
			for (const Vec2i64& point : cap) {
				const Point back = turnedPoint({static_cast<double>(point.x), static_cast<double>(point.y)}, -degrees);
				EXPECT_LE(std::abs(back.y), 60.0 - 15.0 + 1.0) << degrees;
				EXPECT_TRUE(back.x <= 1471.0 || back.x >= 2429.0) << degrees;
			}
		}
	}
}

TEST(WallNotch, OpeningWithNoThicknessIsNotNotched) {
	// An opening whose thickness preset the registry does not hold has a half thickness of 0: nothing is cut.
	const std::vector<WallSegment> segments{{{0, 0}, {4000, 0}, kStandardHalf}};
	for (const bool through : {false, true}) {
		const NotchedPrism notched = notchedPrismOf(segments, {{.segment = 0, .fromMm = 1500, .toMm = 2400, .openingHalfMm = 0, .through = through}});
		EXPECT_EQ(notched.placed, (std::vector<std::uint8_t>{0})) << through;
		EXPECT_TRUE(notchEdges(notched.prism, RegionEdgeKind::Jamb, 0).empty()) << through;
		EXPECT_TRUE(notchEdges(notched.prism, RegionEdgeKind::Leaf, 0).empty()) << through;
	}
}

TEST(WallNotch, TwoWithNoWallBetweenThemKeepTheFirst) {
	// The validator keeps a margin of wall between two openings. Without one, the second finds no edge of the face
	// that holds its whole span past the first's jamb, so it is not placed and its view draws it flat.
	const std::vector<WallSegment> segments{{{0, 0}, {4000, 0}, kStandardHalf}};
	const NotchedPrism			   notched = notchedPrismOf(
		segments, {{.segment = 0, .fromMm = 1000, .toMm = 1900, .openingHalfMm = 40}, {.segment = 0, .fromMm = 1900, .toMm = 2800, .openingHalfMm = 40}}
	);
	EXPECT_EQ(notched.placed, (std::vector<std::uint8_t>{1, 0}));
	expectSoundPrism(notched.prism, "two openings with no wall between them");
	EXPECT_EQ(notchEdges(notched.prism, RegionEdgeKind::Jamb, 0).size(), 4U);
	EXPECT_TRUE(notchEdges(notched.prism, RegionEdgeKind::Jamb, 1).empty());
}

namespace {

	// The sweeps place openings as the sim places them: whole millimetres along the wall, the validator's margin
	// from a trimmed end and from each other.
	constexpr std::int64_t kSweepMarginMm = 300;
	constexpr std::int64_t kSweepDoorMm = 900;
	constexpr std::int64_t kSweepWindowMm = 600;
	// A notch's points are each rounded to the millimetre from a span that is itself rounded, and a wall cut through
	// is cut at whole millimetres from its smaller end.
	constexpr double kPlacedWithinMm = 4.0;

	const std::array<Vec2i64, 3> kSweepOrigins{Vec2i64{0, 0}, Vec2i64{4'000'000, -1'333'333}, Vec2i64{1'000'000'000, 700'000'000}};

	// A wall thickness with an opening thickness: the three stock notches, and the Thick opening that cuts a Light
	// wall's cap through.
	struct SweepPairing {
		std::int64_t wallHalfMm = 0;
		std::int64_t openingHalfMm = 0;
		bool		 through = false;
	};
	constexpr std::array<SweepPairing, 4> kSweepPairings{
		SweepPairing{kLightHalf, 25, false}, SweepPairing{kStandardHalf, 40, false}, SweepPairing{kHeavyHalf, 60, false}, SweepPairing{kLightHalf, 60, true}
	};

	// Through the full turn: the axes and diagonals, half a degree off each axis, and fifteen from a fixed seed.
	std::vector<double> sweepAngles() {
		std::vector<double> angles{0.0,	  0.5,	 1.0,	7.0,   15.0,  22.62, 29.9,	37.0,  45.0,  60.0,	 73.3,	89.5, 90.0,
								   90.5,  123.4, 135.0, 179.5, 180.0, 211.7, 225.0, 269.5, 270.0, 301.3, 315.0, 359.5};
		std::mt19937		engine(20261212U);
		for (int extra = 0; extra < 15; ++extra) {
			angles.push_back(static_cast<double>(engine() % 360000U) / 1000.0);
		}
		return angles;
	}

	Vec2i64 pointFrom(const Vec2i64& start, double degrees, double lengthMm) {
		const double radians = degrees * std::numbers::pi / 180.0;
		return {start.x + std::llround(lengthMm * std::cos(radians)), start.y + std::llround(lengthMm * std::sin(radians))};
	}

	double lengthOf(const WallSegment& wall) {
		return std::hypot(static_cast<double>(wall.b.x - wall.a.x), static_cast<double>(wall.b.y - wall.a.y));
	}

	bool outlineAndCapAreSimple(const Prism& prism) {
		bool sound = prism.inset.simple && !prism.inset.cap.empty();
		for (const std::vector<RegionEdge>& loop : prism.loops) {
			sound = sound && isSimple(loopPoints(loop)).pass;
		}
		for (const Ring& cap : prism.inset.cap) {
			sound = sound && isSimple(cap).pass;
		}
		return sound;
	}

	// Whether opening `index` is notched where it is: placed, a leaf edge on each side of its wall's centreline at
	// the opening's half thickness over the clear width, every jamb at an end of that width, and every edge of the
	// notch carrying its notch and its wall's segment.
	bool notchIsHeld(const NotchedPrism& notched, const std::vector<WallSegment>& segments, const std::vector<TestOpening>& openings, std::size_t index) {
		const TestOpening&			  opening = openings[index];
		const WallSegment&			  wall = segments[opening.segment];
		const double				  lengthMm = lengthOf(wall);
		const std::vector<RegionEdge> jambs = notchEdges(notched.prism, RegionEdgeKind::Jamb, index);
		const std::vector<RegionEdge> leaves = notchEdges(notched.prism, RegionEdgeKind::Leaf, index);
		const auto					  fromMm = static_cast<double>(opening.fromMm);
		const auto					  toMm = static_cast<double>(opening.toMm);
		const auto					  alongOf = [&](const Vec2i64& point) {
			   return (static_cast<double>(point.x - wall.a.x) * static_cast<double>(wall.b.x - wall.a.x) +
					   static_cast<double>(point.y - wall.a.y) * static_cast<double>(wall.b.y - wall.a.y)) /
					  lengthMm;
		};
		const auto acrossOf = [&](const Vec2i64& point) {
			return (static_cast<double>(wall.b.x - wall.a.x) * static_cast<double>(point.y - wall.a.y) -
					static_cast<double>(wall.b.y - wall.a.y) * static_cast<double>(point.x - wall.a.x)) /
				   lengthMm;
		};
		const auto atAnEnd = [&](const Vec2i64& point) {
			return std::min(std::abs(alongOf(point) - fromMm), std::abs(alongOf(point) - toMm)) <= kPlacedWithinMm;
		};
		bool inPlace = true;
		int	 leafSides = 0;
		for (const RegionEdge& leaf : leaves) {
			inPlace = inPlace && leaf.index == opening.segment && atAnEnd(leaf.from) && atAnEnd(leaf.to) &&
					  std::abs(std::abs(alongOf(leaf.to) - alongOf(leaf.from)) - (toMm - fromMm)) <= kPlacedWithinMm &&
					  std::abs(std::abs(acrossOf(leaf.from)) - static_cast<double>(opening.openingHalfMm)) <= kPlacedWithinMm &&
					  std::abs(acrossOf(leaf.to) - acrossOf(leaf.from)) <= kPlacedWithinMm;
			leafSides += acrossOf(leaf.from) > 0.0 ? 1 : -1;
		}
		for (const RegionEdge& jamb : jambs) {
			inPlace = inPlace && jamb.index == opening.segment && atAnEnd(jamb.from) && atAnEnd(jamb.to) &&
					  std::abs(alongOf(jamb.to) - alongOf(jamb.from)) <= kPlacedWithinMm &&
					  std::abs(acrossOf(jamb.from)) <= static_cast<double>(wall.halfThicknessMm) + kPlacedWithinMm &&
					  std::abs(acrossOf(jamb.to)) <= static_cast<double>(wall.halfThicknessMm) + kPlacedWithinMm;
		}
		return inPlace && leafSides == 0 && notched.placed.size() == openings.size() && notched.placed[index] == 1 &&
			   jambs.size() == (opening.through ? 2U : 4U) && leaves.size() == (opening.through ? 0U : 2U);
	}

	// What a sweep swept and what failed, with the first few failures named.
	struct SweepCount {
		std::size_t				 walls = 0;
		std::size_t				 openings = 0;
		std::size_t				 failed = 0;
		std::vector<std::string> firstFailures;

		void take(const std::vector<WallSegment>& segments, const std::vector<TestOpening>& openings, const std::string& label) {
			const NotchedPrism notched = notchedPrismOf(segments, openings);
			const bool		   sound = outlineAndCapAreSimple(notched.prism);
			++walls;
			for (std::size_t index = 0; index < openings.size(); ++index) {
				++this->openings;
				if (sound && notchIsHeld(notched, segments, openings, index)) {
					continue;
				}
				++failed;
				if (firstFailures.size() < 8) {
					firstFailures.push_back(label + ", opening " + std::to_string(index) + " of " + std::to_string(openings.size()));
				}
			}
		}

		void report(const char* name, std::chrono::steady_clock::time_point started) const {
			const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
			std::cout << "[  SWEEP   ] " << name << ": " << openings << " openings on " << walls << " walls, " << failed << " not held, " << seconds
					  << " s\n";
			EXPECT_EQ(failed, 0U);
			for (const std::string& failure : firstFailures) {
				ADD_FAILURE() << failure;
			}
		}
	};

} // namespace

TEST(WallNotch, AnyAngleLengthAndPlaceOnThePlanet) {
	// Every wall a player can draw takes its openings' notches: the face is found from each edge's own line, so
	// nothing grows with the wall's length or its distance from the world's origin (section 5.2).
	const auto					 started = std::chrono::steady_clock::now();
	const std::array<double, 13> lengthsMeters{1.0, 1.25, 1.6, 2.0, 3.3, 4.0, 8.0, 12.0, 20.0, 30.0, 57.3, 100.0, 200.0};
	const std::array<std::int64_t, 3> wallHalves{kLightHalf, kStandardHalf, kHeavyHalf};
	const std::array<std::int64_t, 3> openingHalves{25, 40, 60};
	SweepCount						  count;
	for (const double degrees : sweepAngles()) {
		for (const double lengthMeters : lengthsMeters) {
			for (const Vec2i64& origin : kSweepOrigins) {
				const Vec2i64 end = pointFrom(origin, degrees, lengthMeters * 1000.0);
				const double  lengthMm = lengthOf({origin, end, kStandardHalf});
				// A door by the first end, a window by the last, a door in the middle, and the first two together.
				const std::int64_t					   middle = std::llround(lengthMm * 0.5);
				const std::int64_t					   last = std::llround(lengthMm) - kSweepMarginMm;
				const std::array<std::int64_t, 2>	   doorByTheStart{kSweepMarginMm, kSweepMarginMm + kSweepDoorMm};
				const std::array<std::int64_t, 2>	   windowByTheEnd{last - kSweepWindowMm, last};
				const std::array<std::int64_t, 2>	   doorInTheMiddle{middle - kSweepDoorMm / 2, middle + kSweepDoorMm / 2};
				std::vector<std::vector<std::array<std::int64_t, 2>>> layouts;
				if (lengthMm >= static_cast<double>(kSweepDoorMm + 2 * kSweepMarginMm)) {
					layouts.push_back({doorByTheStart});
					layouts.push_back({doorInTheMiddle});
				}
				if (lengthMm >= static_cast<double>(kSweepWindowMm + 2 * kSweepMarginMm)) {
					layouts.push_back({windowByTheEnd});
				}
				if (lengthMm >= static_cast<double>(kSweepDoorMm + kSweepWindowMm + 3 * kSweepMarginMm)) {
					layouts.push_back({doorByTheStart, windowByTheEnd});
				}
				for (const std::int64_t wallHalf : wallHalves) {
					const std::vector<WallSegment> segments{{origin, end, wallHalf}};
					const std::int64_t			   capHalf = wallHalf - tapersOf(segments).front();
					for (const std::int64_t openingHalf : openingHalves) {
						const bool through = openingHalf >= capHalf;
						for (const std::vector<std::array<std::int64_t, 2>>& layout : layouts) {
							std::vector<TestOpening> openings;
							for (const std::array<std::int64_t, 2>& span : layout) {
								openings.push_back({.segment = 0, .fromMm = span[0], .toMm = span[1], .openingHalfMm = openingHalf, .through = through});
							}
							count.take(
								segments,
								openings,
								std::to_string(degrees) + " degrees, " + std::to_string(lengthMeters) + " m, origin " + std::to_string(origin.x) +
									", wall half " + std::to_string(wallHalf) + ", opening half " + std::to_string(openingHalf)
							);
						}
					}
				}
			}
		}
	}
	EXPECT_GT(count.openings, 50000U);
	count.report("one wall, one or two openings", started);
}

TEST(WallNotch, ManyOpeningsOnOneWall) {
	// A wall of windows: each opening's notch is found from its face's own line, the wall's before any cut, so the
	// sixty-fourth is placed as the first is (section 5.2). Openings stand at the validator's closest spacing from
	// the first end, at it from the last end, and spread evenly, doors and windows by turns, as many as the wall
	// has room for.
	const auto					started = std::chrono::steady_clock::now();
	const std::array<double, 4> lengthsMeters{20.0, 57.3, 100.0, 200.0};
	const std::array<int, 5>	counts{3, 4, 8, 16, 64};
	const std::vector<double>	angles = sweepAngles();
	SweepCount					count;
	for (std::size_t angle = 0; angle < angles.size(); ++angle) {
		for (std::size_t length = 0; length < lengthsMeters.size(); ++length) {
			for (const Vec2i64& origin : kSweepOrigins) {
				const Vec2i64 end = pointFrom(origin, angles[angle], lengthsMeters[length] * 1000.0);
				for (std::size_t howMany = 0; howMany < counts.size(); ++howMany) {
					const SweepPairing&			   pairing = kSweepPairings[(angle + length + howMany) % kSweepPairings.size()];
					const std::vector<WallSegment> segments{{origin, end, pairing.wallHalfMm}};
					const auto					   lengthMm = static_cast<std::int64_t>(std::llround(lengthOf(segments.front())));
					const auto					   widthOf = [](int index) { return index % 2 == 0 ? kSweepDoorMm : kSweepWindowMm; };
					if (lengthMm < counts[howMany] * (kSweepDoorMm + kSweepMarginMm) + kSweepMarginMm) {
						continue;
					}
					std::array<std::vector<TestOpening>, 3> layouts;
					std::int64_t							fromTheStart = kSweepMarginMm;
					std::int64_t							fromTheEnd = lengthMm - kSweepMarginMm;
					for (int index = 0; index < counts[howMany]; ++index) {
						const std::int64_t width = widthOf(index);
						const std::int64_t centre = lengthMm * (2 * index + 1) / (2 * counts[howMany]);
						const auto		   spanning = [&](std::int64_t fromMm) {
							return TestOpening{
								.segment = 0, .fromMm = fromMm, .toMm = fromMm + width, .openingHalfMm = pairing.openingHalfMm, .through = pairing.through
							};
						};
						layouts[0].push_back(spanning(fromTheStart));
						layouts[1].push_back(spanning(fromTheEnd - width));
						layouts[2].push_back(spanning(centre - width / 2));
						fromTheStart += width + kSweepMarginMm;
						fromTheEnd -= width + kSweepMarginMm;
					}
					for (std::size_t layout = 0; layout < layouts.size(); ++layout) {
						count.take(
							segments,
							layouts[layout],
							std::to_string(angles[angle]) + " degrees, " + std::to_string(lengthsMeters[length]) + " m, origin " + std::to_string(origin.x) +
								", wall half " + std::to_string(pairing.wallHalfMm) + ", opening half " + std::to_string(pairing.openingHalfMm) + ", layout " +
								std::to_string(layout)
						);
					}
				}
			}
		}
	}
	EXPECT_GT(count.openings, 90000U);
	count.report("one wall, 3 to 64 openings", started);
}

TEST(WallNotch, OpeningsBesideAJunction) {
	// A wall between two junctions takes a notch at the validator's margin from each trimmed end, and each notch's
	// edges are its own wall's. The junctions: a square corner, a wide and a sharp turn, a tee, a wall of another
	// thickness running on in line, and a crossing. A junction's corners come from the bands beside the wall, each
	// rounded on its own, so the face a notch is cut into ends up to 3 mm off the wall's own line there.
	const auto					started = std::chrono::steady_clock::now();
	const std::array<double, 3> lengthsMeters{4.0, 12.0, 57.3};
	const std::vector<double>	angles = sweepAngles();
	// The walls that leave an end of the swept wall, as turns from the direction it leaves that end by.
	const std::array<std::vector<double>, 6> junctions{std::vector<double>{90.0},		 std::vector<double>{-120.0}, std::vector<double>{150.0},
													   std::vector<double>{90.0, -90.0}, std::vector<double>{0.0},	  std::vector<double>{90.0, -90.0, 0.0}};
	SweepCount count;
	for (std::size_t angle = 0; angle < angles.size(); ++angle) {
		for (std::size_t length = 0; length < lengthsMeters.size(); ++length) {
			for (const Vec2i64& origin : kSweepOrigins) {
				const Vec2i64 end = pointFrom(origin, angles[angle], lengthsMeters[length] * 1000.0);
				for (std::size_t atTheStart = 0; atTheStart < junctions.size(); ++atTheStart) {
					for (std::size_t atTheEnd = 0; atTheEnd < junctions.size(); ++atTheEnd) {
						const SweepPairing& pairing = kSweepPairings[(angle + length + atTheStart + atTheEnd) % kSweepPairings.size()];
						// The walls beside it are of another thickness.
						const std::int64_t		 besideHalf = pairing.wallHalfMm == kStandardHalf ? kHeavyHalf : kStandardHalf;
						std::vector<WallSegment> segments{{origin, end, pairing.wallHalfMm}};
						for (const double turn : junctions[atTheStart]) {
							segments.push_back({origin, pointFrom(origin, angles[angle] + 180.0 + turn, 3000.0), besideHalf});
						}
						for (const double turn : junctions[atTheEnd]) {
							segments.push_back({end, pointFrom(end, angles[angle] + turn, 3000.0), besideHalf});
						}
						const WallBands bands = resolveWallBands(segments, kDefaultMiterLimit);
						ASSERT_TRUE(everyCornerFits(bands)) << angles[angle] << " degrees, junctions " << atTheStart << " and " << atTheEnd;
						const auto		   lengthMm = static_cast<std::int64_t>(std::llround(lengthOf(segments.front())));
						const std::int64_t first = bands.trimAtA.front() + kSweepMarginMm;
						const std::int64_t last = lengthMm - bands.trimAtB.front() - kSweepMarginMm;
						const auto		   spanning = [&](std::int64_t fromMm, std::int64_t width) {
							return TestOpening{
								.segment = 0, .fromMm = fromMm, .toMm = fromMm + width, .openingHalfMm = pairing.openingHalfMm, .through = pairing.through
							};
						};
						count.take(
							segments,
							{spanning(first, kSweepDoorMm), spanning(last - kSweepWindowMm, kSweepWindowMm)},
							std::to_string(angles[angle]) + " degrees, " + std::to_string(lengthsMeters[length]) + " m, origin " + std::to_string(origin.x) +
								", wall half " + std::to_string(pairing.wallHalfMm) + ", opening half " + std::to_string(pairing.openingHalfMm) + ", junctions " +
								std::to_string(atTheStart) + " and " + std::to_string(atTheEnd)
						);
					}
				}
			}
		}
	}
	EXPECT_GT(count.openings, 25000U);
	count.report("a wall between two junctions", started);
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

TEST(JoinCollinearEdges, JoinsUntilNoTwoNeighboursJoin) {
	// Along the south side, the corner at 10 m is 2.5 mm off the line to the next point, so the first two edges are
	// not one line. The second and third are (1.7 mm), and once they are joined the first is one line with the edge
	// they make (1.5 mm): a pair that did not join is tried again when a join lengthens one of its edges.
	std::vector<RegionEdge> loop{
		{{0, 0}, {10000, 0}},
		{{10000, 0}, {12000, 3}},
		{{12000, 3}, {13000, 2}},
		{{13000, 2}, {13000, 5000}},
		{{13000, 5000}, {0, 5000}},
		{{0, 5000}, {0, 0}},
	};
	std::vector<std::int64_t> insets(loop.size(), 40);
	joinCollinearEdges(loop, insets);
	ASSERT_EQ(loop.size(), 4U);
	EXPECT_EQ(insets.size(), 4U);
	EXPECT_EQ(loop.front().from, (Vec2i64{0, 0}));
	EXPECT_EQ(loop.front().to, (Vec2i64{13000, 2}));

	// The same loop started at its second edge: the run closes across the loop's start, and the last edge takes it.
	std::vector<RegionEdge> turned{
		{{12000, 3}, {13000, 2}},
		{{13000, 2}, {13000, 5000}},
		{{13000, 5000}, {0, 5000}},
		{{0, 5000}, {0, 0}},
		{{0, 0}, {10000, 0}},
		{{10000, 0}, {12000, 3}},
	};
	std::vector<std::int64_t> turnedInsets(turned.size(), 40);
	joinCollinearEdges(turned, turnedInsets);
	ASSERT_EQ(turned.size(), 4U);
	EXPECT_EQ(turned.back().from, (Vec2i64{0, 0}));
	EXPECT_EQ(turned.back().to, (Vec2i64{13000, 2}));

	// A triangle is left a triangle, however straight a corner.
	std::vector<RegionEdge>	  triangle{{{0, 0}, {10000, 0}}, {{10000, 0}, {20000, 1}}, {{20000, 1}, {0, 0}}};
	std::vector<std::int64_t> triangleInsets(3, 40);
	joinCollinearEdges(triangle, triangleInsets);
	EXPECT_EQ(triangle.size(), 3U);

	// The same join on a ring of plan corners, as a floor's outline has them.
	const Ring joined = joinCollinearEdges(Ring{{0, 0}, {10000, 0}, {12000, 3}, {13000, 2}, {13000, 5000}, {0, 5000}});
	EXPECT_EQ(joined, (Ring{{0, 0}, {13000, 2}, {13000, 5000}, {0, 5000}}));
}

TEST(WallRegions, SeamsWithoutSlivers) {
	// Walls of a graph in regions of their own, as walls of different heights are, at every kind of meeting: three
	// thicknesses at one point, a tee, a crossing, and two walls of unlike thickness in one line, each split every way
	// its walls can stand apart, turned so the rings round the shared corners apart. Each region is closed, every seam
	// has its reverse in another region, and the regions together are the footprint to the square millimetre: no
	// sliver between two regions and nothing in both.
	struct Meeting {
		std::vector<WallSegment>			  segments;
		std::vector<std::vector<std::size_t>> splits; // a region index a segment
	};
	const std::vector<Meeting> meetings{
		{{{{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, {1000, 2900}, kHeavyHalf}, {{0, 0}, {-2500, 700}, kLightHalf}}, {{0, 1, 1}, {0, 1, 2}}},
		{{{{-3000, 0}, {0, 0}, kStandardHalf}, {{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, {0, 3000}, kStandardHalf}},
		 {{0, 0, 1}, {0, 1, 1}, {0, 1, 0}, {0, 1, 2}}},
		{{{{-3000, 0}, {0, 0}, kStandardHalf}, {{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, {0, 3000}, kLightHalf}, {{0, 0}, {0, -3000}, kHeavyHalf}},
		 {{0, 0, 1, 1}, {0, 1, 0, 1}, {0, 1, 1, 1}, {0, 0, 0, 1}, {0, 1, 2, 3}}},
		{{{{-3000, 0}, {0, 0}, kLightHalf}, {{0, 0}, {3000, 0}, kHeavyHalf}}, {{0, 1}}},
		{{{{-3000, 0}, {0, 0}, kHeavyHalf}, {{0, 0}, {3000, 0}, kStandardHalf}}, {{0, 1}}},
	};
	for (std::size_t meeting = 0; meeting < meetings.size(); ++meeting) {
		for (const double degrees : {0.0, 37.0, 13.0, 301.3}) {
			const std::vector<WallSegment> segments = turnedSegments(meetings[meeting].segments, degrees);
			const WallBands				   bands = resolveWallBands(segments, kDefaultMiterLimit);
			ASSERT_TRUE(everyCornerFits(bands));
			double					   footprintArea = 0.0;
			const WallPiecesAndOutline whole = wallPiecesAndOutline(segments, {}, bands);
			std::vector<Vec2i64>	   points;
			for (std::size_t edge = 0; edge < whole.outline.size(); ++edge) {
				points.push_back(whole.outline[edge].from);
				if (whole.outline[edge].to == points.front()) {
					footprintArea += signedAreaDoubled(points).toDouble();
					points.clear();
				}
			}
			for (const std::vector<std::size_t>& regionOf : meetings[meeting].splits) {
				const std::string		 which = "meeting " + std::to_string(meeting) + " at " + std::to_string(degrees) + " degrees";
				const WallRegionOutlines regions = wallRegionOutlines(segments, {}, bands, regionOf, lowestWallAtEachJunction(bands));
				ASSERT_EQ(regions.regions.size(), *std::max_element(regionOf.begin(), regionOf.end()) + 1) << which;

				struct Seam {
					std::size_t region = 0;
					RegionEdge	edge;
				};
				std::vector<Seam> seams;
				double			  regionArea = 0.0;
				for (std::size_t region = 0; region < regions.regions.size(); ++region) {
					for (const std::vector<RegionEdge>& loop : regions.regions[region]) {
						for (std::size_t edge = 0; edge < loop.size(); ++edge) {
							EXPECT_EQ(loop[edge].to, loop[(edge + 1) % loop.size()].from) << which << ": region " << region << " is closed";
							if (loop[edge].kind == RegionEdgeKind::Seam) {
								seams.push_back({region, loop[edge]});
							}
						}
						regionArea += signedAreaDoubled(loopPoints(loop)).toDouble();
					}
				}
				EXPECT_FALSE(seams.empty()) << which;
				for (const Seam& seam : seams) {
					const auto reversed = std::count_if(seams.begin(), seams.end(), [&](const Seam& other) {
						return other.region != seam.region && other.edge.from == seam.edge.to && other.edge.to == seam.edge.from;
					});
					EXPECT_EQ(reversed, 1) << which;
				}
				EXPECT_EQ(regionArea, footprintArea) << which;
			}
		}
	}
}

TEST(WallRegions, JunctionGoesToItsOwner) {
	const std::vector<WallSegment> segments{{{0, 0}, {3000, 0}, kStandardHalf}, {{0, 0}, {0, 3000}, kStandardHalf}};
	const WallBands				   bands = resolveWallBands(segments, kDefaultMiterLimit);
	ASSERT_TRUE(everyCornerFits(bands));
	ASSERT_EQ(bands.junctions.size(), 1U);
	const std::vector<std::size_t> regionOf{0, 1};
	// The corner is in the region of whichever wall the caller names, so that wall's cap reaches it.
	for (const std::size_t owner : {std::size_t{0}, std::size_t{1}}) {
		const WallRegionOutlines outlines = wallRegionOutlines(segments, {}, bands, regionOf, std::vector<std::size_t>{owner});
		EXPECT_EQ(outlines.junctionOwner.front(), owner);
		double ownerArea = 0.0;
		for (const std::vector<RegionEdge>& loop : outlines.regions[owner]) {
			ownerArea += signedAreaDoubled(loopPoints(loop)).toDouble();
		}
		EXPECT_EQ(ownerArea, signedAreaDoubled(bands.bands[owner]).toDouble() + signedAreaDoubled(bands.junctions[0]).toDouble());
		// A seam names the wall across it: from the corner's side the other wall, and from that wall's side the
		// corner's owner. No other edge names one.
		for (std::size_t region = 0; region < 2; ++region) {
			std::size_t seams = 0;
			for (const std::vector<RegionEdge>& loop : outlines.regions[region]) {
				for (const RegionEdge& edge : loop) {
					EXPECT_EQ(edge.across, edge.kind == RegionEdgeKind::Seam ? 1 - region : kNoWallAcross);
					seams += edge.kind == RegionEdgeKind::Seam ? 1U : 0U;
				}
			}
			EXPECT_GT(seams, 0U);
		}
	}
}
