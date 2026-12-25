#pragma once

#include "Place.h"
#include "PlainVector.h"
#include "SpaceGrid.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

// Distances on the ground in doubles, for finding what is near before anything exact is asked. Internal to geometry.

namespace geometry::globe {

	// Where a place is, in millimetres from the planet's centre: good to a hundred-thousandth of one on the largest planet.
	inline PlainVector3 spotOf(const Planet& planet, const Place& place) {
		const PlainVector3 direction(directionOf(place));
		return direction * (static_cast<double>(planet.radiusMillimeters()) / lengthOf(direction));
	}

	// The shortest line on the ground between two spots.
	struct SpotLine {
		PlainVector3 from;
		PlainVector3 to;

		// How far the ground rises over the straight line between the ends, and then some.
		double rise() const {
			const PlainVector3 way = to - from;
			return dot(way, way) / lengthOf(from);
		}

		// How far a spot is, straight through the ground, which for anything within some kilometres is the way along it.
		double distanceTo(const PlainVector3& spot) const {
			const PlainVector3 way = to - from;
			const PlainVector3 normal = cross(from, way);
			const PlainVector3 gap = spot - from;
			if (dot(cross(normal, from), gap) <= 0.0) {
				return lengthOf(gap);
			}
			const PlainVector3 endGap = spot - to;
			if (dot(cross(to, normal), endGap) <= 0.0) {
				return lengthOf(endGap);
			}
			return std::abs(dot(normal, gap)) / lengthOf(normal);
		}

		// Whether both ends of another line are more than `reach` to one side of this one's circle, and so all of it is.
		bool hasBeside(const SpotLine& other, double reach) const {
			const PlainVector3 normal = cross(from, to - from);
			const double	   far = reach * lengthOf(normal);
			const double	   first = dot(normal, other.from - from);
			const double	   second = dot(normal, other.to - from);
			return (first > far && second > far) || (first < -far && second < -far);
		}

		bool isWithin(const SpotLine& other, double reach) const {
			if (hasBeside(other, reach) || other.hasBeside(*this, reach)) {
				return false;
			}
			return distanceTo(other.from) <= reach || distanceTo(other.to) <= reach || other.distanceTo(from) <= reach ||
				   other.distanceTo(to) <= reach || (!hasBeside(other, 0.0) && !other.hasBeside(*this, 0.0));
		}
	};

	struct FlatLine {
		glm::dvec2 from;
		glm::dvec2 to;
	};

	// The part of `line` within `reach` of `edge`, as a stretch of 0 to 1 along it; an empty one ends before it starts.
	inline std::pair<double, double> stretchNear(const FlatLine& line, const FlatLine& edge, double reach) {
		const auto cross = [](const glm::dvec2& one, const glm::dvec2& other) {
			return one.x * other.y - one.y * other.x;
		};
		const glm::dvec2 way = line.to - line.from;
		const double	 squared = glm::dot(way, way);
		double			 low = 1.0;
		double			 high = 0.0;
		const auto		 take = [&](double first, double second) {
			  first = std::max(first, 0.0);
			  second = std::min(second, 1.0);
			  if (first <= second) {
				  low = std::min(low, first);
				  high = std::max(high, second);
			  }
		};
		for (const glm::dvec2& end : {edge.from, edge.to}) {
			const glm::dvec2 gap = end - line.from;
			const double	 middle = glm::dot(gap, way) / squared;
			const double	 aside = cross(way, gap) / std::sqrt(squared);
			if (std::abs(aside) <= reach) {
				const double half = std::sqrt((reach * reach - aside * aside) / squared);
				take(middle - half, middle + half);
			}
		}
		// The band along the edge: where the distance from the edge's line and the way along it are both in range.
		const glm::dvec2 along = edge.to - edge.from;
		const double	 edgeLength = std::sqrt(glm::dot(along, along));
		double			 first = 0.0;
		double			 second = 1.0;
		const auto		 clip = [&](double start, double slope, double least, double most) {
			  if (slope == 0.0) {
				  if (start < least || start > most) {
					  second = -1.0;
				  }
				  return;
			  }
			  const double at = (least - start) / slope;
			  const double other = (most - start) / slope;
			  first = std::max(first, std::min(at, other));
			  second = std::min(second, std::max(at, other));
		};
		if (edgeLength > 0.0) {
			const glm::dvec2 unit = along / edgeLength;
			clip(cross(unit, line.from - edge.from), cross(unit, way), -reach, reach);
			clip(glm::dot(unit, line.from - edge.from), glm::dot(unit, way), 0.0, edgeLength);
			if (first <= second) {
				take(first, second);
			}
		}
		return {low, high};
	}

