#include "OutlineRules.h"

#include "BuildableGround.h"
#include "LeastDistance.h"

#include <predicates/Predicates.h>

namespace construction {

	bool shorterThan(const geometry::Vec2i64& from, const geometry::Vec2i64& to, std::int64_t leastMm) {
		const geometry::Vec2i64 run = to - from;
		return geometry::dot(run, run) < geometry::Int128::product(leastMeasuredMm(leastMm), leastMeasuredMm(leastMm));
	}

	bool hasTooManyPoints(const geometry::Ring& points, const OutlineLimits& limits) {
		return static_cast<int>(points.size()) > limits.maxPoints;
	}

	std::optional<OutlinePair>
	pointsTooClose(const geometry::Ring& points, bool closed, const OutlineLimits& limits, const ExcusedPair& excused) {
		const std::size_t count = points.size();
		const std::size_t pairs = closed ? count : (count - 1);
		for (std::size_t first = 0; first < pairs; ++first) {
			const std::size_t second = (first + 1) % count;
			if (shorterThan(points[first], points[second], limits.leastPointDistanceMm) &&
				!(excused && excused(points[first], points[second]))) {
				return OutlinePair{first, second};
			}
		}
		return std::nullopt;
	}

	std::optional<OutlinePair> edgesMeeting(const geometry::Ring& points, bool closed) {
		const std::size_t count = points.size();
		const std::size_t edgeCount = closed ? count : (count - 1);
		for (std::size_t first = 0; first < edgeCount; ++first) {
			const geometry::Vec2i64& firstStart = points[first];
			const geometry::Vec2i64& firstEnd = points[(first + 1) % count];
			for (std::size_t second = first + 1; second < edgeCount; ++second) {
				const bool adjacent = (second == first + 1) || (closed && first == 0 && second == edgeCount - 1);
				if (!adjacent && geometry::intersectSegments(firstStart, firstEnd, points[second], points[(second + 1) % count]).relation !=
									 geometry::SegmentRelation::Disjoint) {
					return OutlinePair{first, second};
				}
			}
		}
		return std::nullopt;
	}

	bool isAreaTooSmall(double areaSquareMeters, double perimeterMeters, const OutlineLimits& limits) {
		return areaSquareMeters < limits.leastAreaSquareMeters - areaSlackSquareMeters(perimeterMeters);
	}

	std::optional<std::size_t> pointNearPole(const world::Frame& frame, const geometry::Ring& points) {
		// Corners are enough: the line between two of them passes nearer the pole by under 1 mm in 10 m, 10 mm in 64 m.
		for (std::size_t index = 0; index < points.size(); ++index) {
			if (tooCloseToPole(frame.point(points[index]))) {
				return index;
			}
		}
		return std::nullopt;
	}

} // namespace construction
