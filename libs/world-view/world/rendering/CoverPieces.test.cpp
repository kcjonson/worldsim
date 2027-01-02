// The cover's pieces (sight-softening.md 3 and 7.2): the feather, a soft body's triangle and fins, an
// opaque shadow edge's band and fin, the corner followed and its ease, and when one colonist's drawn
// shadows are built. Each expected value is worked out here from the spec's formulas and limits, not
// read back from the code under test.

#include "world/rendering/CoverPieces.h"
#include "world/rendering/DrawnShadows.h"
#include "world/rendering/VisibilityCoverRenderer.h"

#include <offset/WallOffset.h>
#include <visibility/Visibility.h>
#include <vision/globe/LaidGround.test.h>
#include <vision/globe/PlacedSight.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

namespace {

	using geometry::Vec2i64;
	using worldview::ValueTriangle;

	constexpr double kDegree = std::numbers::pi / 180.0;
	// 8 pixels a metre, the game's default zoom.
	constexpr double kPixelsPerMm = 0.008;

	// The greatest value any piece holds at the point, or nothing when none covers it, each value
	// interpolated over its triangle.
	std::optional<double> valueAt(const std::vector<ValueTriangle>& pieces, glm::dvec2 point) {
		std::optional<double> greatest;
		for (const ValueTriangle& piece : pieces) {
			const glm::dvec2 origin = piece.points[0];
			const glm::dvec2 near = piece.points[1];
			const glm::dvec2 far = piece.points[2];
			const double	 area = (near.x - origin.x) * (far.y - origin.y) - (near.y - origin.y) * (far.x - origin.x);
			if (area == 0.0) {
				continue;
			}
			const double	 first = ((near.x - point.x) * (far.y - point.y) - (near.y - point.y) * (far.x - point.x)) / area;
			const double	 second = ((far.x - point.x) * (origin.y - point.y) - (far.y - point.y) * (origin.x - point.x)) / area;
			const double	 third = 1.0 - first - second;
			constexpr double kEdge = -1e-9;
			if (first >= kEdge && second >= kEdge && third >= kEdge) {
				const double value = first * piece.values[0] + second * piece.values[1] + third * piece.values[2];
				greatest = std::max(greatest.value_or(value), value);
			}
		}
		return greatest;
	}

	double valueOrZero(const std::vector<ValueTriangle>& pieces, glm::dvec2 point) {
		return valueAt(pieces, point).value_or(0.0);
	}

	vision::SightBody bodyOf(const std::vector<Vec2i64>& corners, vision::BodyKind kind, std::uint64_t id) {
		vision::SightBody body;
		body.kind = kind;
		body.id = id;
		Vec2i64 low = corners[0];
		Vec2i64 high = corners[0];
		double	sumX = 0.0;
		double	sumY = 0.0;
		for (std::size_t corner = 0; corner < corners.size(); ++corner) {
			body.edges.push_back({corners[corner], corners[(corner + 1) % corners.size()]});
			body.previousEdge.push_back(static_cast<std::uint32_t>((corner + corners.size() - 1) % corners.size()));
			sumX += static_cast<double>(corners[corner].x);
			sumY += static_cast<double>(corners[corner].y);
			low = {std::min(low.x, corners[corner].x), std::min(low.y, corners[corner].y)};
			high = {std::max(high.x, corners[corner].x), std::max(high.y, corners[corner].y)};
		}
		if (kind == vision::BodyKind::Opaque) {
			body.faces = vision::facesOf(body.edges, body.previousEdge);
		}
		body.centre = {std::llround(sumX / static_cast<double>(corners.size())), std::llround(sumY / static_cast<double>(corners.size()))};
		body.diameterMm = std::llround(std::hypot(static_cast<double>(high.x - low.x), static_cast<double>(high.y - low.y)));
		return body;
	}

	// A placed ring as vision hands it out: a counter-clockwise rectangle centred at (x, y) millimetres,
	// turned by `turn` radians about its centre.
	vision::SightBody
	rectangleBody(double x, double y, double width, double height, vision::BodyKind kind, std::uint64_t id = 1, double turn = 0.0) {
		std::vector<Vec2i64> corners;
		for (const glm::dvec2 offset :
			 {glm::dvec2{-width, -height}, glm::dvec2{width, -height}, glm::dvec2{width, height}, glm::dvec2{-width, height}}) {
			const glm::dvec2 half = offset / 2.0;
			corners.push_back(
				{std::llround(x + half.x * std::cos(turn) - half.y * std::sin(turn)),
				 std::llround(y + half.x * std::sin(turn) + half.y * std::cos(turn))}
			);
		}
		return bodyOf(corners, kind, id);
	}

	// A counter-clockwise regular polygon of `sides` corners `radius` from (x, y).
	std::vector<Vec2i64> regularRing(double x, double y, double radius, std::size_t sides) {
		std::vector<Vec2i64> corners;
		for (std::size_t corner = 0; corner < sides; ++corner) {
			const double angle = 2.0 * std::numbers::pi * static_cast<double>(corner) / static_cast<double>(sides);
			corners.push_back({std::llround(x + radius * std::cos(angle)), std::llround(y + radius * std::sin(angle))});
		}
		return corners;
	}

	// A bright outline that cuts nothing near the origin.
	const std::vector<Vec2i64> kOpenBright = {{-40000, -40000}, {40000, -40000}, {40000, 40000}, {-40000, 40000}};

	glm::dvec2 along(double angle, double range, glm::dvec2 from = {0.0, 0.0}) {
		return from + range * glm::dvec2{std::cos(angle), std::sin(angle)};
	}

	double strengthOf(const vision::SightTunables& tunables) {
		return static_cast<double>(tunables.softShadowStrengthPercent) / 100.0;
	}

	using vision::globe::testing::kRoundingMm;

	// Between frames a point is rounded to the millimetre each way.
	testing::AssertionResult isAt(glm::dvec2 told, glm::dvec2 expected) {
		return glm::length(told - expected) <= static_cast<double>(kRoundingMm)
				   ? testing::AssertionSuccess()
				   : testing::AssertionFailure() << told.x << ", " << told.y << " and not " << expected.x << ", " << expected.y;
	}

	// What a build hands the shadows, told in millimetres of the frame at the test's place; `eyeCentre` is where the build was.
	struct Sight {
		const std::vector<vision::SightBody>*  bodies = nullptr;
		const std::vector<vision::ShadowEdge>* shadowEdges = nullptr;
		std::int64_t						   leadMm = 0;
		std::int64_t						   reachMm = 0;
		Vec2i64								   eyeCentre{0, 0};
	};

	const world::Frame& testFrame() {
		static const world::Frame frame = world::Frame::at(world::test::origin());
		return frame;
	}

	// The same as sight has it, in the frame at the build's eye.
	class SightThere {
	  public:
		explicit SightThere(const Sight& sight)
			: eye(world::Frame::at(testFrame().point(sight.eyeCentre))),
			  bodies(*sight.bodies),
			  handed{.shadowEdges = sight.shadowEdges, .leadMm = sight.leadMm, .reachMm = sight.reachMm} {
			for (vision::SightBody& body : bodies) {
				body.centre = there(body.centre);
				for (geometry::OccluderSegment& edge : body.edges) {
					edge.a = there(edge.a);
					edge.b = there(edge.b);
				}
				for (vision::Face& face : body.faces) {
					face.from = there(face.from);
					face.to = there(face.to);
				}
			}
			handed.bodies = &bodies;
			handed.softRings = &softRings;
			handed.eye = &eye;
		}
		SightThere(const SightThere&) = delete;
		SightThere& operator=(const SightThere&) = delete;

		[[nodiscard]] Vec2i64 there(const Vec2i64& point) const {
			return eye == testFrame() ? point : eye.millimeters(testFrame().point(point));
		}
		[[nodiscard]] const ecs::VisionSystem::SightBodies& operator*() const { return handed; }

	  private:
		world::Frame				   eye;
		std::vector<vision::SightBody> bodies;
		std::vector<vision::SoftRing>  softRings; // none: a test's soft bodies are all outlined
		ecs::VisionSystem::SightBodies handed;
	};

	// One colonist's drawn shadows frame by frame, every due body built: the budget is the cover's.
	struct Drawn {
		worldview::DrawnShadows					  shadows;
		std::uint64_t							  frame = 0;
		std::vector<worldview::DrawnShadows::Due> due;

		std::size_t step(
			const Sight&				 sight,
			std::uint64_t				 revision,
			glm::dvec2					 eye,
			double						 walkedMm,
			const vision::SightTunables& tunables,
			double						 brightReachMm = 30000.0,
			double						 seconds = 1.0 / 60.0
		) {
			++frame;
			const SightThere build(sight);
			shadows.update(
				*build,
				revision,
				build.there({std::llround(eye.x), std::llround(eye.y)}),
				walkedMm,
				false,
				seconds,
				kOpenBright,
				brightReachMm,
				kPixelsPerMm,
				tunables,
				frame
			);
			due.clear();
			shadows.appendDue(due);
			for (const worldview::DrawnShadows::Due& ring : due) {
				shadows.build(ring.ring);
			}
			return due.size();
		}

		// A point of the shadows' in the test's own millimetres.
		[[nodiscard]] glm::dvec2 told(glm::dvec2 point) const {
			const world::Frame& frame = shadows.frame();
			return world::ViewTurn(frame.turnTo(testFrame())).toView(point) + testFrame().metersExact(frame.origin()) * 1000.0;
		}
		[[nodiscard]] glm::dvec2 apex() const { return told(shadows.edges()[0].band.apex); }

		[[nodiscard]] std::vector<ValueTriangle> softPieces() const {
			std::vector<ValueTriangle> pieces;
			for (const worldview::DrawnShadows::Ring& ring : shadows.rings()) {
				pieces.insert(pieces.end(), ring.pieces.begin(), ring.pieces.end());
			}
			return pieces;
		}

		// The body as the nearest ring holding it last drew it, or none.
		[[nodiscard]] const worldview::DrawnShadows::SoftDrawn* body(std::uint64_t id) const {
			for (const worldview::DrawnShadows::Ring& ring : shadows.rings()) {
				for (const worldview::DrawnShadows::SoftDrawn& drawn : ring.drawn) {
					if (drawn.bodyId == id) {
						return &drawn;
					}
				}
			}
			return nullptr;
		}
	};

} // namespace

// An edge's feather is 1 on the edge and falls linearly to 0 a feather into the area on its left.
TEST(CoverPieces, AnEdgesFeatherFallsAcrossItsWidth) {
	const std::vector<worldview::DirectedEdge> edges = {{Vec2i64{0, 0}, Vec2i64{10000, 0}}};
	std::vector<ValueTriangle>				   pieces;
	worldview::appendFeather(edges, 1500.0, 0.0, pieces);
	EXPECT_NEAR(valueOrZero(pieces, {5000.0, 0.0}), 1.0, 1e-6);
	EXPECT_NEAR(valueOrZero(pieces, {5000.0, 750.0}), 0.5, 1e-6);
	EXPECT_NEAR(valueOrZero(pieces, {2000.0, 1200.0}), 0.2, 1e-6);
	EXPECT_FALSE(valueAt(pieces, {5000.0, 1600.0}).has_value()) << "past the feather";
	EXPECT_FALSE(valueAt(pieces, {5000.0, -10.0}).has_value()) << "outside the area";
}

// A right turn (the area's inside angle past 180 degrees) takes a fan that fades with the distance to
// the corner, to within the chords' 1%, in triangles of at most 14 degrees; a left turn takes none.
TEST(CoverPieces, AReflexCornerTakesAFanAndAConvexOneNone) {
	constexpr double						   kFeather = 1500.0;
	const std::vector<worldview::DirectedEdge> reflex = {{Vec2i64{0, 0}, Vec2i64{10000, 0}}, {Vec2i64{10000, 0}, Vec2i64{10000, -10000}}};
	std::vector<ValueTriangle>				   pieces;
	worldview::appendFeather(reflex, kFeather, 0.0, pieces);
	EXPECT_EQ(pieces.size(), 4U + 7U) << "two rectangles of two triangles and a 90 degree fan in steps of at most 14 degrees";
	for (const double angle : {10.0, 45.0, 80.0}) {
		for (const double distance : {300.0, 750.0, 1400.0}) {
			const double expected = 1.0 - distance / kFeather;
			EXPECT_NEAR(valueOrZero(pieces, along(angle * kDegree, distance, {10000.0, 0.0})), expected, 0.01)
				<< angle << " degrees, " << distance;
		}
	}

	const std::vector<worldview::DirectedEdge> convex = {{Vec2i64{0, 0}, Vec2i64{10000, 0}}, {Vec2i64{10000, 0}, Vec2i64{10000, 10000}}};
	pieces.clear();
	worldview::appendFeather(convex, kFeather, 0.0, pieces);
	EXPECT_EQ(pieces.size(), 4U);
	EXPECT_NEAR(valueOrZero(pieces, {9500.0, 1000.0}), 1.0 - 500.0 / kFeather, 1e-6) << "the nearer side's fade, never darker";
}

// A soft body seen face on (3.2): its foot value is the strength times its width over the ray, its
// triangle closes shadowLength = distance x width / (ray - width) behind its near face, fading along
// it, nothing is drawn in front of it, and a fin runs beside each side past its corner's range.
TEST(CoverPieces, ASoftBodysTriangleCollapsesBehindIt) {
	const vision::SightTunables				   tunables;
	const vision::SightBody					   trunk = rectangleBody(5000.0, 0.0, 400.0, 400.0, vision::BodyKind::Soft);
	std::vector<ValueTriangle>				   pieces;
	const std::optional<worldview::SoftShadow> shadow = worldview::appendSoftShadow(trunk, {0.0, 0.0}, tunables, kOpenBright, pieces);
	ASSERT_TRUE(shadow.has_value());
	const double foot = strengthOf(tunables) * 400.0 / 3000.0;
	const double length = 4800.0 * 400.0 / (3000.0 - 400.0);
	EXPECT_NEAR(shadow->widthAsSeen, 400.0, 1e-6);
	EXPECT_NEAR(shadow->distance, 4800.0, 1e-6);
	EXPECT_NEAR(shadow->footValue, foot, 1e-9);
	EXPECT_NEAR(shadow->shadowLength, length, 1e-6);

	EXPECT_NEAR(valueOrZero(pieces, {4800.5, 0.0}), foot, 1e-3) << "the foot, on the near face";
	EXPECT_NEAR(valueOrZero(pieces, {5250.0, 0.0}), foot * (1.0 - 450.0 / length), 1e-3) << "inside the body's own footprint";
	EXPECT_NEAR(valueOrZero(pieces, {4800.0 + 0.9 * length, 0.0}), foot * 0.1, 1e-3);
	EXPECT_EQ(valueOrZero(pieces, {4800.0 + length + 20.0, 0.0}), 0.0) << "closed";
	EXPECT_EQ(valueOrZero(pieces, {4700.0, 0.0}), 0.0) << "nothing in front of the body";

	// At 90% of the way the wedge is a tenth of the silhouette's half angle wide, and the fin reaches
	// (shadowEdgeWidthMm / 2) x (range - cornerDistance) / cornerDistance past it.
	const double range = 4800.0 + 0.9 * length;
	const double halfWidth = range * std::tan(0.1 * std::atan(200.0 / 4800.0));
	const double corner = std::hypot(4800.0, 200.0);
	const double fin = 600.0 * (range - corner) / corner;
	EXPECT_GT(valueOrZero(pieces, {range, halfWidth + fin / 2.0}), 0.0) << "inside the fin";
	EXPECT_LT(valueOrZero(pieces, {range, halfWidth + fin / 2.0}), foot * 0.1 + 0.012 / worldview::kSeenDimAlpha);
	EXPECT_EQ(valueOrZero(pieces, {range, halfWidth + fin + 20.0}), 0.0) << "past the fin";
}