	// Many lines, for asking how near a spot comes to any. They are kept in runs with a box round each, so lines added one
	// after another should lie near each other.
	class NearLines {
	  public:
		void add(const SpotLine& line) {
			const Run round = runRound(line);
			if (lines.size() % kRun == 0) {
				runs.push_back(round);
			} else {
				runs.back() = {leastOf(runs.back().low, round.low), mostOf(runs.back().high, round.high)};
			}
			lines.push_back(line);
		}

		// Infinitely far when none is nearer than `reach`.
		double distanceTo(const PlainVector3& spot, double reach) const {
			double nearest = reach;
			any({spot, spot}, nearest, [&](const SpotLine& line) {
				nearest = std::min(nearest, line.distanceTo(spot));
				return false;
			});
			return nearest < reach ? nearest : std::numeric_limits<double>::infinity();
		}

		// Calls `visit` with every line within `reach` of one, and maybe some that aren't.
		template <typename Visit>
		void forEachNear(const SpotLine& other, double reach, const Visit& visit) const {
			any(runRound(other), reach, [&](const SpotLine& line) {
				visit(line);
				return false;
			});
		}

		void clear() {
			lines.clear();
			runs.clear();
		}

		bool isWithin(const SpotLine& other, double reach) const {
			return any(runRound(other), reach, [&](const SpotLine& line) { return line.isWithin(other, reach); });
		}

		// Whether one nearer to `apex` than `reach` may have some of itself between the ways from there to `right` and to
		// `left`, or on them.
		bool anyBetween(const PlainVector3& apex, const PlainVector3& right, const PlainVector3& left, double reach) const {
			constexpr double   kAsideMillimeters = 1.0;
			const PlainVector3 rightNormal = cross(apex, right - apex);
			const PlainVector3 leftNormal = cross(left - apex, apex);
			const double	   rightLeast = -kAsideMillimeters * lengthOf(rightNormal);
			const double	   leftLeast = -kAsideMillimeters * lengthOf(leftNormal);
			return any({apex, apex}, reach, [&](const SpotLine& line) {
				const PlainVector3 from = line.from - apex;
				const PlainVector3 to = line.to - apex;
				if ((dot(rightNormal, from) < rightLeast && dot(rightNormal, to) < rightLeast) ||
					(dot(leftNormal, from) < leftLeast && dot(leftNormal, to) < leftLeast)) {
					return false;
				}
				return line.distanceTo(apex) < reach;
			});
		}

	  private:
		static constexpr std::size_t kRun = 8;

		struct Run {
			PlainVector3 low;
			PlainVector3 high;
		};

		static Run runRound(const SpotLine& line) {
			const double rise = line.rise();
			return {leastOf(line.from, line.to) - rise, mostOf(line.from, line.to) + rise};
		}

		// Visits the lines of each run that is within `reach` of a box, which is read again for each run.
		template <typename Visit>
		bool any(const Run& round, const double& reach, const Visit& visit) const {
			for (std::size_t run = 0; run < runs.size(); ++run) {
				const PlainVector3 gap = mostOf(mostOf(runs[run].low - round.high, round.low - runs[run].high), PlainVector3());
				if (dot(gap, gap) > reach * reach) {
					continue;
				}
				for (std::size_t at = run * kRun; at < std::min(lines.size(), (run + 1) * kRun); ++at) {
					if (visit(lines[at])) {
						return true;
					}
				}
			}
			return false;
		}

		std::vector<SpotLine> lines;
		std::vector<Run>	  runs;
	};

	// Calls `visit` with boxes that together hold every spot within `reach` of a line: one for each few metres of it, as the
	// box round a whole long line is mostly nowhere near it.
	template <typename Visit>
	void forEachBoxAlong(const SpotLine& line, double reach, const Visit& visit) {
		constexpr double   kPieceMillimeters = 8'000.0;
		constexpr double   kMostPieces = 256.0;
		const PlainVector3 way = line.to - line.from;
		const double	   margin = reach + line.rise();
		const double	   pieces = std::clamp(std::ceil(lengthOf(way) / kPieceMillimeters), 1.0, kMostPieces);
		PlainVector3	   start = line.from;
		for (double piece = 1.0; piece <= pieces; ++piece) {
			const PlainVector3 end = line.from + way * (piece / pieces);
			const PlainVector3 low = leastOf(start, end) - margin;
			const PlainVector3 high = mostOf(start, end) + margin;
			visit(SpaceBox{
				wholeOf({std::floor(low.x), std::floor(low.y), std::floor(low.z)}),
				wholeOf({std::ceil(high.x), std::ceil(high.y), std::ceil(high.z)})
			});
			start = end;
		}
	}

} // namespace geometry::globe
