#include "StructureJoin.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <tuple>
#include <utility>

namespace geometry::globe {

	namespace {

		using Polygon = std::vector<glm::dvec2>; // millimetres, counter-clockwise by the flat tests

		// The farthest a ring is grown towards the other: across the widest gap, and into the wall there by the overlap.
		constexpr auto kReach = static_cast<double>(kJoinGapMillimeters + kJoinOverlapMillimeters);
		constexpr auto kOverlap = static_cast<double>(kJoinOverlapMillimeters);

		double cross(const glm::dvec2& a, const glm::dvec2& b) {
			return a.x * b.y - a.y * b.x;
		}

		glm::dvec2 outwardNormal(const glm::dvec2& from, const glm::dvec2& to) {
			const glm::dvec2 along = to - from;
			return glm::dvec2{along.y, -along.x} / std::sqrt(glm::dot(along, along));
		}

		// The part of `polygon` no farther than `offset` out past the line from `from` to `to`.
		Polygon clipped(const Polygon& polygon, const glm::dvec2& from, const glm::dvec2& to, double offset) {
			const glm::dvec2 normal = outwardNormal(from, to);
			const auto		 past = [&](const glm::dvec2& point) {
				  return glm::dot(point - from, normal) - offset;
			};
			Polygon out;
			for (std::size_t index = 0; index < polygon.size(); ++index) {
				const glm::dvec2& corner = polygon[index];
				const glm::dvec2& next = polygon[(index + 1) % polygon.size()];
				const double	  cornerPast = past(corner);
				const double	  nextPast = past(next);
				if (cornerPast <= 0.0) {
					out.push_back(corner);
				}
				if ((cornerPast < 0.0 && nextPast > 0.0) || (cornerPast > 0.0 && nextPast < 0.0)) {
					out.push_back(corner + (next - corner) * (cornerPast / (cornerPast - nextPast)));
				}
			}
			return out;
		}

		// Which sides of a ring are moved out towards the other: one, or all of them.
		constexpr std::size_t kEverySide = std::numeric_limits<std::size_t>::max();
		constexpr std::size_t kNoSide = kEverySide - 1;

		Polygon partWithin(const Polygon& polygon, const Polygon& other, std::size_t grownSide, double reach) {
			Polygon part = polygon;
			for (std::size_t side = 0; side < other.size() && !part.empty(); ++side) {
				const double offset = grownSide == kEverySide || grownSide == side ? reach : 0.0;
				part = clipped(part, other[side], other[(side + 1) % other.size()], offset);
			}
			return part;
		}

		// The width of the narrowest slot a convex polygon goes through.
		double narrowestWidth(const Polygon& polygon) {
			double narrowest = std::numeric_limits<double>::infinity();
			for (std::size_t side = 0; side < polygon.size(); ++side) {
				const glm::dvec2& from = polygon[side];
				const glm::dvec2& to = polygon[(side + 1) % polygon.size()];
				if (glm::dot(to - from, to - from) < 1e-12) {
					continue;
				}
				const glm::dvec2 normal = outwardNormal(from, to);
				double			 width = 0.0;
				for (const glm::dvec2& corner : polygon) {
					width = std::max(width, -glm::dot(corner - from, normal));
				}
				narrowest = std::min(narrowest, width);
			}
			return std::isfinite(narrowest) ? narrowest : 0.0;
		}

		Polygon polygonOf(const Ring& ring) {
			Polygon out;
			for (const Vec2i64& corner : convexHull(ring)) {
				out.emplace_back(static_cast<double>(corner.x), static_cast<double>(corner.y));
			}
			return out;
		}

		// `polygon`, given in `from`'s millimetres, as `to` sees it.
		Polygon seenFrom(const Frame& to, const Frame& from, const Polygon& polygon) {
			Polygon out;
			for (const glm::dvec2& corner : polygon) {
				out.push_back(to.toMeters(from.toPlace(Vec2i64{roundHalfUp(corner.x), roundHalfUp(corner.y)})) * 1000.0);
			}
			return out;
		}