// Every point of a sliced triangle and its fins holds the rule to within softShadowToleranceThousandths on
// screen: footValue x (1 - progress) inside the silhouette shrunk by progress, and the side's
// value falling linearly across the fin, sampled along the whole length wherever the slices fall. A
// trunk whose foot is within the tolerance of nothing draws no piece.
TEST(CoverPieces, ASlicedTriangleHoldsTheRuleToTheTolerance) {
	const vision::SightTunables tunables;
	const double tolerance = static_cast<double>(tunables.softShadowToleranceThousandths) / 1000.0 / worldview::kSeenDimAlpha + 1e-6;
	for (const double width : {340.0, 820.0, 1385.0}) {
		for (const double distance : {5000.0, 12000.0}) {
			const vision::SightBody	   trunk = rectangleBody(distance + width / 2.0, 0.0, width, width, vision::BodyKind::Soft);
			std::vector<ValueTriangle> pieces;
			const std::optional<worldview::SoftShadow> shadow =
				worldview::appendSoftShadow(trunk, {0.0, 0.0}, tunables, kOpenBright, pieces);
			ASSERT_TRUE(shadow.has_value());
			const double halfAngle = std::atan2(width / 2.0, distance);
			const double corner = std::hypot(distance, width / 2.0);
			for (double progress = 0.05; progress < 0.97; progress += 0.03) {
				const double range = shadow->distance + progress * shadow->shadowLength;
				const double inside = halfAngle * (1.0 - progress);
				const double value = shadow->footValue * (1.0 - progress);
				for (const double share : {-0.9, -0.5, 0.0, 0.5, 0.9}) {
					EXPECT_NEAR(valueOrZero(pieces, along(share * inside, range)), value, tolerance)
						<< width << " at " << distance << ", " << progress;
				}
				// Across the fin beside the counter-clockwise side, past where it is wider than 5 mm.
				const double finWidth = 600.0 * (range - corner) / corner;
				if (finWidth < 20.0) {
					continue;
				}
				const glm::dvec2 side = along(inside, range);
				const glm::dvec2 outward = glm::dvec2{-std::sin(inside), std::cos(inside)};
				// The curved side is held to the hard side's 5 mm where its fin is narrow, so the rule is read
				// over the points that close.
				const double shift = worldview::kDrawnShadowSliceToleranceMm / finWidth;
				for (const double across : {0.25, 0.5, 0.75}) {
					const double drawnValue = valueOrZero(pieces, side + across * finWidth * outward);
					EXPECT_LE(drawnValue, value * (1.0 - std::max(0.0, across - shift)) + tolerance)
						<< width << " at " << distance << ", " << progress << " across " << across;
					EXPECT_GE(drawnValue, value * (1.0 - std::min(1.0, across + shift)) - tolerance)
						<< width << " at " << distance << ", " << progress << " across " << across;
				}
			}
		}
	}
	std::vector<ValueTriangle>				   faint;
	const std::optional<worldview::SoftShadow> far = worldview::appendSoftShadow(
		rectangleBody(25000.0, 0.0, 50.0, 50.0, vision::BodyKind::Soft), {0.0, 0.0}, tunables, kOpenBright, faint
	);
	ASSERT_TRUE(far.has_value());
	ASSERT_LT(far->footValue, static_cast<double>(tunables.softShadowToleranceThousandths) / 1000.0 / worldview::kSeenDimAlpha);
	EXPECT_TRUE(faint.empty());
}

// Triangles a body, by count, seen face on: a trunk (0.34 m) and a wall stub (0.54 m) at 5, 10, and 20
// m, and a wide oak (1.385 m). The fin's fade, a product, takes |value step| / (4 x tolerance) columns
// a slice; the side's curve takes slices only past what its fin hides.
TEST(CoverPieces, TrianglesABodyByCount) {
	const vision::SightTunables tunables;
	struct Case {
		double		width;
		double		distance;
		std::size_t most;
	};
	for (const Case shape :
		 {Case{340.0, 5000.0, 9},
		  Case{340.0, 10000.0, 9},
		  Case{340.0, 20000.0, 9},
		  Case{540.0, 5000.0, 12},
		  Case{540.0, 10000.0, 12},
		  Case{540.0, 20000.0, 12},
		  Case{1385.0, 5000.0, 37},
		  Case{1385.0, 10000.0, 37},
		  Case{1385.0, 20000.0, 37}}) {
		std::vector<ValueTriangle> pieces;
		worldview::appendSoftShadow(
			rectangleBody(shape.distance + shape.width / 2.0, 0.0, shape.width, shape.width, vision::BodyKind::Soft),
			{0.0, 0.0},
			tunables,
			kOpenBright,
			pieces
		);
		EXPECT_LE(pieces.size(), shape.most) << shape.width << " at " << shape.distance;
		EXPECT_GE(pieces.size(), 3U);
	}
}

// Scaled by width and capped per object: a veteran oak (0.82 m square) seen face on and at its diagonal
// from 5 m, and no soft body darker than the strength allows.
TEST(CoverPieces, ATrunksShadowScalesWithItsWidthAsSeen) {
	const vision::SightTunables				   tunables;
	const double							   strength = strengthOf(tunables);
	std::vector<ValueTriangle>				   pieces;
	const vision::SightBody					   faceOn = rectangleBody(5410.0, 0.0, 820.0, 820.0, vision::BodyKind::Soft);
	const std::optional<worldview::SoftShadow> square = worldview::appendSoftShadow(faceOn, {0.0, 0.0}, tunables, kOpenBright, pieces);
	ASSERT_TRUE(square.has_value());
	EXPECT_NEAR(square->footValue, strength * 820.0 / 3000.0, 0.001);
	EXPECT_NEAR(square->shadowLength, 5000.0 * 820.0 / 2180.0, 1.0) << "1.88 m";

	vision::SightBody diagonal = faceOn;
	for (geometry::OccluderSegment& edge : diagonal.edges) {
		for (Vec2i64* point : {&edge.a, &edge.b}) {
			const double x = static_cast<double>(point->x) - 5410.0;
			const double y = static_cast<double>(point->y);
			*point = {std::llround(5000.0 + 820.0 / std::sqrt(2.0) + (x - y) / std::sqrt(2.0)), std::llround((x + y) / std::sqrt(2.0))};
		}
	}
	const std::optional<worldview::SoftShadow> turned = worldview::appendSoftShadow(diagonal, {0.0, 0.0}, tunables, kOpenBright, pieces);
	ASSERT_TRUE(turned.has_value());
	EXPECT_NEAR(turned->widthAsSeen, 820.0 * std::sqrt(2.0), 2.0);
	EXPECT_NEAR(turned->footValue, strength * 820.0 * std::sqrt(2.0) / 3000.0, 0.001);
	EXPECT_NEAR(turned->shadowLength, 3150.0, 10.0) << "3.15 m";

	for (const double width : {150.0, 600.0, 1390.0}) {
		pieces.clear();
		const std::optional<worldview::SoftShadow> soft = worldview::appendSoftShadow(
			rectangleBody(8000.0, 0.0, 100.0, width, vision::BodyKind::Soft), {0.0, 0.0}, tunables, kOpenBright, pieces
		);
		ASSERT_TRUE(soft.has_value());
		EXPECT_LE(soft->footValue, strength * 1400.0 / 3000.0) << "capped below the opaque threshold over the ray";
		EXPECT_NEAR(soft->footValue, strength * width / 3000.0, 0.002) << "scaled by width";
	}
}

// Limit 1: a pine (0.28 m square) 5 m off, from any angle, darkens visible ground by at most 0.04 on
// screen at its foot, and nothing of it, fins included, is left 1 m behind its near face.
TEST(CoverPieces, LimitOneAPineFiveMetresOff) {
	const vision::SightTunables tunables;
	for (double turn = 0.0; turn <= 90.0; turn += 7.5) {
		const vision::SightBody	   pine = rectangleBody(5000.0, 0.0, 280.0, 280.0, vision::BodyKind::Soft, 1, turn * kDegree);
		std::vector<ValueTriangle> pieces;
		const std::optional<worldview::SoftShadow> shadow = worldview::appendSoftShadow(pine, {0.0, 0.0}, tunables, kOpenBright, pieces);
		ASSERT_TRUE(shadow.has_value());
		EXPECT_LE(shadow->footValue * worldview::kSeenDimAlpha, 0.04) << turn << " degrees";
		for (const ValueTriangle& piece : pieces) {
			for (std::size_t corner = 0; corner < 3; ++corner) {
				if (piece.values[corner] > 0.0F) {
					EXPECT_LE(glm::length(piece.points[corner]), shadow->distance + 1000.0)
						<< turn << " degrees: a piece holding value past 1 m behind";
				}
			}
		}
	}
}

// Limit 3: the widest soft body (just under placedOpaqueLeastDiameterMm) darkens its foot by at most
// 0.1 on screen from any distance, and is gone within its own distance behind it; a veteran oak whose
// triangle runs past the bright rim carries at most 0.05 on screen where the rim cuts it.
TEST(CoverPieces, LimitThreeTheWidestTrunkAndItsStreakToTheRim) {
	const vision::SightTunables tunables;
	const double				widest = static_cast<double>(tunables.placedOpaqueLeastDiameterMm - 1);
	for (const double distance : {1500.0, 5000.0, 10000.0, 20000.0}) {
		std::vector<ValueTriangle>				   pieces;
		const std::optional<worldview::SoftShadow> shadow = worldview::appendSoftShadow(
			rectangleBody(distance + 50.0, 0.0, 100.0, widest, vision::BodyKind::Soft), {0.0, 0.0}, tunables, kOpenBright, pieces
		);
		ASSERT_TRUE(shadow.has_value());
		EXPECT_LE(shadow->footValue * worldview::kSeenDimAlpha, 0.1) << distance;
		EXPECT_LE(shadow->shadowLength, shadow->distance) << distance;
	}

	// His bright shape a 64-gon 29.84 m round him, a veteran oak (1.385 m across as seen) 25 m off: its
	// 21 m triangle meets the rim a fifth of the way along, where it would carry 0.15.
	const std::vector<Vec2i64>				   rim = regularRing(0.0, 0.0, 29840.0, 64);
	std::vector<ValueTriangle>				   pieces;
	const std::optional<worldview::SoftShadow> oak =
		worldview::appendSoftShadow(rectangleBody(25050.0, 0.0, 100.0, 1385.0, vision::BodyKind::Soft), {0.0, 0.0}, tunables, rim, pieces);
	ASSERT_TRUE(oak.has_value());
	const double uncapped = strengthOf(tunables) * 1385.0 / 3000.0 * (1.0 - 4840.0 / (25000.0 * 1385.0 / 1615.0));
	ASSERT_GT(uncapped * worldview::kSeenDimAlpha, 0.05);
	EXPECT_LE(valueOrZero(pieces, {29839.0, 0.0}) * worldview::kSeenDimAlpha, 0.05 + 1e-6);
	EXPECT_GT(valueOrZero(pieces, {29839.0, 0.0}) * worldview::kSeenDimAlpha, 0.04) << "faded to the limit, not dropped";
}

// A trunk past 16 faces (a ring of 40 corners) draws as a square one does: nothing in front of its
// near faces, its foot on them, and the triangle closing behind.
TEST(CoverPieces, ARoundTrunkOfManyFaces) {
	const vision::SightTunables				   tunables;
	const vision::SightBody					   round = bodyOf(regularRing(6000.0, 0.0, 300.0, 40), vision::BodyKind::Soft, 1);
	std::vector<ValueTriangle>				   pieces;
	const std::optional<worldview::SoftShadow> shadow = worldview::appendSoftShadow(round, {0.0, 0.0}, tunables, kOpenBright, pieces);
	ASSERT_TRUE(shadow.has_value());
	EXPECT_NEAR(shadow->distance, 5700.0, 2.0);
	EXPECT_NEAR(shadow->widthAsSeen, 600.0, 5.0);
	EXPECT_NEAR(valueOrZero(pieces, {5701.0, 0.0}), shadow->footValue, 2e-3);
	for (double angle = -2.0; angle <= 2.0; angle += 0.5) {
		const glm::dvec2 offFace = along(angle * kDegree, 5650.0);
		EXPECT_EQ(valueOrZero(pieces, offFace), 0.0) << "in front of the round face at " << angle << " degrees";
	}
	EXPECT_EQ(valueOrZero(pieces, {5700.0 + shadow->shadowLength + 20.0, 0.0}), 0.0);
}

// The band (3.1): past the cap distance its lit side turns asin(widening / cornerDistance) from the ray, and nearer the
// corner it holds at 10 degrees. The fin falls from 1 to 0 across finAngle beyond the lit line.
TEST(CoverPieces, AShadowEdgesBandAndFin) {
	const vision::SightTunables tunables;
	const worldview::ShadowBand far = worldview::shadowBandAt({0.0, 0.0}, {5000.0, 0.0}, 1, 670.0, tunables);
	const double				spread = std::asin(670.0 / 5000.0);
	EXPECT_NEAR(far.litAngle, spread, 1e-9);
	EXPECT_NEAR(far.finAngle, std::atan(1200.0 / 10000.0), 1e-9);

	std::vector<ValueTriangle> pieces;
	worldview::appendShadowBand(far, 30000.0, pieces);
	const glm::dvec2 apex{5000.0, 0.0};
	EXPECT_NEAR(valueOrZero(pieces, along(0.9 * spread, 3000.0, apex)), 1.0, 1e-6) << "the band's lit side";
	EXPECT_NEAR(valueOrZero(pieces, along(spread + far.finAngle / 2.0, 20000.0, apex)), 0.5, 0.02) << "mid fin";
	EXPECT_NEAR(valueOrZero(pieces, along(spread + 0.8 * far.finAngle, 5000.0, apex)), 0.2, 0.02);
	EXPECT_EQ(valueOrZero(pieces, along(spread + far.finAngle + 0.01, 5000.0, apex)), 0.0) << "past the fin";
	EXPECT_EQ(valueOrZero(pieces, along(-0.01, 5000.0, apex)), 0.0) << "past his ray";

	// litTurn -1 mirrors it.
	pieces.clear();
	worldview::appendShadowBand(worldview::shadowBandAt({0.0, 0.0}, {5000.0, 0.0}, -1, 670.0, tunables), 30000.0, pieces);
	EXPECT_NEAR(valueOrZero(pieces, along(-(spread + far.finAngle / 2.0), 20000.0, apex)), 0.5, 0.02);
	EXPECT_EQ(valueOrZero(pieces, along(spread + far.finAngle / 2.0, 20000.0, apex)), 0.0);
	EXPECT_NEAR(valueOrZero(pieces, {8000.0, 0.5}), 1.0, 1e-6) << "the lit side laps past his ray";

	const worldview::ShadowBand near = worldview::shadowBandAt({0.0, 0.0}, {1000.0, 0.0}, 1, 670.0, tunables);
	EXPECT_NEAR(near.litAngle, 10.0 * kDegree, 1e-9) << "capped";
}

// What a block hides (3.1): all past its near face between his rays through the ends, and nothing before it.
TEST(CoverPieces, ABlockHidesTheGroundPastItsNearFace) {
	const glm::dvec2		   eye{4500.0, 0.0};
	worldview::HiddenGround	   hidden;
	hidden.find(std::vector{rectangleBody(5500.0, -1000.0, 1000.0, 2000.0, vision::BodyKind::Opaque)}, eye, 30000.0);
	std::vector<ValueTriangle> pieces;
	worldview::appendHiddenGround(hidden, 30000.0, pieces);
	EXPECT_NEAR(valueOrZero(pieces, {7000.0, -500.0}), 1.0, 1e-6) << "behind the block";
	EXPECT_NEAR(valueOrZero(pieces, {30000.0, -50.0}), 1.0, 1e-6) << "far behind it";
	EXPECT_EQ(valueOrZero(pieces, {7000.0, 50.0}), 0.0) << "beside it";
	EXPECT_EQ(valueOrZero(pieces, {4900.0, -500.0}), 0.0) << "in front of it";
	EXPECT_EQ(valueOrZero(pieces, {3000.0, -500.0}), 0.0) << "behind him";
}

