#include "StructureJoin.h"

#include "../core/BoxTree.h"
#include "PlacePredicates.h"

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

		// Two walls 20 degrees apart leave a corner with room for the overlap 35 mm in. Walls of unlike thickness that run on
		// nearly straight leave a sharper spur: one of 4 degrees has room 172 mm in, past the widest gap. In one sharper still
		// a piece holds what there is this far in.
		constexpr double kFarthestReach = kWidestGap + 172.0;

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

		// Nearer than this two corners of a cut are one, and a corner is on a line.
		constexpr double kSamePoint = 1e-6;

		// How deep a notch has to be to be cut at: far over what rounding moves a corner, far under a millimetre.
		constexpr double kLeastDepth = 1e-3;

		// The part of `ring` on the left of a cut from its notch `start` along `way` to the first side it meets: what is walked
		// from the cut's end back round to `start`, or for a cut against `way`, from `start` on to its end.
		enum class Walk { ToStart, FromStart };

		Polygon cutAt(const Polygon& ring, std::size_t start, const glm::dvec2& way, Walk walk) {
			const std::size_t count = ring.size();
			// The corner on one side of `start` is on the cut's line and the other is off it by the notch's depth. A corner on
			// the line counts as across it from that other one, so there is always a side to meet.
			const double			rightOf = walk == Walk::ToStart ? -kSamePoint : kSamePoint;
			std::pair<bool, double> nearest{true, std::numeric_limits<double>::infinity()}; // whether it is behind, how far
			std::size_t				hitSide = 0;											// from `start`
			for (std::size_t step = 1; step + 1 < count; ++step) {
				const glm::dvec2 from = ring[(start + step) % count] - ring[start];
				const glm::dvec2 along = ring[(start + step + 1) % count] - ring[start] - from;
				const double	 fromSide = cross(way, from);
				const double	 toSide = cross(way, from + along);
				if ((fromSide < rightOf) == (toSide < rightOf)) {
					continue;
				}
				const double				  distance = glm::dot(way, from + along * std::clamp(fromSide / (fromSide - toSide), 0.0, 1.0));
				const std::pair<bool, double> met{distance <= -kSamePoint, std::abs(distance)};
				if (met < nearest) {
					nearest = met;
					hitSide = step;
				}
			}
			// An earlier cut can pass right by `start` and leave it a hair past that side, with nothing ahead.
			const glm::dvec2 end = nearest.first ? ring[start] : ring[start] + way * nearest.second;
			Polygon			 out{ring[start]};
			if (walk == Walk::ToStart) {
				out.push_back(end);
			}
			const std::size_t first = walk == Walk::ToStart ? hitSide + 1 : 1;
			const std::size_t last = walk == Walk::ToStart ? count - 1 : hitSide;
			for (std::size_t step = first; step <= last; ++step) {
				out.push_back(ring[(start + step) % count]);
			}
			if (walk == Walk::FromStart) {
				out.push_back(end);
			}
			// A cut that ends on a corner names it twice, and a notch there would have no depth.
			const auto same = std::ranges::unique(out, [](const glm::dvec2& one, const glm::dvec2& other) {
				return glm::length(one - other) < kSamePoint;
			});
			out.erase(same.begin(), same.end());
			return out;
		}

		// Convex parts that together cover a ring, overlapping where they meet. At a notch each of its two sides is run on
		// across the ring, and the part behind each is kept, so no part is a sliver as it could be if the ring were cut up.
		//
		// A notch is judged by its depth, because rounding can turn a side of a hundredth of a millimetre by any small angle.
		// Each cut straightens the notch it starts from in both parts and makes no other, so `cutsLeft`, one for each corner of
		// the whole ring, is more than are ever needed. It is there so that this ends whatever rounding does.
		void addConvexParts(const Polygon& ring, std::size_t cutsLeft, std::vector<Polygon>& out) {
			for (std::size_t corner = 0; corner < ring.size() && cutsLeft > 0; ++corner) {
				const glm::dvec2 before = ring[corner] - ring[(corner + ring.size() - 1) % ring.size()];
				const glm::dvec2 after = ring[(corner + 1) % ring.size()] - ring[corner];
				if (cross(before, after) < -kLeastDepth * glm::length(before + after)) {
					addConvexParts(cutAt(ring, corner, glm::normalize(before), Walk::ToStart), cutsLeft - 1, out);
					addConvexParts(cutAt(ring, corner, -glm::normalize(after), Walk::FromStart), cutsLeft - 1, out);
					return;
				}
			}
			out.push_back(ring);
		}

		// Whole thousandths of a millimetre, which is finer than places are.
		constexpr double kFinePerMeter = 1e6;

		Vec2i64 fineOf(const glm::dvec2& meters) {
			return {roundHalfUp(meters.x * kFinePerMeter), roundHalfUp(meters.y * kFinePerMeter)};
		}

		// One convex part of a structure's solids, in its own millimetres and as the other structure sees it.
		struct Part {
			Polygon own;
			Polygon seen;
			double	overlap = 0.0; // how wide a piece's hold on it should be: the overlap, or all of one narrower than that
		};

		std::vector<Part> partsOf(const Ring& ring, const Frame& frame, const Frame& other) {
			Polygon corners;
			for (const Vec2i64& corner : ring) {
				corners.emplace_back(static_cast<double>(corner.x), static_cast<double>(corner.y));
			}
			std::vector<Polygon> convex;
			addConvexParts(corners, corners.size(), convex);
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
				// Rounding to places can bend a side of a millimetre or two inward or leave it no length, so the hull again.
				std::vector<Vec2i64> places;
				for (const Vec2i64& corner : hull) {
					places.push_back(fineOf(other.toMeters(frame.toPlace(corner))));
				}
				const Ring seen = convexHull(std::move(places));
				if (seen.size() < 3) {
					continue; // a sliver that rounding shuts
				}
				Part& added = out.emplace_back();
				for (const Vec2i64& corner : hull) {
					added.own.emplace_back(static_cast<double>(corner.x), static_cast<double>(corner.y));
				}
				for (const Vec2i64& corner : seen) {
					added.seen.push_back(
						glm::dvec2(static_cast<double>(corner.x), static_cast<double>(corner.y)) / (kFinePerMeter / 1000.0)
					);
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
		// doesn't matter.
		std::vector<Place> hullOf(const Planet& planet, const std::vector<Place>& places) {
			const Frame				 frame(planet, *std::ranges::min_element(places));
			std::map<Vec2i64, Place> placeAt;
			std::vector<Vec2i64>	 points;
			for (const Place& place : places) {
				const Vec2i64 point = fineOf(frame.toMeters(place));
				placeAt.emplace(point, place);
				points.push_back(point);
			}
			std::vector<Place> hull;
			for (const Vec2i64& point : convexHull(std::move(points))) {
				hull.push_back(placeAt.at(point));
			}
			return hull;
		}

		// What `part` has near the other one, at the least reach that is wide enough to hold.
		Polygon heldOf(const Part& part, const Polygon& otherSeen) {
			Polygon held;
			for (double reach = kOverlap; reach <= kFarthestReach; reach += 1.0) {
				held = partWithin(part.own, otherSeen, reach);
				if (narrowestWidth(held) >= part.overlap) {
					break;
				}
			}
			return held;
		}

		// The hull of what is held of each part. By convexity it is as wide all the way across. Each is held no farther in than
		// it takes, whatever the other takes, so that little sticks out.
		std::optional<std::vector<Place>>
		pieceBetween(const Planet& planet, const Frame& firstFrame, const Part& first, const Frame& secondFrame, const Part& second) {
			const Polygon firstShared = partWithin(first.own, second.seen, 0.0);
			const Polygon secondShared = partWithin(second.own, first.seen, 0.0);
			if (narrowestWidth(firstShared) >= first.overlap && narrowestWidth(secondShared) >= second.overlap) {
				return std::nullopt; // joined already
			}
			if (firstShared.empty() && secondShared.empty() &&
				std::min(distanceBetween(first.own, second.seen), distanceBetween(second.own, first.seen)) >= kWidestGap) {
				return std::nullopt;
			}
			const Polygon	   firstHeld = heldOf(first, second.seen);
			const Polygon	   secondHeld = heldOf(second, first.seen);
			std::vector<Place> places;
			for (const auto& [frame, held] : {std::pair{&firstFrame, &firstHeld}, std::pair{&secondFrame, &secondHeld}}) {
				for (const glm::dvec2& corner : *held) {
					places.push_back(frame->toPlace(Vec2i64{roundHalfUp(corner.x), roundHalfUp(corner.y)}));
				}
			}
			return hullOf(planet, places);
		}

		bool isWithin(const std::vector<Place>& inner, const std::vector<Place>& outer) {
			for (std::size_t side = 0; side < outer.size(); ++side) {
				const Place& from = outer[side];
				const Place& to = outer[(side + 1) % outer.size()];
				if (std::ranges::any_of(inner, [&](const Place& corner) { return sideOf(from, to, corner) == Side::Left; })) {
					return false;
				}
			}
			return true;
		}

		// Sorted, without the ones that are there twice or lie inside another. The parts of a ring overlap, so their pieces do.
		void keepOnlyNeeded(std::vector<std::vector<Place>>& pieces) {
			std::ranges::sort(pieces);
			const auto same = std::ranges::unique(pieces);
			pieces.erase(same.begin(), same.end());
			for (std::size_t piece = 0; piece < pieces.size();) {
				const bool covered = std::ranges::any_of(pieces, [&](const std::vector<Place>& other) {
					return &other != &pieces[piece] && isWithin(pieces[piece], other);
				});
				if (covered) {
					pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(piece));
				} else {
					++piece;
				}
			}
		}

	} // namespace

	std::vector<JoinPiece> joinPieces(const Planet& planet, const StructureSolids& first, const StructureSolids& second) {
		std::vector<TreeBox> boxes;
		for (const Ring& ring : second.rings) {
			boxes.push_back(boxOf(ring, second.frame, first.frame, 0.0));
		}
		const BoxTree tree(std::move(boxes));

		std::vector<JoinPiece>			out;
		std::vector<std::vector<Part>>	secondParts(second.rings.size()); // worked out for the rings that come near one
		std::vector<std::size_t>		nearRings;
		std::vector<std::vector<Place>> pieces; // between two rings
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
				pieces.clear();
				for (const Part& one : firstParts) {
					for (const Part& other : secondParts[secondRing]) {
						if (std::optional<std::vector<Place>> corners = pieceBetween(planet, first.frame, one, second.frame, other)) {
							pieces.push_back(std::move(*corners));
						}
					}
				}
				keepOnlyNeeded(pieces);
				for (std::vector<Place>& piece : pieces) {
					out.push_back({firstRing, secondRing, std::move(piece)});
				}
			}
		}
		return out;
	}

} // namespace geometry::globe
