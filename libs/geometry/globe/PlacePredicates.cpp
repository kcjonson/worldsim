#include "PlacePredicates.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace geometry::globe {

	namespace {

		constexpr auto kLargestNumber = static_cast<double>(kLargestPlanetRadiusMillimeters);

		// Rounding a size down must never leave a place looking as if it lies inside the globe under its neighbours, or the
		// circle test would leave it out of a mesh. The nearest call is in the middle of a cube's edge, where 2^digits must be
		// over 4 sqrt(2) radii. This asks for twice that.
		constexpr int kSizeDigits = 40;
		static_assert(113 * kLargestPlanetRadiusMillimeters < 10 * (std::int64_t{1} << kSizeDigits));

		// The cross product of two places, or of two gaps between places. A place's numbers are at most the radius and a
		// gap's twice that, so these are at most 8 radius^2, under 2^75.
		struct Normal {
			Int128 x;
			Int128 y;
			Int128 z;
		};

		Normal cross(const glm::i64vec3& a, const glm::i64vec3& b) {
			return {
				Int128::product(a.y, b.z) - Int128::product(a.z, b.y),
				Int128::product(a.z, b.x) - Int128::product(a.x, b.z),
				Int128::product(a.x, b.y) - Int128::product(a.y, b.x)
			};
		}

		// A volume between any three of those.
		constexpr double kLargestVolume = 48.0 * kLargestNumber * kLargestNumber * kLargestNumber;
		static_assert(kLargestVolume < 0x1p127);
		Int128 dot(const glm::i64vec3& a, const Normal& normal) {
			return Int128(a.x) * normal.x + Int128(a.y) * normal.y + Int128(a.z) * normal.z;
		}

		Normal normalOf(const Segment& segment) {
			return cross(directionOf(segment.start), directionOf(segment.end));
		}

		// Positive to the left.
		Int128 sideVolume(const Normal& normal, const Place& place) {
			return dot(directionOf(place), normal);
		}

		// For a place on the segment's great circle: whether it is between the ends, not at one. It is when it is past the
		// start and short of the end, both turning the way the segment does.
		bool strictlyBetween(const Segment& segment, const Normal& normal, const Place& place) {
			const auto turnsWith = [&normal](const Normal& other) {
				using Wide = WideInteger<4>;
				return (Wide(normal.x) * Wide(other.x) + Wide(normal.y) * Wide(other.y) + Wide(normal.z) * Wide(other.z)).sign() > 0;
			};
			return turnsWith(cross(directionOf(segment.start), directionOf(place))) &&
				   turnsWith(cross(directionOf(place), directionOf(segment.end)));
		}

		// Where `segment` crosses a line its ends are either side of, by the ends' volumes from that line. Weighing the ends
		// by those keeps the direction on the segment's side of the planet.
		static_assert(2.0 * kLargestNumber * kLargestVolume < 0x1p200);
		Place crossingPlace(const Planet& planet, const Segment& segment, const Int128& startVolume, const Int128& endVolume) {
			using Wide = WideInteger<4>;
			const Wide startWeight(endVolume.magnitude());
			const Wide endWeight(startVolume.magnitude());
			const auto mixed = [&](std::int64_t start, std::int64_t end) {
				return Wide(start) * startWeight + Wide(end) * endWeight;
			};
			return placeToward(
				planet,
				std::array<Wide, 3>{
					mixed(segment.start.x, segment.end.x),
					mixed(segment.start.y, segment.end.y),
					mixed(segment.start.z, segment.end.z),
				}
			);
		}

	} // namespace

	Side sideOf(const Place& from, const Place& to, const Place& place) {
		const int sign = sideVolume(normalOf({from, to}), place).sign();
		return sign > 0 ? Side::Left : (sign < 0 ? Side::Right : Side::On);
	}

	Int128 size(const Place& place) {
		const Int128 squared = Int128::product(place.x, place.x) + Int128::product(place.y, place.y) + Int128::product(place.z, place.z);
		// The whole part, from a double that whole-number compares put right, then a binary digit at a time.
		auto whole = static_cast<std::int64_t>(std::sqrt(squared.toDouble()));
		while (Int128::product(whole, whole) > squared) {
			--whole;
		}
		while (Int128::product(whole + 1, whole + 1) <= squared) {
			++whole;
		}
		Int128 root(whole);
		Int128 left = squared - Int128::product(whole, whole);
		for (int digit = 0; digit < kSizeDigits; ++digit) {
			const Int128 withOne = Int128(4) * root + Int128(1);
			left = Int128(4) * left;
			root = root + root;
			if (left >= withOne) {
				left = left - withOne;
				root = root + Int128(1);
			}
		}
		return root;
	}

	// Drawn in to the globe, by dividing each by its size, the four are a solid whose volume is above or below nothing as
	// the last is inside or outside. Multiplied through by the sizes that is this sum, with everything measured from the
	// place asked about.
	InCircle inCircle(const SizedPlace& first, const SizedPlace& second, const SizedPlace& third, const SizedPlace& place) {
		const glm::i64vec3 origin = directionOf(place.place);
		const glm::i64vec3 toFirst = directionOf(first.place) - origin;
		const glm::i64vec3 toSecond = directionOf(second.place) - origin;
		const glm::i64vec3 toThird = directionOf(third.place) - origin;
		const Normal	   secondThird = cross(toSecond, toThird);

		using Wide = WideInteger<4>;
		static_assert(4.0 * (0x1p41 * kLargestNumber) * kLargestVolume < 0x1p255);
		const Wide sum = Wide(first.size - place.size) * Wide(dot(origin, secondThird)) +
						 Wide(second.size - place.size) * Wide(dot(origin, cross(toThird, toFirst))) +
						 Wide(third.size - place.size) * Wide(dot(origin, cross(toFirst, toSecond))) -
						 Wide(place.size) * Wide(dot(toFirst, secondThird));
		const int sign = sum.sign();
		return sign > 0 ? InCircle::Inside : (sign < 0 ? InCircle::Outside : InCircle::OnCircle);
	}

	InCircle inCircle(const Place& first, const Place& second, const Place& third, const Place& place) {
		return inCircle(
			SizedPlace{first, size(first)}, SizedPlace{second, size(second)}, SizedPlace{third, size(third)}, SizedPlace{place, size(place)}
		);
	}

	PlaceIntersection intersectSegments(const Planet& planet, const Segment& first, const Segment& second) {
		const Normal secondNormal = normalOf(second);
		const Int128 firstStart = sideVolume(secondNormal, first.start);
		const Int128 firstEnd = sideVolume(secondNormal, first.end);
		if (firstStart.sign() * firstEnd.sign() > 0) {
			return {};
		}
		const Normal firstNormal = normalOf(first);
		const int	 secondStartSign = sideVolume(firstNormal, second.start).sign();
		const int	 secondEndSign = sideVolume(firstNormal, second.end).sign();
		if (secondStartSign * secondEndSign > 0) {
			return {};
		}

		if (firstStart.sign() * firstEnd.sign() < 0 && secondStartSign * secondEndSign < 0) {
			// Two great circles cross twice. When each segment crosses the other's circle on opposite sides of the planet,
			// both starts are on the same side.
			if (firstStart.sign() == secondStartSign) {
				return {};
			}
			return {.relation = SegmentRelation::ProperCrossing, .point = crossingPlace(planet, first, firstStart, firstEnd)};
		}

		// The ends of either that are on the other. There are at most two spots among them.
		std::optional<Place> shared;
		std::optional<Place> alsoShared;
		const auto			 share = [&](int sign, const Place& end, const Segment& segment, const Normal& normal) {
			  if (sign != 0 || (end != segment.start && end != segment.end && !strictlyBetween(segment, normal, end))) {
				  return;
			  }
			  if (!shared) {
				  shared = end;
			  } else if (end != *shared) {
				  alsoShared = end;
			  }
		};
		share(firstStart.sign(), first.start, second, secondNormal);
		share(firstEnd.sign(), first.end, second, secondNormal);
		share(secondStartSign, second.start, first, firstNormal);
		share(secondEndSign, second.end, first, firstNormal);
		if (!shared) {
			return {};
		}
		if (!alsoShared) {
			return {.relation = SegmentRelation::EndpointTouch, .point = shared};
		}
		const auto [low, high] = std::minmax(*shared, *alsoShared);
		return {.relation = SegmentRelation::CollinearOverlap, .overlap = Segment{low, high}};
	}

	std::strong_ordering compareAlongEdge(const Segment& edge, const Segment& first, const Segment& second) {
		// A line cuts the edge at start / (start + end) of the way along, by the ends' distances from the line.
		const Normal firstNormal = normalOf(first);
		const Normal secondNormal = normalOf(second);
		return Int128::compareMagnitudeProducts(
				   sideVolume(firstNormal, edge.start),
				   sideVolume(secondNormal, edge.end),
				   sideVolume(secondNormal, edge.start),
				   sideVolume(firstNormal, edge.end)
			   ) <=> 0;
	}

} // namespace geometry::globe