// The corner switch (3.1): the corner followed from him is the tangent vertex on the build corner's
// side; crossing the line of a face moves it along the face, and the band's apex eases there over
// shadowCornerEaseMm of his walk.
TEST(CoverPieces, TheFollowedCornerSwitchesAcrossAFacesLineAndTheApexEases) {
	const vision::SightBody block = rectangleBody(500.0, 500.0, 1000.0, 1000.0, vision::BodyKind::Opaque);
	// Corners 0 (0,0), 1 (1000,0), 2 (1000,1000), 3 (0,1000); from the west the top silhouette corner
	// is 3, its lit side counter-clockwise of its shadow side.
	EXPECT_EQ(worldview::followedCorner(block, 3, 1, {-3000.0, 800.0}), 3U);
	EXPECT_EQ(worldview::followedCorner(block, 3, 1, {-3000.0, 1200.0}), 2U) << "above the top face's line";
	EXPECT_EQ(worldview::followedCorner(block, 2, 1, {-3000.0, 800.0}), 3U) << "and back";

	const std::vector<vision::SightBody>  bodies = {block};
	const std::vector<vision::ShadowEdge> shadowEdges = {{.body = 0, .corner = 3, .litTurn = 1}};
	const Sight sight{.bodies = &bodies, .shadowEdges = &shadowEdges, .leadMm = 670, .reachMm = 30800, .eyeCentre = {-3000, 800}};
	const vision::SightTunables tunables;
	Drawn						drawn;
	drawn.step(sight, 1, {-3000.0, 800.0}, 0.0, tunables);
	ASSERT_EQ(drawn.shadows.edges().size(), 1U);
	EXPECT_TRUE(isAt(drawn.apex(), glm::dvec2(0.0, 1000.0)));
	drawn.step(sight, 1, {-3000.0, 1200.0}, 400.0, tunables);
	EXPECT_EQ(drawn.shadows.edges()[0].followedCorner, 2U);
	EXPECT_TRUE(isAt(drawn.apex(), glm::dvec2(0.0, 1000.0))) << "the switch moves nothing on its frame";
	drawn.step(sight, 1, {-3000.0, 1200.0}, 750.0, tunables);
	EXPECT_TRUE(isAt(drawn.apex(), {500.0, 1000.0})) << "half the ease, half the face";
	drawn.step(sight, 1, {-3000.0, 1200.0}, 1500.0, tunables);
	EXPECT_TRUE(isAt(drawn.apex(), glm::dvec2(1000.0, 1000.0)));

	// A new build whose edge is tagged at the corner the ease reached picks it up where it is.
	const std::vector<vision::ShadowEdge> rebuilt = {{.body = 0, .corner = 2, .litTurn = 1}};
	const Sight next{.bodies = &bodies, .shadowEdges = &rebuilt, .leadMm = 670, .reachMm = 30800, .eyeCentre = {-3000, 1200}};
	drawn.step(next, 2, {-3000.0, 1200.0}, 0.0, tunables);
	EXPECT_TRUE(isAt(drawn.apex(), glm::dvec2(1000.0, 1000.0)));
	EXPECT_EQ(drawn.shadows.edges()[0].ease, 1.0);

	// Next drawn farther off than the ease's walk, then standing: the new build's edge starts at its own corner.
	for (const double walkedMm : {2200.0, 0.0}) {
		drawn.step(sight, 3, {-3000.0, -1000.0}, walkedMm, tunables);
		EXPECT_EQ(drawn.shadows.edges()[0].followedCorner, 3U);
		EXPECT_TRUE(isAt(drawn.apex(), glm::dvec2(0.0, 1000.0)));
		EXPECT_EQ(drawn.shadows.edges()[0].ease, 1.0);
	}

	// A jump drawn first over the old build, then its own build. Between the line of a shallow notch's ends and its
	// near face's line both ends are corners: the old build follows the near one, the new build's edge is the far one.
	const std::vector<Vec2i64>			  notched = {{-2000, -2000}, {2000, -2000}, {2000, 0}, {0, -400}, {-2000, 0}};
	const std::vector<vision::SightBody>  wall = {bodyOf(notched, vision::BodyKind::Opaque, 0)};
	const std::vector<vision::ShadowEdge> nearEnd = {{.body = 0, .corner = 4, .litTurn = 1}};
	const std::vector<vision::ShadowEdge> farEnd = {{.body = 0, .corner = 2, .litTurn = 1}};
	const Sight before{.bodies = &wall, .shadowEdges = &nearEnd, .leadMm = 670, .reachMm = 30800, .eyeCentre = {-5000, -1800}};
	const Sight after{.bodies = &wall, .shadowEdges = &farEnd, .leadMm = 670, .reachMm = 30800, .eyeCentre = {-5000, 200}};
	Drawn		jumping;
	jumping.step(before, 1, {-5000.0, -1800.0}, 0.0, tunables);
	jumping.step(before, 1, {-5000.0, 200.0}, 2000.0, tunables);
	ASSERT_EQ(jumping.shadows.edges()[0].followedCorner, 4U);
	jumping.step(after, 2, {-5000.0, 200.0}, 0.0, tunables);
	EXPECT_EQ(jumping.shadows.edges()[0].followedCorner, 2U);
	EXPECT_TRUE(isAt(jumping.apex(), glm::dvec2(2000.0, 0.0)));
	EXPECT_EQ(jumping.shadows.edges()[0].ease, 1.0);
}

// Limit 8e on a ring of many faces (a 24-sided rock 1 m round, 5 m off): walking south past it, the
// tangent corner moves a corner every 1.3 m or so and each build every 0.5 m tags it from its own eye,
// some builds several corners on from where the apex is easing. The apex never jumps: each frame it
// moves at most the face's length times that frame's walk over shadowCornerEaseMm, and a running ease
// is never dropped for a build's corner.
TEST(CoverPieces, ACornerSwitchOnAManySidedRingNeverSnaps) {
	const std::vector<Vec2i64>			 ring = regularRing(0.0, 0.0, 1000.0, 24);
	const std::vector<vision::SightBody> bodies = {bodyOf(ring, vision::BodyKind::Opaque, 7)};
	const vision::SightTunables			 tunables;
	const double						 face = 2.0 * 1000.0 * std::sin(std::numbers::pi / 24.0);
	// The counter-clockwise-most corner seen from the eye: the lit side is counter-clockwise of it.
	const auto tangentFrom = [&](glm::dvec2 eye) {
		std::uint32_t best = 0;
		double		  bestAngle = -10.0;
		for (std::uint32_t corner = 0; corner < ring.size(); ++corner) {
			const glm::dvec2 offset{static_cast<double>(ring[corner].x) - eye.x, static_cast<double>(ring[corner].y) - eye.y};
			const double	 angle = std::atan2(offset.y, offset.x);
			if (angle > bestAngle) {
				bestAngle = angle;
				best = corner;
			}
		}
		return best;
	};
	constexpr double				kStepMm = 33.0;
	constexpr int					kFramesABuild = 15;
	Drawn							drawn;
	std::vector<vision::ShadowEdge> edges;
	std::uint64_t					revision = 0;
	Vec2i64							buildEye{0, 0};
	std::optional<glm::dvec2>		lastApex;
	int								switches = 0;
	std::uint32_t					lastFollowed = 0;
	for (int frame = 0; frame < 240; ++frame) {
		const glm::dvec2 eye{-5000.0, -2000.0 + kStepMm * static_cast<double>(frame)};
		if (frame % kFramesABuild == 0) {
			edges = {{.body = 0, .corner = tangentFrom(eye), .litTurn = 1}};
			buildEye = {std::llround(eye.x), std::llround(eye.y)};
			++revision;
		}
		const Sight sight{.bodies = &bodies, .shadowEdges = &edges, .leadMm = 670, .reachMm = 30800, .eyeCentre = buildEye};
		drawn.step(sight, revision, eye, frame == 0 ? 0.0 : kStepMm, tunables);
		ASSERT_EQ(drawn.shadows.edges().size(), 1U) << "frame " << frame;
		const worldview::DrawnShadows::EdgeDrawn& edge = drawn.shadows.edges()[0];
		if (lastApex.has_value()) {
			// An ease restarted mid-face runs to a corner at most two faces off.
			EXPECT_LE(
				glm::length(drawn.apex() - *lastApex),
				2.0 * face * kStepMm / static_cast<double>(tunables.shadowCornerEaseMm) + static_cast<double>(kRoundingMm)
			) << "frame "
			  << frame;
			switches += edge.followedCorner != lastFollowed ? 1 : 0;
		}
		lastApex = drawn.apex();
		lastFollowed = edge.followedCorner;
	}
	EXPECT_GE(switches, 3) << "the walk crosses several faces' lines";
}

namespace {

	Vec2i64 whole(glm::dvec2 point) {
		return {std::llround(point.x), std::llround(point.y)};
	}

	// Standard strokes `lengthMm` long end to end from the origin, the first along +x and each next turned `bend`
	// more toward +y, as the walls' own outline has them: the inside of the bends faces +y.
	vision::SightBody bentWall(int strokeCount, double lengthMm, double bend) {
		std::vector<geometry::WallSegment> strokes;
		glm::dvec2						   from{0.0};
		for (int stroke = 0; stroke < strokeCount; ++stroke) {
			const glm::dvec2 to = along(bend * static_cast<double>(stroke), lengthMm, from);
			strokes.push_back({whole(from), whole(to), 100});
			from = to;
		}
		const std::vector<std::vector<geometry::WallGap>> noGaps(strokes.size());
		const geometry::WallPiecesAndOutline			  drawn =
			geometry::wallPiecesAndOutline(strokes, noGaps, geometry::resolveWallBands(strokes, 4.0));
		std::vector<Vec2i64> corners;
		Vec2i64				 at = drawn.outline.front().from;
		do {
			corners.push_back(at);
			at = std::ranges::find(drawn.outline, at, &geometry::OutlineEdge::from)->to;
		} while (at != corners.front() && corners.size() <= drawn.outline.size());
		return bodyOf(corners, vision::BodyKind::Opaque, 0);
	}

	// Whether the straight line from `eye` to `point` crosses none of the body's edges.
	bool isOpen(const vision::SightBody& body, glm::dvec2 eye, glm::dvec2 point) {
		const auto turn = [](glm::dvec2 first, glm::dvec2 second) { return first.x * second.y - first.y * second.x; };
		return std::ranges::none_of(body.edges, [&](const geometry::OccluderSegment& edge) {
			const glm::dvec2 from(edge.a.x, edge.a.y);
			const glm::dvec2 to(edge.b.x, edge.b.y);
			return turn(point - eye, from - eye) * turn(point - eye, to - eye) < 0.0 &&
				   turn(to - from, eye - from) * turn(to - from, point - from) < 0.0;
		});
	}

	double distanceToBody(const vision::SightBody& body, glm::dvec2 point) {
		double least = 1e9;
		for (const geometry::OccluderSegment& edge : body.edges) {
			const glm::dvec2 from(edge.a.x, edge.a.y);
			const glm::dvec2 way = glm::dvec2(edge.b.x, edge.b.y) - from;
			const double	 share = std::clamp(glm::dot(point - from, way) / glm::dot(way, way), 0.0, 1.0);
			least = std::min(least, glm::length(point - from - share * way));
		}
		return least;
	}

	struct WalkPast {
		double worstStepSquareMetres = 0.0; // the floor in sight that a new build darkens or clears at once, by its value
		double worstStepAt = 0.0;			// where he was
		double farthestApexMm = 0.0;		// off the wall
	};

	// Walks an eye across the line of the first stroke, `pastMm` past the wall's end, a frame every 33 mm and a build
	// every 15 frames from its own polygon and tags. Only the bands lit on the side of the bend are read.
	WalkPast walkPast(const vision::SightBody& wall, double pastMm, double way, int phase) {
		const std::vector<vision::SightBody> bodies = {wall};
		const vision::SightTunables			 tunables;
		constexpr double					 kStepMm = 33.0;
		constexpr std::int64_t				 kLeadMm = 670;
		Drawn								 drawn;
		std::vector<vision::ShadowEdge>		 edges;
		std::uint64_t						 revision = 0;
		Vec2i64								 buildEye{0, 0};
		std::vector<glm::dvec2>				 lastApices;
		WalkPast							 result;
		for (int frame = 0; frame < 90; ++frame) {
			const glm::dvec2 eye{-pastMm, way * (kStepMm * static_cast<double>(frame) - 1485.0)};
			const bool		 rebuilt = frame == 0 || (frame + phase) % 15 == 0;
			if (rebuilt) {
				buildEye = whole(eye);
				edges = vision::tagShadowEdges(geometry::computeVisibilityPolygon(buildEye, 30800, wall.edges), buildEye, bodies);
				++revision;
			}
			const Sight sight{.bodies = &bodies, .shadowEdges = &edges, .leadMm = kLeadMm, .reachMm = 30800, .eyeCentre = buildEye};
			drawn.step(sight, revision, eye, frame == 0 ? 0.0 : kStepMm, tunables);
			std::vector<glm::dvec2> apices;
			for (const worldview::DrawnShadows::EdgeDrawn& edge : drawn.shadows.edges()) {
				if (edge.band.litTurn == 1) {
					apices.push_back(drawn.told(edge.band.apex));
					result.farthestApexMm = std::max(result.farthestApexMm, distanceToBody(wall, apices.back()));
				}
			}
			if (rebuilt && frame > 0) {
				// Both from where he stands now, so his own step is not counted.
				const auto bandsFrom = [&](const std::vector<glm::dvec2>& corners) {
					std::vector<ValueTriangle> pieces;
					for (const glm::dvec2& corner : corners) {
						worldview::appendShadowBand(
							worldview::shadowBandAt(eye, corner, 1, static_cast<double>(kLeadMm), tunables), 60000.0, pieces
						);
					}
					return pieces;
				};
				const std::vector<ValueTriangle> now = bandsFrom(apices);
				const std::vector<ValueTriangle> before = bandsFrom(lastApices);
				double							 changed = 0.0;
				for (double x = 50.0; x < 16000.0; x += 200.0) {
					for (double y = -1000.0; y < 6000.0; y += 100.0) {
						if (isOpen(wall, eye, {x, y})) {
							changed += 0.02 * std::abs(valueOrZero(now, {x, y}) - valueOrZero(before, {x, y}));
						}
					}
				}
				if (changed > result.worstStepSquareMetres) {
					result.worstStepSquareMetres = changed;
					result.worstStepAt = eye.y;
				}
			}
			lastApices = apices;
		}
		return result;
	}

	// Whether a build whose edge is at corner `to` takes up the band drawn at corner `from`, rather than starting at `to`.
	bool easesBetween(const std::vector<Vec2i64>& corners, std::uint32_t from, std::uint32_t to, Vec2i64 fromEye, Vec2i64 toEye) {
		const std::vector<vision::SightBody> bodies = {bodyOf(corners, vision::BodyKind::Opaque, 0)};
		const vision::SightTunables			 tunables;
		Drawn								 drawn;
		const auto							 build = [&](std::uint32_t corner, std::uint64_t revision, Vec2i64 eye) {
			 const std::vector<vision::ShadowEdge> edges = {{.body = 0, .corner = corner, .litTurn = 1}};
			 const Sight sight{.bodies = &bodies, .shadowEdges = &edges, .leadMm = 670, .reachMm = 30800, .eyeCentre = eye};
			 drawn.step(sight, revision, glm::dvec2(eye.x, eye.y), 0.0, tunables);
			 EXPECT_EQ(drawn.shadows.edges()[0].followedCorner, corner);
		};
		build(from, 1, fromEye);
		build(to, 2, toEye);
		const bool	  eases = drawn.shadows.edges()[0].ease < 1.0;
		const Vec2i64 start = corners[eases ? from : to];
		EXPECT_TRUE(isAt(drawn.apex(), glm::dvec2(start.x, start.y)));
		return eases;
	}

} // namespace

