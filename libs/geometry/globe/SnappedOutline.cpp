#include "SnappedOutline.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <utility>

namespace geometry::globe {

	namespace {

		// Whole numbers across three axes. A place's are at most the radius, a triangle's middle three times that, and an
		// axis's 8, so the volumes below are at most 18 radius^3, under 2^113.
		struct Wide {
			Int128 x;
			Int128 y;
			Int128 z;
		};

		Wide cross(const glm::i64vec3& a, const glm::i64vec3& b) {
			return {
				Int128::product(a.y, b.z) - Int128::product(a.z, b.y),
				Int128::product(a.z, b.x) - Int128::product(a.x, b.z),
				Int128::product(a.x, b.y) - Int128::product(a.y, b.x),
			};
		}

		int dotSign(const glm::i64vec3& a, const Wide& b) {
			return (Int128(a.x) * b.x + Int128(a.y) * b.y + Int128(a.z) * b.z).sign();
		}

		// dotSign(direction, cross(right, left)), where `direction` is `parts` places added up. Taking `right` out of the others
		// changes nothing, and leaves numbers no larger than the ground between them, so doubles nearly always settle it.
		int turnSign(const glm::i64vec3& direction, std::int64_t parts, const glm::i64vec3& right, const glm::i64vec3& left) {
			const glm::dvec3 near(direction - right * parts);
			const glm::dvec3 way(left - right);
			const glm::dvec3 start(right);
			const double	 turn = glm::dot(near, glm::cross(start, way));
			const auto		 size = [](const glm::dvec3& numbers) {
				  return std::abs(numbers.x) + std::abs(numbers.y) + std::abs(numbers.z);
			};
			constexpr double kRounding = 1e-15; // nine roundings of 2^-53, more than there are
			if (std::abs(turn) > kRounding * size(near) * size(start) * size(way)) {
				return turn > 0.0 ? 1 : -1;
			}
			return dotSign(direction, cross(right, left));
		}

		// For a place on the great circle that `direction` and an axis are on.
		bool sameWay(const glm::i64vec3& direction, const Place& place) {
			const Wide turn = cross(direction, directionOf(place));
			return turn.x.sign() == 0 && turn.y.sign() == 0 && turn.z.sign() == 0;
		}

		// Three ways nearly square to each other, so any outline is far from one of them and from its opposite. Aslant, so an
		// outline drawn along the planet's rows and columns is spread over the angles.
		constexpr std::array<glm::i64vec3, 3> kAxes{{{8, 3, 1}, {-3, 8, 1}, {-1, -1, 8}}};

		// An edge's chain keeps within this of the edge, and then some.
		constexpr double kChainReachMillimeters = 20.0;

	} // namespace

	bool withinASixteenth(const Place& first, const Place& second) {
		constexpr double kCosine = 0.924; // of 22.48 degrees
		return glm::dot(glm::normalize(glm::dvec3(directionOf(first))), glm::normalize(glm::dvec3(directionOf(second)))) > kCosine;
	}

	bool SnappedOutline::canHold(std::span<const Place> corners) {
		return corners.size() >= 3 &&
			   std::ranges::all_of(corners, [&corners](const Place& corner) { return withinASixteenth(corners.front(), corner); });
	}