		struct Box {
			glm::dvec2 low{std::numeric_limits<double>::infinity()};
			glm::dvec2 high{-std::numeric_limits<double>::infinity()};
		};

		Box boxOf(const Polygon& polygon) {
			Box box;
			for (const glm::dvec2& corner : polygon) {
				box.low = glm::min(box.low, corner);
				box.high = glm::max(box.high, corner);
			}
			return box;
		}

		bool mayMeet(const Box& first, const Box& second) {
			return first.low.x - kReach <= second.high.x && second.low.x - kReach <= first.high.x &&
				   first.low.y - kReach <= second.high.y && second.low.y - kReach <= first.high.y;
		}

		void addPlaces(const Frame& frame, const Polygon& polygon, std::vector<Place>& out) {
			for (const glm::dvec2& corner : polygon) {
				out.push_back(frame.toPlace(Vec2i64{roundHalfUp(corner.x), roundHalfUp(corner.y)}));
			}
		}

		struct Hull {
			std::vector<Place> corners;
			double			   area = 0.0;
		};

		// The convex hull of places near each other. Worked out in a frame at the least of them, so the order they come in
		// doesn't matter, and to a thousandth of a millimetre, which is finer than places are.
		Hull hullOf(const Planet& planet, const std::vector<Place>& places) {
			constexpr double		 kPerMeter = 1e6;
			const Frame				 frame(planet, *std::ranges::min_element(places));
			std::map<Vec2i64, Place> placeAt;
			std::vector<Vec2i64>	 points;
			for (const Place& place : places) {
				const glm::dvec2 meters = frame.toMeters(place);
				const Vec2i64	 point{roundHalfUp(meters.x * kPerMeter), roundHalfUp(meters.y * kPerMeter)};
				placeAt.emplace(point, place);
				points.push_back(point);
			}
			const Ring ring = convexHull(std::move(points));
			Hull	   hull;
			for (const Vec2i64& point : ring) {
				hull.corners.push_back(placeAt.at(point));
			}
			hull.area = signedAreaDoubled(ring).toDouble();
			return hull;
		}

		// One structure's ring beside the other's, each as both frames see it.
		struct Pair {
			const Frame&   firstFrame;
			const Frame&   secondFrame;
			const Polygon& first;	   // in the first's millimetres
			const Polygon& second;	   // in the second's
			const Polygon& firstSeen;  // in the second's
			const Polygon& secondSeen; // in the first's
		};

		// The hull of what each ring has within reach of the other. It holds a part of each that is as wide as the overlap,
		// so by convexity it is that wide all the way across.
		std::optional<Hull>
		pieceGrowing(const Planet& planet, const Pair& pair, std::size_t firstSide, std::size_t secondSide, double reach) {
			const Polygon firstPart = partWithin(pair.first, pair.secondSeen, secondSide, reach);
			if (narrowestWidth(firstPart) < kOverlap) {
				return std::nullopt;
			}
			const Polygon secondPart = partWithin(pair.second, pair.firstSeen, firstSide, reach);
			if (narrowestWidth(secondPart) < kOverlap) {
				return std::nullopt;
			}
			std::vector<Place> places;
			addPlaces(pair.firstFrame, firstPart, places);
			addPlaces(pair.secondFrame, secondPart, places);
			return hullOf(planet, places);
		}

		enum class Facing { NearlyParallel, AnyWay };

		// Whether a side of the first and one of the second face each other, within 6 degrees: more than two structures are
		// ever turned.
		bool faceEachOther(const Pair& pair, std::size_t firstSide, std::size_t secondSide) {
			constexpr double kCosineOfSixDegrees = 0.9945;
			const glm::dvec2 first = outwardNormal(pair.first[firstSide], pair.first[(firstSide + 1) % pair.first.size()]);
			const glm::dvec2 second =
				outwardNormal(pair.secondSeen[secondSide], pair.secondSeen[(secondSide + 1) % pair.secondSeen.size()]);
			return glm::dot(first, second) < -kCosineOfSixDegrees;
		}