// A wall bent a little, once or in a curve of several strokes, walked past its end across the bend's inside, both
// ways: his silhouette switches between the wall's two ends across the shallow notch, and no build snaps the band,
// whether it shows both ends, as one does from between the line of the ends and the near stroke's, or skips that.
// Adding or dropping one end's band outright changes up to 50 square metres of the floor he sees.
TEST(CoverPieces, ABentWallsBandNeverSnapsAsHePassesItsEnd) {
	struct Bent {
		int	   strokes;
		double lengthMm;
		double bend;
		double notchMm;
	};
	for (const Bent& bent : {Bent{2, 4000.0, 10.0, 350.0}, Bent{4, 2000.0, 4.0, 280.0}}) {
		const vision::SightBody wall = bentWall(bent.strokes, bent.lengthMm, bent.bend * kDegree);
		for (const double pastMm : {1500.0, 3000.0}) {
			for (const double way : {-1.0, 1.0}) {
				for (const int phase : {0, 4}) {
					const WalkPast walk = walkPast(wall, pastMm, way, phase);
					EXPECT_LT(walk.worstStepSquareMetres, 2.0) << bent.strokes << " strokes, " << pastMm << " past the end, way " << way
															   << ", phase " << phase << ", at y " << walk.worstStepAt;
					EXPECT_LT(walk.farthestApexMm, bent.notchMm + 50.0) << bent.strokes << " strokes";
				}
			}
		}
	}
}

namespace {

	// Two free walls 200 mm thick along y = 5 m with a 900 mm gap between them.
	std::vector<vision::SightBody> wallsWithAGap() {
		return {
			rectangleBody(-39725.0, 5000.0, 2550.0, 200.0, vision::BodyKind::Opaque, 0),
			rectangleBody(-36275.0, 5000.0, 2550.0, 200.0, vision::BodyKind::Opaque, 1)
		};
	}

	// The same gap as the doorway of a closed room north of it, all one body.
	std::vector<vision::SightBody> roomWithADoorway() {
		return {bodyOf(
			{{-37550, 4900},
			 {-34900, 4900},
			 {-34900, 10300},
			 {-41100, 10300},
			 {-41100, 4900},
			 {-38450, 4900},
			 {-38450, 5100},
			 {-40900, 5100},
			 {-40900, 10100},
			 {-35100, 10100},
			 {-35100, 5100},
			 {-37550, 5100}},
			vision::BodyKind::Opaque,
			0
		)};
	}

	// A closed room bent round an inner corner at (4, 4) m, its walls 200 mm thick: four boxes round it and the block in the bend.
	std::vector<vision::SightBody> closedRoomWithABend() {
		return {
			rectangleBody(5000.0, -100.0, 10400.0, 200.0, vision::BodyKind::Opaque, 0),
			rectangleBody(-100.0, 5000.0, 200.0, 10000.0, vision::BodyKind::Opaque, 1),
			rectangleBody(10100.0, 2000.0, 200.0, 4000.0, vision::BodyKind::Opaque, 2),
			rectangleBody(2000.0, 10100.0, 4400.0, 200.0, vision::BodyKind::Opaque, 3),
			rectangleBody(7100.0, 7100.0, 6200.0, 6200.0, vision::BodyKind::Opaque, 4)
		};
	}

	// Where he is on a walk, the bright shape of his last build, and what is drawn.
	class Standing {
	  public:
		Standing(glm::dvec2 eyeMm, const geometry::Ring& lastBright, const Drawn& shown) : eye(eyeMm), bright(lastBright), drawn(shown) {}

		glm::dvec2			  eye{0.0};
		const geometry::Ring& bright;
		const Drawn&		  drawn;

		// How dark his bands draw the ground at a point of the test's.
		[[nodiscard]] double darknessAt(glm::dvec2 point) const { return valueOrZero(drawn.shadows.bandPieces(), there(point)); }
		// The same as the walls beside it take it.
		[[nodiscard]] double besideWallsAt(glm::dvec2 point) const {
			const geometry::Ring	everywhere = {{-60000, -60000}, {60000, -60000}, {60000, 60000}, {-60000, 60000}};
			worldview::DrawnGround ground{
				.bright = everywhere, .rim = {}, .featherMm = 1500.0, .bands = {}, .hidden = &drawn.shadows.hiddenGround()
			};
			std::ranges::transform(drawn.shadows.edges(), std::back_inserter(ground.bands), &worldview::DrawnShadows::EdgeDrawn::band);
			return ground.darknessAt(there(point));
		}

	  private:
		[[nodiscard]] glm::dvec2 there(glm::dvec2 point) const {
			const Vec2i64 place = drawn.shadows.frame().millimeters(testFrame().point(whole(point)));
			return {static_cast<double>(place.x), static_cast<double>(place.y)};
		}
	};

	// Walks an eye straight from `from` to `to`, 100 mm a frame, with a build from its own polygon and tags once it has
	// gone more than 500 mm since the last, from `behindMm` farther on than he is drawn, and hands `look` each frame.
	template <typename Look>
	void walkThrough(
		const std::vector<vision::SightBody>& bodies,
		glm::dvec2							  from,
		glm::dvec2							  to,
		std::int64_t						  leadMm,
		double								  behindMm,
		Look&&								  look
	) {
		constexpr double					   kStepMm = 100.0;
		const vision::SightTunables			   tunables;
		std::vector<geometry::OccluderSegment> occluders;
		for (const vision::SightBody& body : bodies) {
			occluders.insert(occluders.end(), body.edges.begin(), body.edges.end());
		}
		Drawn							drawn;
		geometry::Ring					bright;
		std::vector<vision::ShadowEdge> edges;
		std::uint64_t					revision = 0;
		Vec2i64							buildEye{0, 0};
		const int						steps = static_cast<int>(std::lround(glm::length(to - from) / kStepMm));
		for (int step = 0; step <= steps; ++step) {
			const glm::dvec2 eye = glm::round(from + (to - from) * (static_cast<double>(step) / static_cast<double>(steps)));
			const glm::dvec2 looksFrom = eye + behindMm * glm::normalize(to - from);
			if (step == 0 || glm::length(looksFrom - glm::dvec2(buildEye.x, buildEye.y)) > 500.0) {
				buildEye = whole(looksFrom);
				bright = geometry::computeVisibilityPolygon(buildEye, 30000, occluders);
				edges = vision::tagShadowEdges(bright, buildEye, bodies);
				++revision;
			}
			const Sight sight{.bodies = &bodies, .shadowEdges = &edges, .leadMm = leadMm, .reachMm = 30800, .eyeCentre = buildEye};
			drawn.step(sight, revision, eye, step == 0 ? 0.0 : kStepMm, tunables);
			look(Standing(eye, bright, drawn));
		}
	}

} // namespace

// The ground behind him on the middle line of a gap or a doorway he walks through is in his sight all the way, and no
// shadow sweeps over it, at 1x and 10x.
TEST(CoverPieces, TheGroundBehindHimStaysLitThroughAGap) {
	const glm::dvec2 north{-38000.0, 6000.0};
	const glm::dvec2 south{-38000.0, 4000.0};
	const auto		 expectLit = [](const std::vector<vision::SightBody>& bodies, glm::dvec2 from, glm::dvec2 to, std::vector<double> behindMm) {
		  for (const std::int64_t leadMm : {670, 830, 2200}) {
			  walkThrough(bodies, from, to, leadMm, 0.0, [&](const Standing& standing) {
				  for (const double behind : behindMm) {
					  EXPECT_EQ(standing.darknessAt(standing.eye - glm::normalize(to - from) * behind), 0.0)
						  << bodies.size() << " bodies, lead " << leadMm << ", at y " << standing.eye.y << ", " << behind << " behind";
				  }
			  });
		  }
	};
	expectLit(wallsWithAGap(), north, south, {3000.0, 9000.0});
	expectLit(wallsWithAGap(), south, north, {3000.0, 9000.0});
	expectLit(roomWithADoorway(), north, south, {3000.0});
	expectLit(roomWithADoorway(), south, north, {3000.0, 9000.0});
}

// What is drawn dark (3.1), against exact sight from where he stands: within the last build's bright shape the ground a wall
// hides from him is at 1, wherever the corners' eases are, and ground in his sight is darkened by nothing but a lit side and
// its fin. So too where he is drawn a little behind the place he looked from.
TEST(CoverPieces, TheGroundHiddenFromHimIsDarkAndNoOther) {
	struct Walk {
		std::vector<vision::SightBody> bodies;
		glm::dvec2					   from;
		glm::dvec2					   to;
	};
	const std::vector<Walk> walks = {
		{wallsWithAGap(), {-37200.0, 6200.0}, {-38700.0, 3800.0}},
		{wallsWithAGap(), {-38250.0, 3800.0}, {-37750.0, 6200.0}},
		{wallsWithAGap(), {-34700.0, 3500.0}, {-34500.0, 6500.0}},
		{roomWithADoorway(), {-37300.0, 6300.0}, {-38800.0, 3700.0}},
		{roomWithADoorway(), {-38200.0, 3800.0}, {-37800.0, 7000.0}},
		{{bodyOf(regularRing(-38000.0, 5000.0, 700.0, 12), vision::BodyKind::Opaque, 0)}, {-39200.0, 6500.0}, {-39000.0, 3500.0}},
		{{bentWall(2, 4000.0, 10.0 * kDegree)}, {-1500.0, -1200.0}, {-1500.0, 1200.0}},
		{closedRoomWithABend(), {3700.0, 3500.0}, {5700.0, 3500.0}}, // from the diagonal of its inner corner no build tags an edge
	};
	int seenPoints = 0;
	int hiddenPoints = 0;
	for (std::size_t index = 0; index < walks.size(); ++index) {
		const Walk&							   walk = walks[index];
		std::vector<geometry::OccluderSegment> occluders;
		for (const vision::SightBody& body : walk.bodies) {
			occluders.insert(occluders.end(), body.edges.begin(), body.edges.end());
		}
		for (const auto& [leadMm, behindMm] : {std::pair{670LL, 0.0}, std::pair{2200LL, 0.0}, std::pair{670LL, 100.0}}) {
			walkThrough(walk.bodies, walk.from, walk.to, leadMm, behindMm, [&](const Standing& standing) {
				const geometry::Ring sees = geometry::computeVisibilityPolygon(whole(standing.eye), 30000, occluders);
				const glm::dvec2	 middle = (walk.from + walk.to) / 2.0;
				for (double x = -7310.0; x < 7500.0; x += 1210.0) {
					for (double y = -7290.0; y < 7500.0; y += 1190.0) {
						const glm::dvec2 point = middle + glm::dvec2(x, y);
						if (geometry::pointInPolygon(whole(point), standing.bright) != geometry::PointInPolygon::Inside) {
							continue;
						}
						// Within 20 mm of a shadow's side rounding may put it on either.
						double nearestSide = 1e9;
						for (std::size_t corner = 0; corner < sees.size(); ++corner) {
							const Vec2i64&	 next = sees[(corner + 1) % sees.size()];
							const glm::dvec2 start(sees[corner].x, sees[corner].y);
							const glm::dvec2 way = glm::dvec2(next.x, next.y) - start;
							const double	 share = std::clamp(glm::dot(point - start, way) / glm::dot(way, way), 0.0, 1.0);
							nearestSide = std::min(nearestSide, glm::length(point - start - share * way));
						}
						if (nearestSide < 20.0) {
							continue;
						}
						bool onLitSide = false;
						for (const worldview::DrawnShadows::EdgeDrawn& edge : standing.drawn.shadows.edges()) {
							const glm::dvec2 ray = standing.drawn.told(edge.band.apex) - standing.eye;
							const glm::dvec2 offset = point - standing.drawn.told(edge.band.apex);
							const double	 turn = static_cast<double>(edge.band.litTurn) *
												std::atan2(ray.x * offset.y - ray.y * offset.x, glm::dot(ray, offset));
							onLitSide = onLitSide || (turn > -1e-3 && turn < edge.band.litAngle + edge.band.finAngle + 1e-3);
						}
						const double darkness = standing.darknessAt(point);
						const bool	 seen = geometry::hasLineOfSight(whole(standing.eye), whole(point), 30000, occluders);
						EXPECT_NEAR(standing.besideWallsAt(point), darkness, 0.02)
							<< "beside walls, walk " << index << ", lead " << leadMm << ", from " << standing.eye.x << "," << standing.eye.y
							<< " at " << point.x << "," << point.y;
						if (seen && !onLitSide) {
							++seenPoints;
							EXPECT_EQ(darkness, 0.0) << "seen, walk " << index << ", lead " << leadMm << ", from " << standing.eye.x << ","
													 << standing.eye.y << " at " << point.x << "," << point.y;
						} else if (!seen) {
							++hiddenPoints;
							EXPECT_NEAR(darkness, 1.0, 1e-6) << "hidden, walk " << index << ", lead " << leadMm << ", from " << standing.eye.x
															 << "," << standing.eye.y << " at " << point.x << "," << point.y;
						}
					}
				}
			});
		}
	}
	EXPECT_GT(seenPoints, 5000);
	EXPECT_GT(hiddenPoints, 200);
}

// A shut door's leaf is a body of its own between corners of the wall, so in line with it no build tags a shadow edge on it. Ground his
// last build saw round the wall's end, and that the leaf alone now hides from him, is still dark.
TEST(CoverPieces, AShutDoorHidesTheGroundBehindIt) {
	const std::vector<vision::SightBody> bodies = {
		rectangleBody(150.0, 0.0, 300.0, 200.0, vision::BodyKind::Opaque, 0),
		rectangleBody(2100.0, 0.0, 1800.0, 200.0, vision::BodyKind::Opaque, 1),
		rectangleBody(750.0, 0.0, 900.0, 200.0, vision::BodyKind::Opaque, 2)
	};
	std::vector<geometry::OccluderSegment> occluders;
	for (const vision::SightBody& body : bodies) {
		occluders.insert(occluders.end(), body.edges.begin(), body.edges.end());
	}
	const Vec2i64						  buildEye{-300, -500};
	const Vec2i64						  behind{1000, 2500};
	const geometry::Ring				  bright = geometry::computeVisibilityPolygon(buildEye, 30000, occluders);
	const std::vector<vision::ShadowEdge> edges = vision::tagShadowEdges(bright, buildEye, bodies);
	ASSERT_TRUE(std::ranges::none_of(edges, [](const vision::ShadowEdge& edge) { return edge.body == 2; }));
	ASSERT_EQ(geometry::pointInPolygon(behind, bright), geometry::PointInPolygon::Inside);
	const Sight sight{.bodies = &bodies, .shadowEdges = &edges, .leadMm = 670, .reachMm = 30800, .eyeCentre = buildEye};
	const vision::SightTunables tunables;
	const glm::dvec2			now{250.0, -500.0};
	Drawn						drawn;
	drawn.step(sight, 1, {-300.0, -500.0}, 0.0, tunables);
	drawn.step(sight, 1, now, 550.0, tunables);
	const Standing standing(now, bright, drawn);
	EXPECT_EQ(standing.darknessAt({1000.0, 2500.0}), 1.0);
	EXPECT_EQ(standing.besideWallsAt({1000.0, 2500.0}), 1.0);
}

