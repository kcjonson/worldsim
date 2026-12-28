#include "OutlineRules.h"

#include "BuildableGround.h"
#include "LeastDistance.h"

#include <predicates/Predicates.h>
#include <world/coordinates/WorldGrid.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>

namespace construction {

	namespace {

		// How far along the line from `start` to `end`, metres in `frame`, a pole is nearest, 1 at `end`; none for a line that
		// comes no nearer one way than the other. The line is a great circle on the ground, so this is where the way out from
		// the planet's centre leans most along the axis.
		std::optional<double> nearestPoleAlong(const world::Frame& frame, const glm::dvec2& start, const glm::dvec2& end) {
			const geometry::globe::Frame& globe = frame.globe();
			const double				  radius = static_cast<double>(world::WorldGrid::active().planet().radiusMillimeters()) / 1000.0;
			const glm::dvec3			  out = globe.up() * radius + globe.east() * start.x + globe.south() * start.y;
			const glm::dvec2			  run = end - start;
			const glm::dvec3			  along = globe.east() * run.x + globe.south() * run.y;
			const double				  outAlong = glm::dot(out, along);
			const double				  turning = along.z * outAlong - out.z * glm::dot(along, along);
			if (turning == 0.0) {
				return std::nullopt;
			}
			return (out.z * outAlong - along.z * glm::dot(out, out)) / turning;
		}

	} // namespace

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

	std::optional<OutlinePair> cornerNearEdge(const geometry::Ring& ring, std::int64_t withinMm) {
		const std::size_t count = ring.size();
		for (std::size_t edge = 0; edge < count; ++edge) {
			const std::size_t		 next = (edge + 1) % count;
			const geometry::Vec2i64& start = ring[edge];
			const geometry::Vec2i64& end = ring[next];
			const auto [west, east] = std::minmax(start.x, end.x);
			const auto [north, south] = std::minmax(start.y, end.y);
			const std::int64_t left = west - withinMm;
			const std::int64_t right = east + withinMm;
			const std::int64_t top = north - withinMm;
			const std::int64_t bottom = south + withinMm;
			for (std::size_t corner = 0; corner < count; ++corner) {
				const geometry::Vec2i64& point = ring[corner];
				if (point.x < left || point.x > right || point.y < top || point.y > bottom || corner == edge || corner == next) {
					continue;
				}
				if (geometry::withinDistanceOfSegment(point, start, end, withinMm)) {
					return OutlinePair{corner, edge};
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

	bool ringNearPole(const world::Frame& frame, const geometry::Ring& ring) {
		if (pointNearPole(frame, ring)) {
			return true;
		}
		const auto metersOf = [](const geometry::Vec2i64& corner) {
			return glm::dvec2(static_cast<double>(corner.x), static_cast<double>(corner.y)) / static_cast<double>(geometry::kMillimetersPerMeter);
		};
		for (std::size_t edge = 0; edge < ring.size(); ++edge) {
			const glm::dvec2			start = metersOf(ring[edge]);
			const glm::dvec2			end = metersOf(ring[(edge + 1) % ring.size()]);
			const std::optional<double> nearest = nearestPoleAlong(frame, start, end);
			if (nearest && *nearest > 0.0 && *nearest < 1.0 && tooCloseToPole(frame.point(start + (end - start) * *nearest))) {
				return true;
			}
		}
		return false;
	}

} // namespace construction
