#include "StructureJoin.h"

#include "../core/BoxTree.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <utility>

namespace geometry::globe {

	namespace {

		using Polygon = std::vector<glm::dvec2>; // millimetres, counter-clockwise by the flat tests

		// The two frames can each measure a gap a rounding wide of the other, so one this much over is still joined.
		constexpr double kWidestGap = static_cast<double>(kJoinGapMillimeters) + 1.0;
		constexpr auto	 kOverlap = static_cast<double>(kJoinOverlapMillimeters);

		// How far into a corner of 20 degrees, the sharpest two walls make, the overlap fits, past the widest gap. A ring can
		// have a sharper one, but only beside another ring of the same walls that comes as near and has room.
		constexpr double kFarthestReach = kWidestGap + 35.0;

		double cross(const glm::dvec2& a, const glm::dvec2& b) {
			return a.x * b.y - a.y * b.x;
		}

		glm::dvec2 outwardNormal(const glm::dvec2& from, const glm::dvec2& to) {
			const glm::dvec2 along = to - from;
			return glm::normalize(glm::dvec2{along.y, -along.x});
		}

		// The part of `polygon` no farther than `offset` past the line through `point`, out along `normal`.
		Polygon clipped(const Polygon& polygon, const glm::dvec2& point, const glm::dvec2& normal, double offset) {
			const auto past = [&](const glm::dvec2& corner) {
				return glm::dot(corner - point, normal) - offset;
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

		// The part of `polygon` inside the sides of `other` moved out by `reach`.
		Polygon partWithin(const Polygon& polygon, const Polygon& other, double reach) {
			Polygon part = polygon;
			for (std::size_t side = 0; side < other.size() && !part.empty(); ++side) {
				part = clipped(part, other[side], outwardNormal(other[side], other[(side + 1) % other.size()]), reach);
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

		double distanceToSide(const glm::dvec2& point, const glm::dvec2& from, const glm::dvec2& to) {
			const glm::dvec2 along = to - from;
			const double	 share = std::clamp(glm::dot(point - from, along) / glm::dot(along, along), 0.0, 1.0);
			return glm::length(point - from - along * share);
		}

		// Between two convex polygons that don't overlap.
		double distanceBetween(const Polygon& first, const Polygon& second) {
			double least = std::numeric_limits<double>::infinity();
			for (const auto& [corners, sides] : {std::pair{&first, &second}, std::pair{&second, &first}}) {
				for (const glm::dvec2& corner : *corners) {
					for (std::size_t side = 0; side < sides->size(); ++side) {
						least = std::min(least, distanceToSide(corner, (*sides)[side], (*sides)[(side + 1) % sides->size()]));
					}
				}
			}
			return least;
		}

		// The part of `ring` on the left of a cut from its corner `start` along `way` to the first side it meets: what is walked
		// from the cut's end back round to `start`, or for a cut against `way`, from `start` on to its end.
		enum class Walk { ToStart, FromStart };

		Polygon cutAt(const Polygon& ring, std::size_t start, const glm::dvec2& way, Walk walk) {
			const std::size_t count = ring.size();
			double			  nearest = std::numeric_limits<double>::infinity();
			std::size_t		  hitSide = 0; // from `start`
			for (std::size_t step = 1; step + 1 < count; ++step) {
				const glm::dvec2 from = ring[(start + step) % count] - ring[start];
				const glm::dvec2 along = ring[(start + step + 1) % count] - ring[start] - from;
				const double	 fromSide = cross(way, from);
				const double	 toSide = cross(way, from + along);
				if ((fromSide < 0.0) == (toSide < 0.0)) {
					continue;
				}
				const double distance = glm::dot(way, from + along * (fromSide / (fromSide - toSide)));
				if (distance > 0.0 && distance < nearest) {
					nearest = distance;
					hitSide = step;
				}
			}
			Polygon out{ring[start]};
			if (walk == Walk::ToStart) {
				out.push_back(ring[start] + way * nearest);
			}
			const std::size_t first = walk == Walk::ToStart ? hitSide + 1 : 1;
			const std::size_t last = walk == Walk::ToStart ? count - 1 : hitSide;
			for (std::size_t step = first; step <= last; ++step) {
				out.push_back(ring[(start + step) % count]);
			}
			if (walk == Walk::FromStart) {
				out.push_back(ring[start] + way * nearest);
			}
			// A cut that ends on a corner names it twice.
			const auto same =
				std::ranges::unique(out, [](const glm::dvec2& one, const glm::dvec2& other) { return glm::length(one - other) < 1e-6; });
			out.erase(same.begin(), same.end());
			return out;
		}

		// Convex parts that together cover a ring, overlapping where they meet. At a notch each of its two sides is run on
		// across the ring, and the part behind each is kept, so no part is a sliver as it could be if the ring were cut up.
		void addConvexParts(const Polygon& ring, std::vector<Polygon>& out) {
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const glm::dvec2 before = glm::normalize(ring[corner] - ring[(corner + ring.size() - 1) % ring.size()]);
				const glm::dvec2 after = glm::normalize(ring[(corner + 1) % ring.size()] - ring[corner]);
				if (cross(before, after) < -1e-9) {
					addConvexParts(cutAt(ring, corner, before, Walk::ToStart), out);
					addConvexParts(cutAt(ring, corner, -after, Walk::FromStart), out);
					return;
				}
			}
			out.push_back(ring);
		}

		// One convex part of a structure's solids, in its own millimetres and as the other structure sees it.
		struct Part {
			Polygon own;
			Polygon seen;
			double	overlap = 0.0; // how wide a piece's hold on it must be: the overlap, or all of one narrower than that
		};

		std::vector<Part> partsOf(const Ring& ring, const Frame& frame, const Frame& other) {
			Polygon corners;
			for (const Vec2i64& corner : ring) {
				corners.emplace_back(static_cast<double>(corner.x), static_cast<double>(corner.y));
			}
			std::vector<Polygon> convex;
			addConvexParts(corners, convex);
			std::vector<Part> out;
			for (const Polygon& part : convex) {
				Ring whole;
				for (const glm::dvec2& corner : part) {
					whole.emplace_back(roundHalfUp(corner.x), roundHalfUp(corner.y));
				}
				const Ring hull = convexHull(std::move(whole));
				if (hull.size() < 3) {
					continue;
				}
				Part& added = out.emplace_back();
				for (const Vec2i64& corner : hull) {
					added.own.emplace_back(static_cast<double>(corner.x), static_cast<double>(corner.y));
					added.seen.push_back(other.toMeters(frame.toPlace(corner)) * 1000.0);
				}
				added.overlap = std::min(kOverlap, narrowestWidth(added.own));
			}
			return out;
		}

		TreeBox boxOf(const Ring& ring, const Frame& frame, const Frame& seenFrom, double margin) {
			constexpr double kInfinity = std::numeric_limits<double>::infinity();
			TreeBox			 box{kInfinity, kInfinity, -kInfinity, -kInfinity};
			for (const Vec2i64& corner : ring) {
				const glm::dvec2 seen = seenFrom.toMeters(frame.toPlace(corner)) * 1000.0;
				box = {std::min(box.lowX, seen.x), std::min(box.lowY, seen.y), std::max(box.highX, seen.x), std::max(box.highY, seen.y)};
			}
			return {box.lowX - margin, box.lowY - margin, box.highX + margin, box.highY + margin};
		}

		// The convex hull of places near each other. Worked out in a frame at the least of them, so the order they come in
		// doesn't matter, and to a thousandth of a millimetre, which is finer than places are.
		std::vector<Place> hullOf(const Planet& planet, const std::vector<Place>& places) {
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
			std::vector<Place> hull;
			for (const Vec2i64& point : convexHull(std::move(points))) {
				hull.push_back(placeAt.at(point));
			}
			return hull;
		}

		// The hull of what each part has within reach of the other, at the least reach that holds enough of both, so that
		// little sticks out. By convexity it is as wide all the way across.
		std::optional<std::vector<Place>>
		pieceBetween(const Planet& planet, const Frame& firstFrame, const Part& first, const Frame& secondFrame, const Part& second) {
			Polygon	   firstHeld;
			Polygon	   secondHeld;
			const auto holdsEnough = [&](double reach) {
				firstHeld = partWithin(first.own, second.seen, reach);
				secondHeld = partWithin(second.own, first.seen, reach);
				return narrowestWidth(firstHeld) >= first.overlap && narrowestWidth(secondHeld) >= second.overlap;
			};
			if (holdsEnough(0.0)) {
				return std::nullopt; // joined already
			}
			if (firstHeld.empty() && secondHeld.empty() &&
				std::min(distanceBetween(first.own, second.seen), distanceBetween(second.own, first.seen)) >= kWidestGap) {
				return std::nullopt;
			}
			for (double reach = kOverlap; !holdsEnough(reach); reach += 1.0) {
				if (reach >= kFarthestReach) {
					return std::nullopt;
				}
			}
			std::vector<Place> places;
			for (const auto& [frame, held] : {std::pair{&firstFrame, &firstHeld}, std::pair{&secondFrame, &secondHeld}}) {
				for (const glm::dvec2& corner : *held) {
					places.push_back(frame->toPlace(Vec2i64{roundHalfUp(corner.x), roundHalfUp(corner.y)}));
				}
			}
			return hullOf(planet, places);
		}

	} // namespace

	std::vector<JoinPiece> joinPieces(const Planet& planet, const StructureSolids& first, const StructureSolids& second) {
		std::vector<TreeBox> boxes;
		for (const Ring& ring : second.rings) {
			boxes.push_back(boxOf(ring, second.frame, first.frame, 0.0));
		}
		const BoxTree tree(std::move(boxes));

		std::vector<JoinPiece>		   out;
		std::vector<std::vector<Part>> secondParts(second.rings.size()); // worked out for the rings that come near one
		std::vector<std::size_t>	   nearRings;
		for (std::size_t firstRing = 0; firstRing < first.rings.size(); ++firstRing) {
			nearRings.clear();
			// Wider than the gap, so that the gap decides and not which frame the box is in.
			tree.each(boxOf(first.rings[firstRing], first.frame, first.frame, 2.0 * kWidestGap), [&](std::size_t ring) {
				nearRings.push_back(ring);
			});
			if (nearRings.empty()) {
				continue;
			}
			std::ranges::sort(nearRings);
			const std::vector<Part> firstParts = partsOf(first.rings[firstRing], first.frame, second.frame);
			for (const std::size_t secondRing : nearRings) {
				if (secondParts[secondRing].empty()) {
					secondParts[secondRing] = partsOf(second.rings[secondRing], second.frame, first.frame);
				}
				for (const Part& one : firstParts) {
					for (const Part& other : secondParts[secondRing]) {
						if (std::optional<std::vector<Place>> corners = pieceBetween(planet, first.frame, one, second.frame, other)) {
							out.push_back({firstRing, secondRing, std::move(*corners)});
						}
					}
				}
			}
		}
		return out;
	}

} // namespace geometry::globe