// Which notches an ease crosses (3.1): one at most 0.6 m deep, however sharp its bend and however many corners it has.
TEST(CoverPieces, AnEaseCrossesOnlyAShallowNotch) {
	for (const std::int64_t half : {700, 2000, 6000}) {
		for (const auto& [depth, eases] : {std::pair<std::int64_t, bool>{590, true}, {610, false}}) {
			// Corner 2 is the notch's far end, the last its near end: a V's one bend between them, a U's two, and a
			// U's with a shallow bend on the way to a deep one.
			const std::vector<std::vector<Vec2i64>> notches = {
				{{-half, -2000}, {half, -2000}, {half, 0}, {0, -depth}, {-half, 0}},
				{{-half, -2000}, {half, -2000}, {half, 0}, {half - 300, -depth}, {300 - half, -depth}, {-half, 0}},
				{{-half, -2000}, {half, -2000}, {half, 0}, {half / 2, -200}, {-half / 2, -depth}, {-half, 0}}
			};
			const Vec2i64 above{-half - 3000, 200};
			const Vec2i64 below{-half - 3000, -200};
			for (const std::vector<Vec2i64>& notched : notches) {
				const auto near = static_cast<std::uint32_t>(notched.size() - 1);
				EXPECT_EQ(easesBetween(notched, 2, near, above, below), eases) << "half " << half << ", depth " << depth << ", " << near;
				EXPECT_EQ(easesBetween(notched, near, 2, below, above), eases) << "half " << half << ", depth " << depth << ", back, " << near;
			}
		}
	}
}

// The drawn shadows reach no farther than the least of drawnShadowReachMm and his bright shape.
TEST(CoverPieces, TheDrawnShadowsReachNoFartherThanTheyCanShow) {
	const std::vector<vision::SightBody> bodies = {
		rectangleBody(5000.0, 0.0, 400.0, 400.0, vision::BodyKind::Soft, 1),
		rectangleBody(15000.0, 0.0, 400.0, 400.0, vision::BodyKind::Soft, 2)
	};
	const std::vector<vision::ShadowEdge> none;
	const Sight			  sight{.bodies = &bodies, .shadowEdges = &none, .leadMm = 670, .reachMm = 30800, .eyeCentre = {0, 0}};
	vision::SightTunables tunables;
	Drawn				  drawn;
	drawn.step(sight, 1, {0.0, 0.0}, 0.0, tunables);
	EXPECT_EQ(drawn.shadows.softBodyCount(), 2U);
	drawn.step(sight, 1, {0.0, 0.0}, 0.0, tunables, 10000.0);
	EXPECT_EQ(drawn.shadows.softBodyCount(), 1U) << "past his bright shape";
	tunables.drawnShadowReachMm = 4000;
	drawn.step(sight, 1, {0.0, 0.0}, 0.0, tunables);
	EXPECT_EQ(drawn.shadows.softBodyCount(), 0U);
	EXPECT_TRUE(drawn.softPieces().empty());
}

namespace {

	// A trunk 5 m off and one 20 m off, and a rock 7 m off with one shadow edge.
	struct Stand {
		std::vector<vision::SightBody> bodies = {
			rectangleBody(5000.0, 3000.0, 400.0, 400.0, vision::BodyKind::Soft, 1),
			rectangleBody(20000.0, -2000.0, 600.0, 600.0, vision::BodyKind::Soft, 2),
			rectangleBody(7000.0, 0.0, 1000.0, 1400.0, vision::BodyKind::Opaque, 3)
		};
		std::vector<vision::ShadowEdge> edges = {{.body = 2, .corner = 3, .litTurn = 1}};
		[[nodiscard]] Sight				sight(Vec2i64 eyeCentre = {0, 0}) const {
			return {.bodies = &bodies, .shadowEdges = &edges, .leadMm = 670, .reachMm = 30800, .eyeCentre = eyeCentre};
		}
	};

	void expectSamePieces(const std::vector<ValueTriangle>& first, const std::vector<ValueTriangle>& second, const char* what) {
		ASSERT_EQ(first.size(), second.size()) << what;
		for (std::size_t piece = 0; piece < first.size(); ++piece) {
			EXPECT_EQ(first[piece].points, second[piece].points) << what;
			EXPECT_EQ(first[piece].values, second[piece].values) << what;
		}
	}

} // namespace

// Each ring falls due when he has walked softShadowRebuildPercent of its nearest distance since it was
// built: the trunk 5.6 m off is in the ring from 4 m, rebuilt every 360 mm, and the one 20 m off in the
// ring from 16 m, every 1,440 mm; builds arriving every 0.5 m with the same bodies make none due, and
// the bands are rebuilt on every frame he moves. A rebuilt ring is a fresh build's from the same point.
TEST(CoverPieces, EachRingKeepsItsCadenceAndTheBandsFollowHim) {
	const Stand					stand;
	const vision::SightTunables tunables;
	ASSERT_EQ(tunables.softShadowRebuildPercent, 10);
	Drawn			   drawn;
	std::array<int, 4> builds{};
	std::size_t		   bandRebuilds = 0;
	constexpr double   kFrameWalkMm = 25.0;
	constexpr int	   kFrames = 160; // 4 m
	std::uint64_t	   revision = 0;
	Vec2i64			   buildEye{0, 0};
	for (int frame = 0; frame <= kFrames; ++frame) {
		const glm::dvec2 eye{0.0, -kFrameWalkMm * static_cast<double>(frame)};
		if (frame % 20 == 0) {
			++revision;
			buildEye = {0, std::llround(eye.y)};
		}
		drawn.step(stand.sight(buildEye), revision, eye, frame == 0 ? 0.0 : kFrameWalkMm, tunables);
		bandRebuilds += drawn.shadows.counts().bandsRebuilt ? 1 : 0;
		Drawn fresh;
		fresh.step(stand.sight(buildEye), revision, eye, 0.0, tunables);
		for (std::size_t ring = 0; ring < worldview::DrawnShadows::kSoftRings; ++ring) {
			if ((drawn.shadows.counts().softChangedRings & (1U << ring)) != 0U) {
				++builds[ring];
				expectSamePieces(fresh.shadows.rings()[ring].pieces, drawn.shadows.rings()[ring].pieces, "a rebuilt ring");
			}
		}
	}
	// The first frame, then every 375 mm (15 frames) and every 1,450 mm (58 frames) of 4 m.
	EXPECT_EQ(builds[1], 1 + 10);
	EXPECT_EQ(builds[3], 1 + 2);
	EXPECT_EQ(bandRebuilds, static_cast<std::size_t>(kFrames) + 1U) << "every frame he moves";
}

