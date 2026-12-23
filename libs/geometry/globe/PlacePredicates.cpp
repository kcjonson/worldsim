#include "PlacePredicates.h"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace geometry::globe {

	namespace {

		constexpr double kTwoPow127 = 170141183460469231731687303715884105728.0;

		// Three numbers of up to 2^74, as the cross product of two vectors within the planet is.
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

		// A volume between any three places or gaps between places, each number of which is within the planet's width.
		static_assert(
			48.0 * kLargestPlanetRadiusMillimeters * kLargestPlanetRadiusMillimeters * kLargestPlanetRadiusMillimeters < kTwoPow127
		);
		Int128 dot(const glm::i64vec3& a, const Normal& normal) {
			return Int128(a.x) * normal.x + Int128(a.y) * normal.y + Int128(a.z) * normal.z;
		}

		Int128 lengthSquared(const glm::i64vec3& a) {
			return Int128::product(a.x, a.x) + Int128::product(a.y, a.y) + Int128::product(a.z, a.z);
		}

		Normal normalOf(const Segment& segment) {
			return cross(fromCentre(segment.start), fromCentre(segment.end));
		}

		// Positive to the left.
		Int128 sideVolume(const Normal& normal, const Place& place) {
			return dot(fromCentre(place), normal);
		}

		Int128 magnitude(const Int128& value) {
			return value.sign() < 0 ? -value : value;
		}

		bool within(const glm::i64vec3& gap, std::int64_t span) {
			return std::abs(gap.x) <= span && std::abs(gap.y) <= span && std::abs(gap.z) <= span;
		}

		// Section 3.1's sum, with everything measured from the place asked about.
		template <typename Whole>
		int circleSign(
			const Planet&		planet,
			const glm::i64vec3& place,
			const glm::i64vec3& first,
			const glm::i64vec3& second,
			const glm::i64vec3& third
		) {
			const Normal secondThird = cross(second, third);
			const Int128 underGround = Int128::product(planet.radiusMillimeters(), planet.radiusMillimeters()) - lengthSquared(place);
			const Whole	 sum = Whole(underGround) * Whole(dot(first, secondThird)) -
							  Whole(lengthSquared(first)) * Whole(dot(place, secondThird)) -
							  Whole(lengthSquared(second)) * Whole(dot(place, cross(third, first))) -
							  Whole(lengthSquared(third)) * Whole(dot(place, cross(first, second)));
			return sum.sign();
		}

		// Up to here on each axis the sum fits Int128. A gap g has |g|^2 <= 3 span^2, so each of the last three terms is at
		// most |g1|^2 * R * |g2| * |g3| <= 9 R span^4. The first is under R * 6 span^3, which the 28th part covers.
		constexpr std::int64_t kNarrowCircleSpan = 3'000'000;
		static_assert(
			28.0 * kLargestPlanetRadiusMillimeters * kNarrowCircleSpan * kNarrowCircleSpan * kNarrowCircleSpan * kNarrowCircleSpan <
			kTwoPow127
		);

		// For a place on the segment's great circle: whether it is between the ends, not at one. It is when it is past the
		// start and short of the end, both turning the way the segment does.
		bool strictlyBetween(const Segment& segment, const Normal& normal, const Place& place) {
			const auto turnsWith = [&normal](const Normal& other) {
				using Wide = WideInteger<4>;
				return (Wide(normal.x) * Wide(other.x) + Wide(normal.y) * Wide(other.y) + Wide(normal.z) * Wide(other.z)).sign() > 0;
			};
			return turnsWith(cross(fromCentre(segment.start), fromCentre(place))) &&
				   turnsWith(cross(fromCentre(place), fromCentre(segment.end)));
		}

		// Where `segment` crosses a line its ends are either side of, by the ends' volumes from that line.
		Place crossingPlace(const Planet& planet, const Segment& segment, const Int128& startVolume, const Int128& endVolume) {
			using Wide = WideInteger<6>;
			const Wide startWeight(magnitude(endVolume));
			const Wide endWeight(magnitude(startVolume));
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

	InCircle inCircle(const Planet& planet, const Place& first, const Place& second, const Place& third, const Place& place) {
		const glm::i64vec3 toFirst = first - place;
		const glm::i64vec3 toSecond = second - place;
		const glm::i64vec3 toThird = third - place;
		const bool narrow = within(toFirst, kNarrowCircleSpan) && within(toSecond, kNarrowCircleSpan) && within(toThird, kNarrowCircleSpan);
		const int  sign = narrow ? circleSign<Int128>(planet, fromCentre(place), toFirst, toSecond, toThird)
								 : circleSign<WideInteger<4>>(planet, fromCentre(place), toFirst, toSecond, toThird);
		return sign < 0 ? InCircle::Inside : (sign > 0 ? InCircle::Outside : InCircle::OnCircle);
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

		std::array<Place, 4> shared;
		std::size_t			 count = 0;
		const auto			 share = [&](int sign, const Place& end, const Segment& segment, const Normal& normal) {
			  if (sign != 0 || std::find(shared.begin(), shared.begin() + count, end) != shared.begin() + count) {
				  return;
			  }
			  if (end == segment.start || end == segment.end || strictlyBetween(segment, normal, end)) {
				  shared[count++] = end;
			  }
		};
		share(firstStart.sign(), first.start, second, secondNormal);
		share(firstEnd.sign(), first.end, second, secondNormal);
		share(secondStartSign, second.start, first, firstNormal);
		share(secondEndSign, second.end, first, firstNormal);
		if (count == 0) {
			return {};
		}
		if (count == 1) {
			return {.relation = SegmentRelation::EndpointTouch, .point = shared[0]};
		}
		const auto [low, high] = std::minmax(shared[0], shared[1]);
		return {.relation = SegmentRelation::CollinearOverlap, .overlapStart = low, .overlapEnd = high};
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