		std::optional<Hull> smallestGrowingOneSide(const Planet& planet, const Pair& pair, double reach, Facing facing) {
			std::optional<Hull> best;
			for (std::size_t firstSide = 0; firstSide < pair.first.size(); ++firstSide) {
				for (std::size_t secondSide = 0; secondSide < pair.second.size(); ++secondSide) {
					if (facing == Facing::NearlyParallel && !faceEachOther(pair, firstSide, secondSide)) {
						continue;
					}
					std::optional<Hull> piece = pieceGrowing(planet, pair, firstSide, secondSide, reach);
					if (piece && (!best || std::tie(piece->area, piece->corners) < std::tie(best->area, best->corners))) {
						best = std::move(piece);
					}
				}
			}
			return best;
		}

		std::optional<Hull> pieceBetween(const Planet& planet, const Pair& pair) {
			if (narrowestWidth(partWithin(pair.first, pair.secondSeen, kNoSide, 0.0)) >= kOverlap) {
				return std::nullopt; // joined already
			}
			// Growing only the two sides that face each other keeps the piece within the walls' own faces: a wall's end grows
			// along the wall and not out to its sides. Two that are nearly parallel have a wedge between them, and go all the way
			// to fill it.
			if (std::optional<Hull> piece = smallestGrowingOneSide(planet, pair, kReach, Facing::NearlyParallel)) {
				return piece;
			}
			// Others grow no farther than it takes, so little sticks out. Two corners that miss each other have no sides that
			// face, and grow every side.
			for (double reach = kOverlap; reach <= kReach; reach += 1.0) {
				if (std::optional<Hull> piece = smallestGrowingOneSide(planet, pair, reach, Facing::AnyWay)) {
					return piece;
				}
			}
			for (double reach = kOverlap; reach <= kReach; reach += 1.0) {
				if (std::optional<Hull> piece = pieceGrowing(planet, pair, kEverySide, kEverySide, reach)) {
					return piece;
				}
			}
			return std::nullopt;
		}

	} // namespace

	std::vector<JoinPiece> joinPieces(const Planet& planet, const StructureSolids& first, const StructureSolids& second) {
		struct Solid {
			Polygon own;
			Polygon seen; // by the other structure
			Box		box;  // in the first's millimetres
		};
		const auto solidsOf = [](const StructureSolids& structure, const Frame& other, bool boxAsSeen) {
			std::vector<Solid> out;
			for (const Ring& ring : structure.rings) {
				Solid solid{.own = polygonOf(ring)};
				solid.seen = seenFrom(other, structure.frame, solid.own);
				solid.box = boxOf(boxAsSeen ? solid.seen : solid.own);
				out.push_back(std::move(solid));
			}
			return out;
		};
		const std::vector<Solid> firstSolids = solidsOf(first, second.frame, false);
		const std::vector<Solid> secondSolids = solidsOf(second, first.frame, true);

		std::vector<JoinPiece> out;
		for (std::size_t firstRing = 0; firstRing < firstSolids.size(); ++firstRing) {
			for (std::size_t secondRing = 0; secondRing < secondSolids.size(); ++secondRing) {
				const Solid& one = firstSolids[firstRing];
				const Solid& other = secondSolids[secondRing];
				if (!mayMeet(one.box, other.box)) {
					continue;
				}
				std::optional<Hull> piece = pieceBetween(planet, {first.frame, second.frame, one.own, other.own, one.seen, other.seen});
				if (piece) {
					out.push_back({firstRing, secondRing, std::move(piece->corners)});
				}
			}
		}
		return out;
	}

} // namespace geometry::globe