	SnappedOutline::SnappedOutline(const Planet& planet, std::span<const Place> corners)
		: closing{corners.back(), corners.front()},
		  edgeCount(corners.size()) {
		assert(canHold(corners));
		const auto		 radius = static_cast<double>(planet.radiusMillimeters());
		const glm::dvec3 first = glm::normalize(glm::dvec3(directionOf(corners.front())));

		glm::dvec3 doubled{0.0};
		glm::dvec3 last{0.0};
		for (std::size_t at = 0; at <= edgeCount; ++at) {
			const glm::dvec3 next = glm::normalize(glm::dvec3(directionOf(corners[at % edgeCount]))) - first;
			doubled += glm::cross(last, next);
			last = next;
		}
		squareMillimeters = 0.5 * glm::length(doubled) * radius * radius;

		const auto turnFrom = [&first](const glm::i64vec3& candidate) {
			return std::abs(glm::dot(first, glm::normalize(glm::dvec3(candidate))));
		};
		axis = *std::ranges::min_element(kAxes, {}, turnFrom);
		const glm::dvec3 toAxis = glm::normalize(glm::dvec3(axis));
		ahead = glm::normalize(first - toAxis * glm::dot(first, toAxis));
		aside = glm::cross(toAxis, ahead);

		// Everything here is at least 6 degrees from the axis, where the angle turns 10 times as fast as the ground does.
		const double		reach = 10.0 * kChainReachMillimeters / radius;
		std::vector<double> angles;
		angles.reserve(edgeCount + 1);
		for (const Place& place : corners) {
			angles.push_back(angleOf(glm::dvec3(directionOf(place))));
		}
		angles.push_back(angles.front());
		const auto [low, high] = std::ranges::minmax_element(angles);
		lowAngle = *low - reach;
		const std::size_t slots = edgeCount;
		slotAngle = (*high + reach - lowAngle) / static_cast<double>(slots);
		const auto slotsOf = [&](std::size_t edge) {
			const auto [from, to] = std::minmax(angles[edge], angles[edge + 1]);
			return std::pair{slotOf(from - reach), std::min(slotOf(to + reach), slots - 1)};
		};
		slotStart.assign(slots + 1, 0);
		for (std::size_t edge = 0; edge < slots; ++edge) {
			const auto [from, to] = slotsOf(edge);
			for (std::size_t slot = from; slot <= to; ++slot) {
				++slotStart[slot + 1];
			}
		}
		for (std::size_t slot = 0; slot < slots; ++slot) {
			slotStart[slot + 1] += slotStart[slot];
		}
		slotEdges.resize(slotStart.back());
		std::vector<std::uint32_t> next(slotStart.begin(), slotStart.end() - 1);
		for (std::size_t edge = 0; edge < slots; ++edge) {
			const auto [from, to] = slotsOf(edge);
			for (std::size_t slot = from; slot <= to; ++slot) {
				slotEdges[next[slot]++] = static_cast<std::uint32_t>(edge);
			}
		}
	}

	double SnappedOutline::angleOf(const glm::dvec3& direction) const {
		return std::atan2(glm::dot(direction, aside), glm::dot(direction, ahead));
	}

	// Past the last one for an angle beyond every edge.
	std::size_t SnappedOutline::slotOf(double angle) const {
		const double slot = (angle - lowAngle) / slotAngle;
		return slot < 0.0 ? 0 : std::min(static_cast<std::size_t>(slot), edgeCount);
	}

	std::span<const Place> SnappedOutline::chain(std::span<const Place> corners, std::size_t edge) const {
		const auto cut = std::ranges::lower_bound(cutEdges, edge, {}, &CutEdge::edge);
		if (cut != cutEdges.end() && cut->edge == edge) {
			return cut->chain;
		}
		return edge + 1 == edgeCount ? std::span<const Place>(closing) : corners.subspan(edge, 2);
	}

	void SnappedOutline::setChain(std::size_t edge, std::vector<Place> chain) {
		auto cut = std::ranges::lower_bound(cutEdges, edge, {}, &CutEdge::edge);
		if (cut == cutEdges.end() || cut->edge != edge) {
			if (chain.empty()) {
				return;
			}
			cut = cutEdges.insert(cut, CutEdge{edge, {}});
		}
		if (chain.empty()) {
			cutEdges.erase(cut);
		} else {
			cut->chain = std::move(chain);
		}
	}