// A wood as sight hands it out, rings whose outlines are made as they are drawn, draws what the same trunks do handed out as
// whole bodies: as he comes to stand there, after a new build with some arrived, and with trunks felled since the build.
TEST(CoverPieces, PlacedRingsDrawWhatTheirBodiesWould) {
	const geometry::globe::Planet&	  planet = world::WorldGrid::active().planet();
	geometry::globe::SightBodies	  occluders(planet);
	vision::globe::PlacedSight		  placed(planet, occluders);
	std::vector<nav::globe::ObstacleKey> keys;
	for (int trunk = 0; trunk < 60; ++trunk) {
		const std::vector<Vec2i64> outline = regularRing(0.0, 0.0, 120.0 + 5.0 * trunk, 3U + static_cast<std::size_t>(trunk % 6));
		const glm::dvec2		   at = along(2.4 * trunk, 900.0 + 480.0 * trunk);
		keys.push_back({testFrame().point(Vec2i64{std::llround(at.x), std::llround(at.y)}).place(), trunk});
		placed.add(keys.back(), std::vector<geometry::Ring>{outline}, "Trunk", 0);
	}
	const std::vector<vision::SightBody>  noBodies;
	const std::vector<vision::SoftRing>	  noRings;
	const std::vector<vision::ShadowEdge> noEdges;
	worldview::DrawnShadows				  fromRings;
	worldview::DrawnShadows				  fromBodies;
	std::uint64_t						  frame = 0;
	std::size_t							  pieces = 0;
	for (std::uint64_t build = 1; build <= 3; ++build) {
		const world::Frame eye = world::Frame::at(testFrame().point(Vec2i64{static_cast<std::int64_t>(build) * 500, 0}));
		std::vector<vision::globe::RingInReach> found;
		placed.within(eye.globe(), 30'800, found);
		std::vector<vision::SoftRing>  rings;
		std::vector<vision::SightBody> bodies;
		for (const vision::globe::RingInReach& ring : found) {
			const std::int64_t arrival = ring.serial % 7 == build ? geometry::kFractionOne / 3 : geometry::kFractionOne;
			rings.push_back(
				{.serial = ring.serial, .slot = ring.slot, .centre = ring.centre, .diameterMm = placed.ring(ring.slot).diameterMm, .arrival = arrival}
			);
			bodies.push_back(placed.sightBody(ring, eye.globe(), arrival));
		}
		// One he stands beside, and one far off.
		placed.remove(keys[build]);
		placed.remove(keys[40 + build]);
		const auto step = [&](worldview::DrawnShadows& shadows, const ecs::VisionSystem::SightBodies& sight, Vec2i64 at) {
			shadows.update(sight, build, at, 100.0, false, 1.0 / 60.0, kOpenBright, 30'000.0, kPixelsPerMm, vision::SightTunables{}, frame);
			std::vector<worldview::DrawnShadows::Due> due;
			shadows.appendDue(due);
			for (const worldview::DrawnShadows::Due& ring : due) {
				shadows.build(ring.ring);
			}
			return due.size();
		};
		for (std::int64_t walked = 0; walked < 500; walked += 100) {
			++frame;
			const Vec2i64 at{walked, 0};
			EXPECT_EQ(
				step(
					fromRings,
					{.bodies = &noBodies, .softRings = &rings, .shadowEdges = &noEdges, .leadMm = 670, .reachMm = 30'800, .eye = &eye, .placed = &placed},
					at
				),
				step(fromBodies, {.bodies = &bodies, .softRings = &noRings, .shadowEdges = &noEdges, .leadMm = 670, .reachMm = 30'800, .eye = &eye}, at)
			);
			for (std::size_t ring = 0; ring < worldview::DrawnShadows::kSoftRings; ++ring) {
				const auto& first = fromRings.rings()[ring];
				const auto& second = fromBodies.rings()[ring];
				expectSamePieces(first.pieces, second.pieces, "a ring's pieces");
				ASSERT_EQ(first.drawn.size(), second.drawn.size());
				for (std::size_t body = 0; body < first.drawn.size(); ++body) {
					EXPECT_EQ(first.drawn[body].bodyId, second.drawn[body].bodyId);
					EXPECT_EQ(first.drawn[body].diameterMm, second.drawn[body].diameterMm);
				}
				pieces += first.pieces.size();
			}
		}
		placed.forgetGone(placed.version());
	}
	EXPECT_GT(pieces, 1'000U);
}

// Walking toward a stand that starts out of his reach, each build holding the bodies within 30.8 m of
// its eye: every trunk that comes within reach on the walk has its triangle by the end, with no stop.
TEST(CoverPieces, BodiesEnteringReachOnAWalkAreDrawn) {
	std::vector<vision::SightBody> stand;
	for (std::uint64_t index = 0; index < 20; ++index) {
		stand.push_back(rectangleBody(
			36000.0 + 1500.0 * static_cast<double>(index % 5),
			-6000.0 + 3000.0 * static_cast<double>(index / 5),
			400.0,
			400.0,
			vision::BodyKind::Soft,
			index + 1
		));
	}
	const vision::SightTunables			  tunables;
	const std::vector<vision::ShadowEdge> none;
	std::vector<vision::SightBody>		  inReach;
	Drawn								  drawn;
	std::uint64_t						  revision = 0;
	Vec2i64								  buildEye{0, 0};
	constexpr double					  kStepMm = 33.0;
	glm::dvec2							  eye{0.0, 0.0};
	for (int frame = 0; frame < 600; ++frame) {
		eye = {kStepMm * static_cast<double>(frame), 0.0};
		if (frame % 15 == 0) {
			++revision;
			buildEye = {std::llround(eye.x), 0};
			inReach.clear();
			for (const vision::SightBody& body : stand) {
				if (glm::length(glm::dvec2{static_cast<double>(body.centre.x), static_cast<double>(body.centre.y)} - eye) < 30800.0) {
					inReach.push_back(body);
				}
			}
		}
		const Sight sight{.bodies = &inReach, .shadowEdges = &none, .leadMm = 670, .reachMm = 30800, .eyeCentre = buildEye};
		drawn.step(sight, revision, eye, frame == 0 ? 0.0 : kStepMm, tunables, 29840.0);
	}
	for (const vision::SightBody& body : stand) {
		const double distance = glm::length(glm::dvec2(body.centre.x, body.centre.y) - eye) - 0.5 * static_cast<double>(body.diameterMm);
		if (distance < 29840.0 - 1500.0) {
			EXPECT_NE(drawn.body(body.id), nullptr) << "body " << body.id << " at " << distance;
		}
	}
}

// Standing still: one frame without a step is not a stop; once he has stood a few frames every ring
// built from elsewhere is built from where he stands, so standing it is exact, and then nothing is
// built while nothing changes. A new build that changes a body's arrival rebuilds its ring with its
// foot scaled; one that drops a body (a tree felled) takes its pieces away.
TEST(CoverPieces, StandingStillTheDrawnShadowsAreExactAndFollowTheBuild) {
	Stand						stand;
	const vision::SightTunables tunables;
	Drawn						drawn;
	for (int frame = 0; frame <= 40; ++frame) {
		drawn.step(stand.sight(), 1, {0.0, -25.0 * frame}, frame == 0 ? 0.0 : 25.0, tunables);
	}
	drawn.step(stand.sight(), 1, {0.0, -1000.0}, 0.0, tunables);
	EXPECT_EQ(drawn.shadows.counts().ringsBuilt, 0U) << "a frame without a step";
	drawn.step(stand.sight(), 1, {0.0, -1025.0}, 25.0, tunables);
	const glm::dvec2 still{0.0, -1025.0};
	std::size_t		 builtElsewhere = 0;
	for (const worldview::DrawnShadows::Ring& ring : drawn.shadows.rings()) {
		builtElsewhere += ring.builtFrom != still ? 1 : 0;
	}
	ASSERT_GT(builtElsewhere, 0U);
	std::size_t stopBuilt = 0;
	for (int frame = 0; frame < static_cast<int>(std::ceil(worldview::DrawnShadows::kStillSeconds * 60.0)) + 1; ++frame) {
		stopBuilt += drawn.step(stand.sight(), 1, still, 0.0, tunables);
	}
	EXPECT_EQ(stopBuilt, builtElsewhere) << "he stops";
	Drawn fresh;
	fresh.step(stand.sight(), 1, still, 0.0, tunables);
	expectSamePieces(fresh.softPieces(), drawn.softPieces(), "standing is exact");
	for (int frame = 0; frame < 30; ++frame) {
		EXPECT_EQ(drawn.step(stand.sight(), 1, still, 0.0, tunables), 0U);
		EXPECT_FALSE(drawn.shadows.counts().bandsRebuilt) << "standing still nothing is built";
		EXPECT_EQ(drawn.shadows.counts().softChangedRings, 0U);
	}

	// The near trunk arriving: its foot at half, then whole.
	ASSERT_NE(drawn.body(1), nullptr);
	const double whole = drawn.body(1)->shadow.footValue;
	stand.bodies[0].arrival = geometry::kFractionOne / 2;
	EXPECT_GE(drawn.step(stand.sight(), 2, still, 0.0, tunables), 1U);
	EXPECT_NEAR(drawn.body(1)->shadow.footValue, whole / 2.0, 1e-9);
	stand.bodies[0].arrival = geometry::kFractionOne;
	EXPECT_GE(drawn.step(stand.sight(), 3, still, 0.0, tunables), 1U);
	EXPECT_NEAR(drawn.body(1)->shadow.footValue, whole, 1e-9);

	// The near trunk felled.
	const std::size_t before = drawn.softPieces().size();
	const std::size_t near = drawn.body(1)->pieces;
	stand.bodies.erase(stand.bodies.begin());
	stand.edges = {{.body = 1, .corner = 3, .litTurn = 1}};
	drawn.step(stand.sight(), 4, still, 0.0, tunables);
	EXPECT_EQ(drawn.body(1), nullptr);
	EXPECT_NE(drawn.shadows.counts().softChangedRings, 0U);
	EXPECT_EQ(drawn.softPieces().size(), before - near);
}

// Wall bodies are numbered within one build of the walls' geometry, so after a wall changes the same id
// can name another building. Standing beside one building when another is built: the new build's
// shadow edge, under the old one's id, takes up no ease from the old corner, and a wall stub whose key
// now names another stub elsewhere is drawn where the new stub is.
TEST(CoverPieces, AWallBuiltOrRemovedWhileHeStandsTakesUpNothingOfTheOld) {
	const vision::SightTunables tunables;
	vision::SightBody			first = rectangleBody(3000.0, 2000.0, 2000.0, 300.0, vision::BodyKind::Opaque, 0);
	first.source = vision::SightBody::Source::Wall;
	vision::SightBody stub = rectangleBody(4000.0, -2000.0, 500.0, 150.0, vision::BodyKind::Soft, 1);
	stub.source = vision::SightBody::Source::Wall;
	std::vector<vision::SightBody>	bodies = {first, stub};
	std::vector<vision::ShadowEdge> edges = {{.body = 0, .corner = 3, .litTurn = 1}};
	Drawn							drawn;
	const glm::dvec2				still{0.0, 0.0};
	const auto						sight = [&](Vec2i64 eyeCentre) {
		 return Sight{.bodies = &bodies, .shadowEdges = &edges, .leadMm = 670, .reachMm = 30800, .eyeCentre = eyeCentre};
	};
	for (int frame = 0; frame < 10; ++frame) {
		drawn.step(sight({0, 0}), 1, still, 0.0, tunables);
	}
	ASSERT_EQ(drawn.shadows.edges().size(), 1U);
	ASSERT_NE(drawn.body(1), nullptr);
	const double oldStubDistance = drawn.body(1)->shadow.distance;

	// A new building far off takes id 0, the first is now id 2, and the stub's id 1 names a stub 9 m off.
	vision::SightBody second = rectangleBody(-9000.0, 6000.0, 3000.0, 300.0, vision::BodyKind::Opaque, 0);
	second.source = vision::SightBody::Source::Wall;
	vision::SightBody moved = rectangleBody(9000.0, 0.0, 500.0, 150.0, vision::BodyKind::Soft, 1);
	moved.source = vision::SightBody::Source::Wall;
	first.id = 2;
	bodies = {second, moved, first};
	edges = {{.body = 0, .corner = 2, .litTurn = 1}, {.body = 2, .corner = 3, .litTurn = 1}};
	drawn.step(sight({0, 0}), 2, still, 0.0, tunables);
	ASSERT_EQ(drawn.shadows.edges().size(), 2U);
	EXPECT_EQ(drawn.shadows.edges()[0].ease, 1.0) << "no ease taken up from the other building";
	const Vec2i64 followed = second.edges[drawn.shadows.edges()[0].followedCorner].a;
	EXPECT_TRUE(isAt(drawn.apex(), glm::dvec2(followed.x, followed.y))) << "at the new building's own corner";
	ASSERT_NE(drawn.body(1), nullptr);
	EXPECT_GT(drawn.body(1)->shadow.distance, oldStubDistance + 3000.0) << "the stub is the new one, 9 m off";

	// The stub removed.
	bodies = {second, first};
	edges = {{.body = 0, .corner = 2, .litTurn = 1}, {.body = 1, .corner = 3, .litTurn = 1}};
	drawn.step(sight({0, 0}), 3, still, 0.0, tunables);
	EXPECT_EQ(drawn.body(1), nullptr);
	EXPECT_TRUE(drawn.softPieces().empty());
}

// His reach follows his bright rim, which moves on most frames he walks in forest: a step that moves it
// without taking a body in or out, past the nearest ring's cadence and short of the next, re-dues the
// nearest ring alone.
TEST(CoverPieces, AMovingRimReDuesOnlyTheRingsItCrosses) {
	const std::vector<vision::SightBody> bodies = {
		rectangleBody(2000.0, 500.0, 300.0, 300.0, vision::BodyKind::Soft, 1),
		rectangleBody(10000.0, 2000.0, 400.0, 400.0, vision::BodyKind::Soft, 2),
		rectangleBody(20000.0, -3000.0, 500.0, 500.0, vision::BodyKind::Soft, 3)
	};
	const std::vector<vision::ShadowEdge> none;
	const Sight					sight{.bodies = &bodies, .shadowEdges = &none, .leadMm = 670, .reachMm = 30800, .eyeCentre = {0, 0}};
	const vision::SightTunables tunables;
	Drawn						drawn;
	drawn.step(sight, 1, {0.0, 0.0}, 0.0, tunables, 28000.0);
	drawn.step(sight, 1, {0.0, -150.0}, 150.0, tunables, 27900.0);
	EXPECT_EQ(drawn.shadows.counts().ringsBuilt, 1U);
	EXPECT_EQ(drawn.shadows.counts().softChangedRings, 1U) << "the nearest ring";
	drawn.step(sight, 1, {0.0, -150.0}, 0.0, tunables, 19000.0);
	EXPECT_EQ(drawn.shadows.counts().softChangedRings, 1U << 3U) << "the rim crossing the far trunk";
}

// Under a starved queue a body leaving a ring stays in it until the ring that now holds it has been
// built with it: walking away from a trunk until it passes the 4 to 8 m ring, building that ring alone.
TEST(CoverPieces, ABodyLeavingARingStaysUntilItsNewRingHoldsIt) {
	const std::vector<vision::SightBody>  bodies = {rectangleBody(7000.0, 0.0, 300.0, 300.0, vision::BodyKind::Soft, 1)};
	const std::vector<vision::ShadowEdge> none;
	const Sight					sight{.bodies = &bodies, .shadowEdges = &none, .leadMm = 670, .reachMm = 30800, .eyeCentre = {0, 0}};
	const vision::SightTunables tunables;
	worldview::DrawnShadows		shadows;
	std::uint64_t				frame = 1;
	const SightThere			there(sight);
	const auto					update = [&](double eyeX, double walked) {
		 shadows.update(*there, 1, {std::llround(eyeX), 0}, walked, false, 1.0 / 60.0, kOpenBright, 30000.0, kPixelsPerMm, tunables, frame++);
	};
	update(0.0, 0.0);
	for (std::size_t ring = 0; ring < worldview::DrawnShadows::kSoftRings; ++ring) {
		shadows.build(ring);
	}
	const auto holds = [&](std::size_t ring) {
		return std::ranges::any_of(shadows.rings()[ring].drawn, [](const auto& drawn) { return drawn.bodyId == 1U; });
	};
	ASSERT_TRUE(holds(1));
	ASSERT_FALSE(holds(2));
	for (double eyeX = -100.0; eyeX >= -3000.0; eyeX -= 100.0) {
		update(eyeX, 100.0);
		shadows.build(1);
		EXPECT_TRUE(holds(1)) << "at " << eyeX << ": its new ring has not been built with it";
	}
	shadows.build(2);
	ASSERT_TRUE(holds(2));
	update(-3100.0, 100.0);
	shadows.build(1);
	EXPECT_FALSE(holds(1)) << "now that ring two holds it";
}

// A crawl is not a stop: a colonist creeping at 0.03 m/s, at 60 and at 144 frames a second, never stays
// within kStillMm of one point for kStillSeconds, so no frame rebuilds his rings as a stop does, and his
// 60 mm in two seconds is short of the nearest ring's 100 mm cadence.
TEST(CoverPieces, ACrawlIsNotAStop) {
	const Stand					stand;
	const vision::SightTunables tunables;
	for (const double framesPerSecond : {60.0, 144.0}) {
		Drawn drawn;
		for (int frame = 0; frame < 30; ++frame) {
			drawn.step(stand.sight(), 1, {0.0, 0.0}, 0.0, tunables, 30000.0, 1.0 / framesPerSecond);
		}
		const double stepMm = 30.0 / framesPerSecond;
		std::size_t	 built = 0;
		for (int frame = 1; frame <= static_cast<int>(2.0 * framesPerSecond); ++frame) {
			drawn.step(stand.sight(), 1, {0.0, -stepMm * frame}, stepMm, tunables, 30000.0, 1.0 / framesPerSecond);
			built += drawn.shadows.counts().ringsBuilt;
		}
		EXPECT_EQ(built, 0U) << framesPerSecond << " frames a second";
	}
}

// A wall renumbering leaves an unrelated building's running ease alone: the block's ease is half way
// along its face when a new build gives its id to another building, and the ease runs on from there.
TEST(CoverPieces, ARenumberingKeepsAnotherBuildingsEase) {
	vision::SightBody block = rectangleBody(500.0, 500.0, 1000.0, 1000.0, vision::BodyKind::Opaque, 1);
	block.source = vision::SightBody::Source::Wall;
	vision::SightBody other = rectangleBody(-6000.0, -9000.0, 3000.0, 300.0, vision::BodyKind::Opaque, 0);
	other.source = vision::SightBody::Source::Wall;
	std::vector<vision::SightBody>	bodies = {other, block};
	std::vector<vision::ShadowEdge> edges = {{.body = 1, .corner = 3, .litTurn = 1}};
	const auto						sight = [&](Vec2i64 eyeCentre) {
		 return Sight{.bodies = &bodies, .shadowEdges = &edges, .leadMm = 670, .reachMm = 30800, .eyeCentre = eyeCentre};
	};
	const vision::SightTunables tunables;
	Drawn						drawn;
	drawn.step(sight({-3000, 800}), 1, {-3000.0, 800.0}, 0.0, tunables);
	drawn.step(sight({-3000, 800}), 1, {-3000.0, 1200.0}, 400.0, tunables);
	drawn.step(sight({-3000, 800}), 1, {-3000.0, 1200.0}, 750.0, tunables);
	ASSERT_EQ(drawn.shadows.edges().size(), 1U);
	const glm::dvec2 apex = drawn.apex();
	ASSERT_NEAR(drawn.shadows.edges()[0].ease, 0.5, 1e-9);

	block.id = 0;
	other.id = 1;
	bodies = {block, other};
	edges = {{.body = 0, .corner = 2, .litTurn = 1}};
	drawn.step(sight({-3000, 1200}), 2, {-3000.0, 1200.0}, 0.0, tunables);
	ASSERT_EQ(drawn.shadows.edges().size(), 1U);
	EXPECT_NEAR(drawn.shadows.edges()[0].ease, 0.5, 1e-9) << "the ease taken up, not started again";
	EXPECT_TRUE(isAt(drawn.apex(), apex));
}

// Walking west past a room's north-west corner, the silhouette's west end switches from that corner to
// the south-west one along the west face, which is three edges (a junction's short end at each corner
// and the wall between). A build lands one frame after the switch, its edge tagged at the south-west
// corner while the apex has eased only 114 mm, still on the north-west junction's short end: the face is
// the whole straight run, so the build takes the ease up and the apex never jumps. Each frame it moves
// at most the face's 5.2 m times that frame's walk over shadowCornerEaseMm.
TEST(CoverPieces, ACornerSwitchAlongARoomsFaceNeverSnaps) {
	// The room's outer outline, 7 x 5 m inside walls 0.2 m thick, counter-clockwise.
	const std::vector<Vec2i64> outline = {
		{20900, 4900},
		{21100, 4900},
		{27900, 4900},
		{28100, 4900},
		{28100, 5100},
		{28100, 9900},
		{28100, 10100},
		{27900, 10100},
		{21100, 10100},
		{20900, 10100},
		{20900, 9900},
		{20900, 5100}
	};
	std::vector<vision::SightBody> bodies = {bodyOf(outline, vision::BodyKind::Opaque, 3)};
	bodies[0].source = vision::SightBody::Source::Wall;
	const vision::SightTunables tunables;
	constexpr double			kStepMm = 33.0;
	constexpr int				kFramesABuild = 15;
	// Frame 104 is the first west of the face's line at x = 20.9 m, and a build lands at frame 105.
	constexpr double kStartMm = 20900.0 + kStepMm * 104.0 - 10.0;
	const auto		 eyeAt = [&](int frame) {
		  return glm::dvec2{kStartMm - kStepMm * static_cast<double>(frame), 0.0};
	};
	// The silhouette's end on the west side, from the first eye, and that end's corner from each build's.
	const std::optional<vision::Silhouette> first = vision::silhouetteFrom(bodies[0], eyeAt(0));
	ASSERT_TRUE(first.has_value());
	const bool westIsClockwise = outline[first->clockwise].x < outline[first->counterClockwise].x;
	const int  litTurn = westIsClockwise ? -1 : 1;
	ASSERT_EQ(outline[westIsClockwise ? first->clockwise : first->counterClockwise], (Vec2i64{20900, 4900}));

	const double maxStep = 5200.0 * kStepMm / static_cast<double>(tunables.shadowCornerEaseMm) + static_cast<double>(kRoundingMm);
	Drawn		 drawn;
	std::vector<vision::ShadowEdge> edges;
	std::uint64_t					revision = 0;
	Vec2i64							buildEye{0, 0};
	std::optional<glm::dvec2>		lastApex;
	for (int frame = 0; frame < 170; ++frame) {
		const glm::dvec2 eye = eyeAt(frame);
		if (frame % kFramesABuild == 0) {
			const std::optional<vision::Silhouette> silhouette = vision::silhouetteFrom(bodies[0], eye);
			ASSERT_TRUE(silhouette.has_value());
			edges = {{.body = 0, .corner = westIsClockwise ? silhouette->clockwise : silhouette->counterClockwise, .litTurn = litTurn}};
			buildEye = {std::llround(eye.x), std::llround(eye.y)};
			++revision;
		}
		const Sight sight{.bodies = &bodies, .shadowEdges = &edges, .leadMm = 670, .reachMm = 30800, .eyeCentre = buildEye};
		drawn.step(sight, revision, eye, frame == 0 ? 0.0 : kStepMm, tunables);
		ASSERT_EQ(drawn.shadows.edges().size(), 1U) << "frame " << frame;
		const glm::dvec2 apex = drawn.apex();
		if (lastApex.has_value()) {
			EXPECT_LE(glm::length(apex - *lastApex), maxStep) << "frame " << frame;
		}
		lastApex = apex;
	}
	EXPECT_TRUE(isAt(*lastApex, glm::dvec2(20900.0, 10100.0))) << "the ease reached the south-west corner";
}

namespace {

	// Whether `point` lies in the ring `corners` or on its boundary, as near as frames round.
	bool inOrOnRing(const std::vector<Vec2i64>& corners, glm::dvec2 point) {
		bool inside = false;
		for (std::size_t corner = 0; corner < corners.size(); ++corner) {
			const glm::dvec2 from{static_cast<double>(corners[corner].x), static_cast<double>(corners[corner].y)};
			const glm::dvec2 to{
				static_cast<double>(corners[(corner + 1) % corners.size()].x), static_cast<double>(corners[(corner + 1) % corners.size()].y)
			};
			const glm::dvec2 along = to - from;
			const double	 share = std::clamp(glm::dot(point - from, along) / glm::dot(along, along), 0.0, 1.0);
			if (glm::length(point - (from + share * along)) <= static_cast<double>(kRoundingMm)) {
				return true;
			}
			if ((from.y > point.y) != (to.y > point.y) && point.x < from.x + (point.y - from.y) / (to.y - from.y) * (to.x - from.x)) {
				inside = !inside;
			}
		}
		return inside;
	}

	// A build tags the shadow edge at `first` from `firstEye`; the next, after he walks to `secondEye`,
	// tags it at `second` across a notch. Every apex drawn over the walk after lies on the body or in it,
	// never across the notch's open ground.
	void expectNoEaseAcrossTheNotch(
		const std::vector<Vec2i64>& corners,
		std::uint32_t				first,
		std::uint32_t				second,
		glm::dvec2					firstEye,
		glm::dvec2					secondEye
	) {
		const std::vector<vision::SightBody> bodies = {bodyOf(corners, vision::BodyKind::Opaque, 5)};
		const vision::SightTunables			 tunables;
		// The end of the silhouette that is `first` from the first eye is `second` from the second.
		const std::optional<vision::Silhouette> before = vision::silhouetteFrom(bodies[0], firstEye);
		const std::optional<vision::Silhouette> after = vision::silhouetteFrom(bodies[0], secondEye);
		ASSERT_TRUE(before.has_value() && after.has_value());
		const bool clockwise = before->clockwise == first;
		ASSERT_EQ(clockwise ? before->clockwise : before->counterClockwise, first);
		ASSERT_EQ(clockwise ? after->clockwise : after->counterClockwise, second);
		const int litTurn = clockwise ? -1 : 1;

		std::vector<vision::ShadowEdge> edges = {{.body = 0, .corner = first, .litTurn = litTurn}};
		const auto						sight = [&](glm::dvec2 eye) {
			 return Sight{
									 .bodies = &bodies,
									 .shadowEdges = &edges,
									 .leadMm = 670,
									 .reachMm = 30800,
									 .eyeCentre = {std::llround(eye.x), std::llround(eye.y)}
			 };
		};
		Drawn drawn;
		drawn.step(sight(firstEye), 1, firstEye, 0.0, tunables);
		edges = {{.body = 0, .corner = second, .litTurn = litTurn}};
		for (int frame = 1; frame <= 60; ++frame) {
			const glm::dvec2 eye = secondEye;
			drawn.step(sight(eye), 2, eye, 33.0, tunables);
			ASSERT_EQ(drawn.shadows.edges().size(), 1U);
			const glm::dvec2 apex = drawn.apex();
			EXPECT_TRUE(inOrOnRing(corners, apex)) << "frame " << frame << ", apex " << apex.x << "," << apex.y;
		}
	}

} // namespace

// An L whose notch is its +x +y quarter: a build tags its tip (6, 2) m, the next, past the line
// through the two tips, tags the other tip (2, 6) m, two faces on round the notch's inside corner. The
// ease is not taken up across the notch, which would carry the apex over its open ground; the band
// starts at the new tip.
TEST(CoverPieces, AnEaseNeverCrossesAnLsNotch) {
	const std::vector<Vec2i64> corners = {{0, 0}, {6000, 0}, {6000, 2000}, {2000, 2000}, {2000, 6000}, {0, 6000}};
	expectNoEaseAcrossTheNotch(corners, 2, 4, {10000.0, -2500.0}, {10000.0, -1500.0});

	// Nor from one arm's inner tip to the other's outer one, round the outer corner and the first arm's end cap.
	const std::vector<Vec2i64> thin = {{0, -100}, {4100, -100}, {4100, 4000}, {3900, 4000}, {3900, 100}, {0, 100}};
	EXPECT_FALSE(easesBetween(thin, 5, 2, {-3000, -200}, {-3000, 5000}));
	EXPECT_FALSE(easesBetween(thin, 2, 5, {-3000, 5000}, {-3000, -200}));
}

// Close round a thin wall's end (4 m long, 0.15 m thick), a build tags the silhouette's end at the far
// corner of the face he has been looking along, (0, -0.075) m, and the next, after he has crossed the
// lines of both faces at the near end, tags the end's other corner (4, 0.075) m: the switch skips the
// end cap. The cap's corner is convex, so the running ease is taken up, and the apex never moves more in
// a frame than the ease allows across the wall's diagonal; it never snaps the wall's length.
TEST(CoverPieces, AnEaseRoundAThinWallsEndNeverSnaps) {
	const std::vector<vision::SightBody> bodies = {rectangleBody(2000.0, 0.0, 4000.0, 150.0, vision::BodyKind::Opaque)};
	const vision::SightTunables			 tunables;
	const glm::dvec2					 firstEye{4400.0, -100.0};
	const glm::dvec2					 secondEye{3900.0, 400.0};
	ASSERT_EQ(vision::silhouetteFrom(bodies[0], firstEye)->counterClockwise, 0U);
	ASSERT_EQ(vision::silhouetteFrom(bodies[0], secondEye)->counterClockwise, 2U);
	std::vector<vision::ShadowEdge> edges = {{.body = 0, .corner = 0, .litTurn = 1}};
	const auto						sight = [&](glm::dvec2 eye) {
		 return Sight{
								 .bodies = &bodies,
								 .shadowEdges = &edges,
								 .leadMm = 670,
								 .reachMm = 30800,
								 .eyeCentre = {std::llround(eye.x), std::llround(eye.y)}
		 };
	};
	constexpr double kStepMm = 33.0;
	const double	 maxStep =
		std::hypot(4000.0, 150.0) * kStepMm / static_cast<double>(tunables.shadowCornerEaseMm) + static_cast<double>(kRoundingMm);
	Drawn drawn;
	drawn.step(sight(firstEye), 1, firstEye, 0.0, tunables);
	glm::dvec2 last = drawn.apex();
	ASSERT_TRUE(isAt(last, glm::dvec2(0.0, -75.0)));
	edges = {{.body = 0, .corner = 2, .litTurn = 1}};
	for (int frame = 1; frame <= 60; ++frame) {
		drawn.step(sight(secondEye), 2, secondEye, kStepMm, tunables);
		ASSERT_EQ(drawn.shadows.edges().size(), 1U);
		const glm::dvec2 apex = drawn.apex();
		EXPECT_LE(glm::length(apex - last), maxStep) << "frame " << frame;
		last = apex;
	}
	EXPECT_TRUE(isAt(last, glm::dvec2(4000.0, 75.0))) << "the ease reached the new corner";
}

// A U whose notch opens on its +y side: walking across the line of its two outer tips, the silhouette's
// end switches from (0, 6) m to (6, 6) m, five faces apart round the notch, and the ease is not taken
// across its mouth.
TEST(CoverPieces, AnEaseNeverCrossesAUsNotch) {
	const std::vector<Vec2i64> corners = {
		{0, 0}, {6000, 0}, {6000, 6000}, {4000, 6000}, {4000, 2000}, {2000, 2000}, {2000, 6000}, {0, 6000}
	};
	expectNoEaseAcrossTheNotch(corners, 7, 2, {12000.0, 6300.0}, {12000.0, 5700.0});
}

namespace {

	constexpr glm::dvec2 kWallLift{0.0, -900.0};
	constexpr double	 kWallTaper = 0.2;

	// Someone who sees the walls: where he stands and the ground bright to him.
	struct Viewer {
		glm::dvec2	   eye{0.0};
		geometry::Ring bright;
	};

	// A built wall along its middle line.
	struct PlanWall {
		Vec2i64							   from;
		Vec2i64							   to;
		std::int64_t					   halfMm = 100;
		std::vector<worldview::WallOpening> openings{};
		bool							   isBuilt = true;
	};

	// Of a plan, the first `seenWalls` of it seen, or all.
	worldview::StandingWalls standingWalls(const std::vector<PlanWall>& plan, std::size_t seenWalls = 100, const std::vector<Viewer>& viewers = {}) {
		construction::WallGraphShape					  shape;
		std::vector<std::vector<worldview::WallOpening>> openings;
		for (const PlanWall& wall : plan) {
			shape.segments.push_back(shape.segments.size() + 1);
			shape.geometrySegments.push_back({wall.from, wall.to, wall.halfMm});
			shape.taperMm.push_back(std::llround(kWallTaper * 2.0 * static_cast<double>(wall.halfMm)));
			shape.built.push_back(wall.isBuilt ? 1 : 0);
			openings.push_back(wall.openings);
		}
		shape.bands = geometry::resolveWallBands(shape.geometrySegments, geometry::kDefaultMiterLimit);
		const worldview::StandingRun run = worldview::standingRun(shape, openings);
		worldview::SeenRun			 seen{.run = &run, .walls = std::span(shape.segments).first(std::min(seenWalls, plan.size()))};
		std::vector<std::vector<glm::dvec2>> lit;
		for (const Viewer& viewer : viewers) {
			std::ranges::transform(viewer.bright, std::back_inserter(lit.emplace_back()), [](const Vec2i64& point) {
				return glm::dvec2(static_cast<double>(point.x), static_cast<double>(point.y));
			});
		}
		seen.cover(kWallLift, lit);
		return worldview::StandingWalls(std::span(&seen, 1));
	}

	// By viewers who see the first `seenWalls` walls, or all.
	std::vector<ValueTriangle> drawnWalls(
		const std::vector<PlanWall>& plan, const std::vector<Viewer>& viewers, std::size_t seenWalls = 100, const std::vector<construction::OpeningId>& openDoors = {}
	) {
		const worldview::StandingWalls		walls = standingWalls(plan, seenWalls, viewers);
		std::vector<construction::SegmentId> seen(std::min(seenWalls, plan.size()));
		std::iota(seen.begin(), seen.end(), construction::SegmentId{1});
		std::vector<double>			   darkness(walls.readings().size(), 1.0);
		for (const Viewer& viewer : viewers) {
			const worldview::DrawnGround ground{.bright = viewer.bright, .rim = {}, .featherMm = 1500.0, .bands = {}};
			for (std::size_t wall = 0; wall < walls.size(); ++wall) {
				const auto [first, last] = walls.isAnyOf(wall, seen) ? walls.readingsOf(wall) : std::pair<std::size_t, std::size_t>{};
				for (std::size_t index = first; index < last; ++index) {
					const worldview::WallReading& reading = walls.readings()[index];
					darkness[index] = std::min(darkness[index], std::max(reading.hiddenFrom(viewer.eye), ground.darknessAt(reading.ground)));
				}
			}
		}
		std::vector<ValueTriangle> pieces;
		walls.append(darkness, openDoors, kWallLift, pieces);
		return pieces;
	}

	// The value the last piece painted over the point leaves there, or nothing when none covers it.
	std::optional<double> paintedAt(const std::vector<ValueTriangle>& pieces, glm::dvec2 point) {
		for (std::size_t index = pieces.size(); index-- > 0;) {
			if (const std::optional<double> value = valueAt({pieces[index]}, point)) {
				return value;
			}
		}
		return std::nullopt;
	}

} // namespace

// A wall 4 m long and 200 mm thick with a corner at its east end and a wall north from there, standing 900 mm up the
// screen, and ground in sight on one side only: its face and its top are each lit or dark whole, and light fades along the
// top of the wall nobody sees; nothing past what is drawn of it is covered.
TEST(CoverPieces, ASeenWallsFaceIsLitOrDarkFromFootToTop) {
	const std::vector<PlanWall> walls = {{.from = {0, 100}, .to = {4100, 100}}, {.from = {4100, 100}, .to = {4100, -4000}}};
	const Viewer south{.eye = {2000.0, 3000.0}, .bright = {{-9000, 200}, {9000, 200}, {9000, 9000}, {-9000, 9000}}};
	const Viewer north{.eye = {2000.0, -3000.0}, .bright = {{-9000, -9000}, {4000, -9000}, {4000, 0}, {-9000, 0}}};

	const std::vector<ValueTriangle> fromSouth = drawnWalls(walls, {south});
	EXPECT_EQ(paintedAt(fromSouth, {2000.0, 190.0}), 0.0) << "the foot of its face";
	EXPECT_EQ(paintedAt(fromSouth, {2000.0, -600.0}), 0.0) << "high on its face";
	EXPECT_EQ(paintedAt(fromSouth, {2000.0, -800.0}), 0.0) << "its top";
	EXPECT_EQ(paintedAt(fromSouth, {4100.0, -800.0}), 0.0) << "the corner's top";
	EXPECT_NEAR(paintedAt(fromSouth, {4100.0, -1200.0}).value_or(-1.0), 0.5, 0.01) << "300 mm on, half the fade";
	EXPECT_EQ(paintedAt(fromSouth, {4100.0, -2000.0}), 1.0) << "the top of the wall he sees nothing of";
	EXPECT_FALSE(paintedAt(fromSouth, {2000.0, -870.0}).has_value()) << "past the top's far edge, which leans in by 40 mm";
	EXPECT_EQ(paintedAt(fromSouth, {2000.0, 201.0}), 0.0) << "over the edge of the lit ground at its foot";
	EXPECT_FALSE(paintedAt(fromSouth, {2000.0, 210.0}).has_value()) << "the ground before it";
	EXPECT_EQ(paintedAt(fromSouth, {5.0, -800.0}), 0.0) << "its top, to the wall's open end";
	EXPECT_EQ(paintedAt(fromSouth, {5.0, -600.0}), 0.0) << "and its face";

	const std::vector<ValueTriangle> oneSeen = drawnWalls(walls, {south}, 1);
	EXPECT_EQ(paintedAt(oneSeen, {2000.0, -800.0}), 0.0) << "its top, the other wall unseen";
	EXPECT_EQ(paintedAt(oneSeen, {4100.0, -800.0}), 0.0) << "and the corner's";
	EXPECT_EQ(paintedAt(oneSeen, {4100.0, -1040.0}), 1.0) << "whose light stops where the unseen wall's top begins";
	EXPECT_EQ(paintedAt(oneSeen, {4100.0, -2000.0}), 1.0) << "the unseen wall is dark, whatever ground it is drawn over";

	const std::vector<ValueTriangle> fromNorth = drawnWalls(walls, {north});
	EXPECT_EQ(paintedAt(fromNorth, {2000.0, -800.0}), 0.0) << "its top";
	for (const double up : {190.0, 100.0, -300.0, -650.0}) {
		EXPECT_DOUBLE_EQ(paintedAt(fromNorth, {2000.0, up}).value_or(-1.0), 1.0) << "the face he is behind, over dark ground and lit alike, at " << up;
	}
	EXPECT_FALSE(paintedAt(fromNorth, {2000.0, 201.0}).has_value()) << "and nothing dark on the ground at its foot";
	EXPECT_EQ(paintedAt(drawnWalls(walls, {north, south}), {2000.0, -300.0}), 0.0) << "seen by one of two";
	EXPECT_EQ(paintedAt(drawnWalls(walls, {}), {2000.0, -800.0}), 1.0) << "seen by nobody";
}

// A house goes up wall by wall: what is built of a corner, a crossing or a run is covered, and the walls only planned are not.
TEST(CoverPieces, ABuiltWallBesideAPlannedOneIsCoveredAlone) {
	const Viewer around{.eye = {-1000.0, 3000.0}, .bright = {{-9000, -9000}, {9000, -9000}, {9000, 9000}, {-9000, 9000}}};
	for (const glm::dvec2 planned : {glm::dvec2{0, 3000}, {0, -3000}, {3000, 0}, {3000, 700}, {-2000, 2500}}) {
		for (const bool plannedFirst : {false, true}) {
			std::vector<PlanWall> walls = {
				{.from = {0, 0}, .to = {-4000, 0}, .halfMm = 150},
				{.from = {0, 0}, .to = {std::llround(planned.x), std::llround(planned.y)}, .halfMm = 75, .isBuilt = false}
			};
			if (plannedFirst) {
				std::swap(walls[0], walls[1]);
			}
			const std::vector<ValueTriangle> pieces = drawnWalls(walls, {around});
			EXPECT_EQ(paintedAt(pieces, {-3000.0, -300.0}), 0.0) << "the built wall's face, " << planned.x << ", " << planned.y;
			EXPECT_FALSE(paintedAt(pieces, {planned.x * 0.8, planned.y * 0.8 - 100.0}).has_value()) << "the planned wall, " << planned.x << ", " << planned.y;
		}
	}
	EXPECT_TRUE(drawnWalls({{.from = {0, 0}, .to = {-4000, 0}, .isBuilt = false}}, {around}).empty()) << "nothing built";
}

// The two walls of an inner corner lean apart, and their faces are covered to the line where they meet.
TEST(CoverPieces, AnInnerCornerIsCoveredWhole) {
	const std::vector<PlanWall>		 walls = {{.from = {0, 100}, .to = {4100, 100}}, {.from = {4100, 100}, .to = {4100, 4000}}};
	const Viewer					 inside{.eye = {2000.0, 2000.0}, .bright = {{-9000, 200}, {4000, 200}, {4000, 9000}, {-9000, 9000}}};
	const std::vector<ValueTriangle> pieces = drawnWalls(walls, {inside});
	for (double up = 190.0; up > -730.0; up -= 40.0) {
		for (const double along : {3990.0, 4002.0, 4020.0, 4035.0, 4050.0}) {
			EXPECT_EQ(paintedAt(pieces, {along, up}), 0.0) << along << ", " << up;
		}
	}
}

// Where a wall bends a little into the next, the end of each face at the bend is as dark as its own wall's.
TEST(CoverPieces, EachFaceAtASlightBendKeepsItsOwnDarkness) {
	const std::vector<PlanWall> walls = {{.from = {-4000, -150}, .to = {33, -150}, .halfMm = 150}, {.from = {33, -150}, .to = {3658, 1540}, .halfMm = 150}};
	// Before the first wall, and past the back of the second.
	const Viewer					 viewer{.eye = {3000.0, 700.0}, .bright = {{-9000, -9000}, {9000, -9000}, {9000, 9000}, {-9000, 9000}}};
	const std::vector<ValueTriangle> pieces = drawnWalls(walls, {viewer});
	EXPECT_EQ(paintedAt(pieces, {-1000.0, -500.0}), 0.0) << "the first wall's face";
	EXPECT_EQ(paintedAt(pieces, {11.5, -940.0}), 0.0) << "its end";
	EXPECT_EQ(paintedAt(pieces, {18.0, -940.0}), 1.0) << "the end of the second's";
	EXPECT_EQ(paintedAt(pieces, {1000.0, 0.0}), 1.0) << "the second's face";
}

// The ground that lights the two faces of an inner corner is read in the room, never in the other wall, whatever the angle
// between them and however the room is turned; and beside a short wall with a sharp corner at each end.
TEST(CoverPieces, AnInnerCornersFacesAreLitByTheGroundInTheRoom) {
	const auto turned = [](glm::dvec2 point, double degrees) {
		const double angle = degrees * std::numbers::pi / 180.0;
		return glm::dvec2(point.x * std::cos(angle) - point.y * std::sin(angle), point.x * std::sin(angle) + point.y * std::cos(angle));
	};
	const auto roundedRing = [&](const std::vector<glm::dvec2>& corners, double turn) {
		geometry::Ring ring;
		for (const glm::dvec2 corner : corners) {
			const glm::dvec2 at = turned(corner, turn);
			ring.emplace_back(std::llround(at.x), std::llround(at.y));
		}
		return ring;
	};
	struct Case {
		double between; // degrees
		double length;	// of the first wall
		double turn;
	};
	for (const Case& room : {Case{90, 4000, 0}, {90, 4000, 7}, {90, 4000, 13}, {90, 4000, 20}, {60, 4000, 0}, {35, 4000, 20}, {20, 4000, 0}, {135, 4000, 10}, {45, 300, 0}}) {
		// The first wall lies along the top of the room, and a wall goes down from each of its ends.
		const double			   half = room.length * 0.5;
		const double			   down = room.between < 90.0 ? std::min(4000.0, half / std::cos(room.between * std::numbers::pi / 180.0)) : 4000.0;
		const auto				   rightWay = turned({-1.0, 0.0}, -room.between);
		const auto				   rightOut = turned({0.0, -1.0}, 180.0 - room.between);
		const glm::dvec2		   right{half, 0.0};
		const auto				   mirrored = [](std::vector<glm::dvec2> corners) {
			for (glm::dvec2& corner : corners) {
				corner.x = -corner.x;
			}
			return corners;
		};
		// Each wall's middle line, 100 mm out from the room's side, runs on past the room's corner to meet the other's.
		const double				  past = 100.0 / std::tan(room.between * std::numbers::pi / 360.0);
		const glm::dvec2			  corner{half + past, -100.0};
		const std::vector<glm::dvec2> middles{corner, corner + rightWay * (past + down)};
		const geometry::Ring		 rightWall = roundedRing(middles, room.turn);
		const geometry::Ring		 leftWall = roundedRing(mirrored(middles), room.turn);
		const std::vector<PlanWall>	 walls = {
			{.from = leftWall[0], .to = rightWall[0]}, {.from = rightWall[0], .to = rightWall[1]}, {.from = leftWall[0], .to = leftWall[1]}
		};
		const glm::dvec2				bottom = right + rightWay * (room.between < 90.0 ? down : 2.0 * down);
		const geometry::Ring			inTheRoom = roundedRing({right, bottom, mirrored({bottom})[0], -right}, room.turn);
		const worldview::StandingWalls	standing = standingWalls(walls);
		const std::array<std::pair<std::size_t, glm::dvec2>, 3> inwards{{{0, {0.0, 1.0}}, {1, -rightOut}, {2, {rightOut.x, -rightOut.y}}}};
		for (const auto& [wall, inward] : inwards) {
			int read = 0;
			const auto [first, last] = standing.readingsOf(wall);
			for (const worldview::WallReading& reading : std::span(standing.readings()).subspan(first, last - first)) {
				if (glm::dot(reading.outward, turned(inward, room.turn)) < 0.99) {
					continue;
				}
				++read;
				EXPECT_TRUE(geometry::pointInPolygon({std::llround(reading.ground.x), std::llround(reading.ground.y)}, inTheRoom) == geometry::PointInPolygon::Inside)
					<< room.between << " degrees, turned by " << room.turn << ", wall " << wall << " at " << reading.ground.x << ", " << reading.ground.y;
				EXPECT_NEAR(reading.hiddenFrom(reading.ground), 0.0, 1e-9) << "to someone standing there";
			}
			EXPECT_GE(read, 2);
		}
	}
}

// From inside, only the glass of a window is lit on a wall's face, and an open doorway down to the ground, though the ground
// before them is bright too. A shut door is lit as the wall round it is, from inside and out, whichever way the wall was drawn.
TEST(CoverPieces, OnlyTheOpeningsOfAFaceSeenFromBehindAreLit) {
	constexpr construction::OpeningId		  kDoor = 7;
	const std::vector<worldview::WallOpening> openings = {
		{.from = {1000.0, 100.0}, .to = {1600.0, 100.0}, .sill = 0.4, .head = 0.8},
		{.from = {3300.0, 100.0}, .to = {2400.0, 100.0}, .sill = 0.0, .head = 0.8, .door = kDoor},
	};
	// The bright shape goes out through both openings, wider the farther out.
	const Viewer inside{
		.eye = {2000.0, -3000.0},
		.bright = {{-9000, -9000}, {9000, -9000}, {9000, 0}, {3300, 0}, {5000, 9000}, {2400, 9000}, {2400, 0}, {1600, 0}, {1600, 9000}, {-1000, 9000}, {1000, 0}, {-9000, 0}},
	};
	const Viewer			   outside{.eye = {2000.0, 3000.0}, .bright = {{-9000, 200}, {9000, 200}, {9000, 9000}, {-9000, 9000}}};
	const PlanWall			   wall{.from = {0, 100}, .to = {5000, 100}, .openings = openings};
	std::vector<ValueTriangle> pieces = drawnWalls({wall}, {inside}, 1, {kDoor});
	const auto				   onFace = [&pieces](double along, double share) {
		return paintedAt(pieces, {along, 200.0 + share * (-900.0 - 40.0)});
	};
	EXPECT_EQ(onFace(1300.0, 0.6), 0.0) << "the glass";
	EXPECT_EQ(onFace(1010.0, 0.42), 0.0) << "to its lower corner";
	EXPECT_EQ(onFace(1590.0, 0.78), 0.0) << "and its upper one";
	EXPECT_EQ(onFace(1300.0, 0.38), 1.0) << "the wall under it, which the ground before it does not light";
	EXPECT_EQ(onFace(1300.0, 0.82), 1.0) << "the wall over it";
	EXPECT_EQ(onFace(990.0, 0.6), 1.0) << "beside it";
	EXPECT_EQ(onFace(2850.0, 0.01), 0.0) << "the doorway at the ground";
	EXPECT_EQ(onFace(2850.0, 0.78), 0.0) << "and at its head";
	EXPECT_EQ(onFace(2850.0, 0.82), 1.0) << "the wall over it";
	EXPECT_EQ(onFace(3310.0, 0.3), 1.0) << "past its jamb";

	const PlanWall otherWay{.from = {5000, 100}, .to = {0, 100}, .openings = openings};
	EXPECT_EQ(standingWalls({wall}).doors(), std::vector{kDoor});
	EXPECT_TRUE(standingWalls({wall}, 0, {inside}).doors().empty()) << "of a wall nobody sees";

	// Another wall well behind him, whose door is the older.
	constexpr construction::OpeningId kOlderDoor = 3;
	const PlanWall					  behind{
		.from = {0, -6000}, .to = {5000, -6000}, .openings = {{.from = {2400.0, -6000.0}, .to = {3300.0, -6000.0}, .head = 0.8, .door = kOlderDoor}}
	};
	const std::vector<construction::OpeningId> bothDoors = standingWalls({wall, behind}).doors();
	EXPECT_EQ(bothDoors, (std::vector{kOlderDoor, kDoor})) << "ascending, whichever wall comes first";
	pieces = drawnWalls({wall, behind}, {inside}, 2, bothDoors);
	EXPECT_EQ(onFace(2850.0, 0.3), 0.0) << "open, with both of them open";

	for (const PlanWall& drawn : {wall, otherWay}) {
		SCOPED_TRACE(drawn.from.x);
		pieces = drawnWalls({drawn}, {inside}, 1, {kDoor});
		EXPECT_EQ(onFace(2850.0, 0.3), 0.0) << "open, from inside";
		pieces = drawnWalls({drawn}, {inside});
		EXPECT_EQ(onFace(1300.0, 0.6), 0.0) << "the glass, beside a shut door";
		for (const double share : {0.01, 0.3, 0.78, 0.82}) {
			EXPECT_EQ(onFace(2850.0, share), 1.0) << "shut, from inside, at " << share;
		}
		pieces = drawnWalls({drawn}, {outside});
		for (const double share : {0.01, 0.3, 0.78, 0.82}) {
			EXPECT_EQ(onFace(2850.0, share), 0.0) << "shut, from outside, at " << share;
		}
	}
}

// A street of joined walls with a room at its near end, one wall of it seen: what is covered is what is drawn by that wall and over
// the lit ground, however long the street.
TEST(CoverPieces, UnseenWallsAreCoveredOnlyWhereLightCouldShowThroughThem) {
	const Viewer inside{.eye = {2000.0, -1500.0}, .bright = {{100, -2900}, {3900, -2900}, {3900, 0}, {100, 0}}};
	const auto	 coveredOf = [&](std::int64_t houses) {
		  std::vector<PlanWall> street = {{.from = {0, 100}, .to = {4000, 100}}, {.from = {0, 100}, .to = {0, -3000}}, {.from = {4000, 100}, .to = {4000, -3000}}};
		  for (std::int64_t house = 1; house <= houses; ++house) {
			  street.push_back({.from = {house * 4000, 100}, .to = {(house + 1) * 4000, 100}});
			  street.push_back({.from = {(house + 1) * 4000, 100}, .to = {(house + 1) * 4000, -3000}});
		  }
		  return standingWalls(street, 1, {inside}).size();
	};
	EXPECT_EQ(coveredOf(2), coveredOf(12));

	// A wall across the floor's south end stands up over it, joined to no wall near the seen one.
	const std::vector<PlanWall> walls = {{.from = {0, -3000}, .to = {4000, -3000}}, {.from = {4000, -3000}, .to = {4000, 100}}, {.from = {4000, 100}, .to = {0, 100}}};
	const std::vector<ValueTriangle> pieces = drawnWalls(walls, {inside}, 1);
	EXPECT_DOUBLE_EQ(paintedAt(pieces, {2000.0, -400.0}).value_or(0.0), 1.0);
}

// A wall in front, given first: its dark face is painted over the foot of the lit one behind it.
TEST(CoverPieces, ANearerWallIsPaintedOverAFartherOne) {
	const Viewer between{.eye = {2000.0, 450.0}, .bright = {{-9000, 200}, {9000, 200}, {9000, 700}, {-9000, 700}}};
	const std::vector<ValueTriangle> pieces = drawnWalls(
		{{.from = {0, 800}, .to = {4000, 800}}, {.from = {0, 100}, .to = {4000, 100}}},
		{between}
	);
	EXPECT_EQ(paintedAt(pieces, {2000.0, -300.0}), 0.0) << "the farther one's face";
	EXPECT_EQ(paintedAt(pieces, {2000.0, -100.0}), 0.0) << "the nearer one's top";
	EXPECT_EQ(paintedAt(pieces, {2000.0, 100.0}), 1.0) << "the nearer one's face";
}

// A side stays as lit as its ground until he is past the wall's far side, and goes dark over the next 150 mm he walks.
TEST(CoverPieces, ASideGoesDarkAsHeWalksRoundBehindIt) {
	const worldview::WallReading reading{.ground = {0.0, 350.0}, .outward = {0.0, 1.0}, .thicknessMm = 200.0};
	EXPECT_EQ(reading.hiddenFrom({9000.0, 3000.0}), 0.0);
	EXPECT_EQ(reading.hiddenFrom({9000.0, 100.0}), 0.0) << "level with the wall";
	EXPECT_EQ(reading.hiddenFrom({9000.0, 0.0}), 0.0) << "level with its far side";
	EXPECT_NEAR(reading.hiddenFrom({9000.0, -75.0}), 0.5, 1e-9);
	EXPECT_EQ(reading.hiddenFrom({9000.0, -150.0}), 1.0);
}

// The ground beside a wall goes dark by the same fades the ground does: the feather in from the rim, and a shadow's fin.
TEST(CoverPieces, TheGroundBesideAWallFadesAsItIsDrawn) {
	const geometry::Ring				 bright = {{-9000, -9000}, {9000, -9000}, {9000, 9000}, {-9000, 9000}};
	const std::vector<worldview::DirectedEdge> rim = {{{9000, -9000}, {9000, 9000}}};
	const vision::SightTunables			 tunables;
	worldview::HiddenGround				 hidden;
	hidden.find(std::vector{rectangleBody(150.0, 4100.0, 300.0, 200.0, vision::BodyKind::Opaque)}, {0.0, 0.0}, 30000.0);
	const worldview::ShadowBand			 band = worldview::shadowBandAt(hidden.eye(), {0.0, 4000.0}, 1, 200.0, tunables);
	const worldview::DrawnGround		 ground{.bright = bright, .rim = rim, .featherMm = 1500.0, .bands = {band}, .hidden = &hidden};
	std::vector<ValueTriangle>			 pieces;
	worldview::appendFeather(rim, 1500.0, 0.0, pieces);
	worldview::appendShadowBand(band, 30000.0, pieces);
	worldview::appendHiddenGround(hidden, 30000.0, pieces);
	for (double across = -8900.0; across <= 8900.0; across += 50.0) {
		const glm::dvec2 point{across, 8000.0};
		EXPECT_NEAR(ground.darknessAt(point), valueOrZero(pieces, point), 0.02) << across;
	}
	EXPECT_EQ(ground.darknessAt({9500.0, 0.0}), 1.0);
}
