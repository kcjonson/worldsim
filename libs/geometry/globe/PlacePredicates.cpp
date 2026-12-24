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

		// The side and circle tests add up their sum in doubles first, with a second sum beside it: the same products, all
		// taken as positive. When the first is larger than it can be off by, its sign is the answer. When it isn't, which takes
		// places within a hair of the line or the circle, the sum is done again in whole numbers.
		//
		// How far off it can be: a place's number is under 2^36 and a gap's under 2^37, so a double holds each exactly, and
		// nothing overflows or comes near the smallest doubles. With u = 2^-53, each product, sum, or difference is off by at
		// most a factor of 1 + u either way. If no product goes through more than n of those, the first sum is off by at most
		// n u / (1 - n u) times the true second one, which is at most what was added up for it divided by (1 - u)^n. For n up
		// to 11 the two together are under (n + 1) u.
		struct Estimate {
			double sum;
			double size;

			// -1 or 1, or 0 when it can't tell. The share is a power of two, so this product isn't rounded.
			int sign(double shareOff) const {
				const double off = shareOff * size;
				return sum > off ? 1 : (sum < -off ? -1 : 0);
			}
		};

		// first . (second x third): a product, a difference, a product, and two sums, so 5 roundings, and 6 u is enough.
		constexpr double kVolumeShareOff = 0x1p-50;
		Estimate		 estimatedVolume(const glm::dvec3& first, const glm::dvec3& second, const glm::dvec3& third) {
			const double yz = second.y * third.z;
			const double zy = second.z * third.y;
			const double zx = second.z * third.x;
			const double xz = second.x * third.z;
			const double xy = second.x * third.y;
			const double yx = second.y * third.x;
			return {
				first.x * (yz - zy) + first.y * (zx - xz) + first.z * (xy - yx),
				std::abs(first.x) * (std::abs(yz) + std::abs(zy)) + std::abs(first.y) * (std::abs(zx) + std::abs(xz)) +
					std::abs(first.z) * (std::abs(xy) + std::abs(yx))
			};
		}

		// A volume's 5 roundings, 2 in turning its weight into a double, the product of the two, and three sums make 11, and
		// 12 u is enough.
		constexpr double kCircleShareOff = 0x1p-49;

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
		// Measured from `from`, which leaves the volume as it is and gives the doubles much less to lose.
		const glm::i64vec3 line = directionOf(to) - directionOf(from);
		const glm::i64vec3 way = directionOf(place) - directionOf(from);
		int				   sign = estimatedVolume(glm::dvec3(directionOf(from)), glm::dvec3(line), glm::dvec3(way)).sign(kVolumeShareOff);
		if (sign == 0) {
			sign = dot(directionOf(from), cross(line, way)).sign();
		}
		return sign > 0 ? Side::Left : (sign < 0 ? Side::Right : Side::On);
	}

	Int128 size(const Place& place) {
		const Int128 squared = Int128::product(place.x, place.x) + Int128::product(place.y, place.y) + Int128::product(place.z, place.z);
		// The whole part, from a double that whole-number compares put right.
		const double wholeAndPart = std::sqrt(squared.toDouble());
		auto		 whole = static_cast<std::int64_t>(wholeAndPart);
		while (Int128::product(whole, whole) > squared) {
			--whole;
		}
		while (Int128::product(whole + 1, whole + 1) <= squared) {
			++whole;
		}
		// Then the digits after it the same way: the most that keep (2^40 whole + digits)^2 within 2^80 squared, so
		// digits (2^41 whole + digits) within 2^80 left. Left is at most twice the whole part, so that is under 2^119.
		constexpr std::int64_t kOne = std::int64_t{1} << kSizeDigits;
		const Int128		   left = squared - Int128::product(whole, whole);
		const Int128		   room = left * Int128(kOne) * Int128(kOne);
		const Int128		   twice = Int128::product(2 * whole, kOne);
		const auto			   fits = [&](std::int64_t digits) {
			return Int128(digits) * (twice + Int128(digits)) <= room;
		};
		auto digits = static_cast<std::int64_t>(left.toDouble() / (wholeAndPart + static_cast<double>(whole)) * static_cast<double>(kOne));
		while (!fits(digits)) {
			--digits;
		}
		while (fits(digits + 1)) {
			++digits;
		}
		return Int128::product(whole, kOne) + Int128(digits);
	}

	// Drawn in to the globe, by dividing each by its size, the four are a solid whose volume is above or below nothing as
	// the last is inside or outside. Multiplied through by the sizes that is this sum, with everything measured from the
	// place asked about.
	InCircle inCircle(const SizedPlace& first, const SizedPlace& second, const SizedPlace& third, const SizedPlace& place) {
		const glm::i64vec3 origin = directionOf(place.place);
		const glm::i64vec3 toFirst = directionOf(first.place) - origin;
		const glm::i64vec3 toSecond = directionOf(second.place) - origin;
		const glm::i64vec3 toThird = directionOf(third.place) - origin;

		const Int128 firstWeight = first.size - place.size;
		const Int128 secondWeight = second.size - place.size;
		const Int128 thirdWeight = third.size - place.size;

		Estimate   estimate{0.0, 0.0};
		const auto add = [&estimate](const Int128& weight, const Estimate& volume) {
			const double factor = weight.toDouble();
			estimate.sum += factor * volume.sum;
			estimate.size += std::abs(factor) * volume.size;
		};
		const glm::dvec3 from(origin);
		const glm::dvec3 firstGap(toFirst);
		const glm::dvec3 secondGap(toSecond);
		const glm::dvec3 thirdGap(toThird);
		add(firstWeight, estimatedVolume(from, secondGap, thirdGap));
		add(secondWeight, estimatedVolume(from, thirdGap, firstGap));
		add(thirdWeight, estimatedVolume(from, firstGap, secondGap));
		add(-place.size, estimatedVolume(firstGap, secondGap, thirdGap));
		if (const int sign = estimate.sign(kCircleShareOff); sign != 0) {
			return sign > 0 ? InCircle::Inside : InCircle::Outside;
		}

		const Normal secondThird = cross(toSecond, toThird);
		using Wide = WideInteger<4>;
		static_assert(4.0 * (0x1p41 * kLargestNumber) * kLargestVolume < 0x1p255);
		const Wide sum =
			Wide(firstWeight) * Wide(dot(origin, secondThird)) + Wide(secondWeight) * Wide(dot(origin, cross(toThird, toFirst))) +
			Wide(thirdWeight) * Wide(dot(origin, cross(toFirst, toSecond))) - Wide(place.size) * Wide(dot(toFirst, secondThird));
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