	// The line runs from `middle` through the axis to the far side of the planet, which no outline here holds. A link
	// crosses that line's circle when its ends are on two sides of it, and the half of the circle the line is on when
	// `middle` is to the left of the link walked from its right end to its left. An end exactly on the circle counts as to
	// the right, as if the line were moved a hair to its left.
	SnappedOutline::Crossings
	SnappedOutline::crossingsFrom(std::span<const Place> corners, const glm::i64vec3& middle, std::int64_t parts, const Segment* along)
		const {
		const double angle = angleOf(glm::dvec3(middle));
		if (angle < lowAngle) {
			return {};
		}
		const std::size_t slot = slotOf(angle);
		if (slot >= edgeCount) {
			return {};
		}
		Crossings found;
		// Which side of the circle through `middle` and the axis a place is on.
		// Its numbers are whole and under 2^53, so `circle` is exact, and `middle` can be taken out of the place.
		const glm::dvec3 circle = glm::cross(glm::dvec3(middle), glm::dvec3(axis));
		const auto		 sideOfCircle = [&](const Place& place) {
			  const glm::dvec3 near(directionOf(place) * parts - middle);
			  const double	   side = glm::dot(near, circle);
			  const glm::dvec3 sizes = glm::abs(near * circle);
			  constexpr double kRounding = 1e-15;
			  if (std::abs(side) > kRounding * (sizes.x + sizes.y + sizes.z)) {
				  return side > 0.0 ? 1 : -1;
			  }
			  return dotSign(directionOf(place), cross(middle, axis));
		};
		const auto meet = [&](const Place& from, const Place& to) {
			if (along != nullptr && ((from == along->start && to == along->end) || (from == along->end && to == along->start))) {
				found.oddAlong = !found.oddAlong;
				return;
			}
			const int fromSign = sideOfCircle(from);
			const int toSign = sideOfCircle(to);
			if ((fromSign == 0 && sameWay(middle, from)) || (toSign == 0 && sameWay(middle, to))) {
				found.on = Segment{from, to};
				return;
			}
			const bool fromLeft = fromSign > 0;
			if (fromLeft == (toSign > 0)) {
				return;
			}
			const Place& right = fromLeft ? to : from;
			const Place& left = fromLeft ? from : to;
			const int	 half = turnSign(middle, parts, directionOf(right), directionOf(left));
			if (half > 0) {
				found.odd = !found.odd;
			} else if (half == 0) {
				found.on = Segment{from, to};
			}
		};
		for (std::uint32_t at = slotStart[slot]; at < slotStart[slot + 1]; ++at) {
			const std::span<const Place> links = chain(corners, slotEdges[at]);
			for (std::size_t link = 0; link + 1 < links.size(); ++link) {
				meet(links[link], links[link + 1]);
			}
		}
		return found;
	}

	bool SnappedOutline::holdsBeside(std::span<const Place> corners, const Place& from, const Place& to, Side side) const {
		assert(side != Side::On);
		const glm::i64vec3 middle = directionOf(from) + directionOf(to);
		const Segment	   link{from, to};
		const Crossings	   found = crossingsFrom(corners, middle, 2, &link);
		if (!found.oddAlong) {
			return found.odd;
		}
		// The count was made on the link. Beside it, the line crosses the link too from the side the axis isn't on. Where the
		// line runs along the link, the count was made a hair to the line's left.
		int axisSide = dotSign(axis, cross(directionOf(from), directionOf(to)));
		if (axisSide == 0) {
			const Wide toAxis = cross(middle, axis);
			const Wide toEnd = cross(middle, directionOf(to));
			axisSide = (toAxis.x * toEnd.x + toAxis.y * toEnd.y + toAxis.z * toEnd.z).sign();
		}
		const bool crossesLink = (side == Side::Left) != (axisSide > 0);
		return found.odd != crossesLink;
	}

	SnappedOutline::Middle
	SnappedOutline::middleOf(std::span<const Place> corners, const Place& first, const Place& second, const Place& third) const {
		const Crossings found = crossingsFrom(corners, directionOf(first) + directionOf(second) + directionOf(third), 3, nullptr);
		return {found.odd, found.on};
	}

} // namespace geometry::globe
