#pragma once

#include "Place.h"
#include "SpaceGrid.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

// Distances on the ground in doubles, for finding what is near before anything exact is asked. Internal to geometry.

namespace geometry::globe {

	// Where a place is, in millimetres from the planet's centre: good to a hundred-thousandth of one on the largest planet.
	inline glm::dvec3 spotOf(const Planet& planet, const Place& place) {
		const glm::dvec3 direction(directionOf(place));
		return direction * (static_cast<double>(planet.radiusMillimeters()) / std::sqrt(glm::dot(direction, direction)));
	}

	// The shortest line on the ground between two spots.
	struct SpotLine {
		glm::dvec3 from;
		glm::dvec3 to;

		// How far the ground rises over the straight line between the ends, and then some.
		double rise() const {
			const glm::dvec3 way = to - from;
			return glm::dot(way, way) / std::sqrt(glm::dot(from, from));
		}

		// How far a spot is, straight through the ground, which for anything within some kilometres is the way along it.
		double distanceTo(const glm::dvec3& spot) const {
			const glm::dvec3 way = to - from;
			const glm::dvec3 normal = glm::cross(from, way);
			const glm::dvec3 gap = spot - from;
			if (glm::dot(glm::cross(normal, from), gap) <= 0.0) {
				return std::sqrt(glm::dot(gap, gap));
			}
			const glm::dvec3 endGap = spot - to;
			if (glm::dot(glm::cross(to, normal), endGap) <= 0.0) {
				return std::sqrt(glm::dot(endGap, endGap));
			}
			return std::abs(glm::dot(normal, gap)) / std::sqrt(glm::dot(normal, normal));
		}

		// Whether both ends of another line are more than `reach` to one side of this one's circle, and so all of it is.
		bool hasBeside(const SpotLine& other, double reach) const {
			const glm::dvec3 normal = glm::cross(from, to - from);
			const double	 far = reach * std::sqrt(glm::dot(normal, normal));
			const double	 first = glm::dot(normal, other.from - from);
			const double	 second = glm::dot(normal, other.to - from);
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

	// Many lines, for asking how near a spot comes to any. They are kept in runs with a box round each, so lines added one
	// after another should lie near each other.
	class NearLines {
	  public:
		void add(const SpotLine& line) {
			const Run round = runRound(line);
			if (lines.size() % kRun == 0) {
				runs.push_back(round);
			} else {
				runs.back() = {glm::min(runs.back().low, round.low), glm::max(runs.back().high, round.high)};
			}
			lines.push_back(line);
		}

		// Infinitely far when none is nearer than `reach`.
		double distanceTo(const glm::dvec3& spot, double reach) const {
			double nearest = reach;
			any({spot, spot}, nearest, [&](const SpotLine& line) {
				nearest = std::min(nearest, line.distanceTo(spot));
				return false;
			});
			return nearest < reach ? nearest : std::numeric_limits<double>::infinity();
		}

		bool isWithin(const SpotLine& other, double reach) const {
			return any(runRound(other), reach, [&](const SpotLine& line) { return line.isWithin(other, reach); });
		}

		// Whether one nearer to `apex` than `reach` may have some of itself between the ways from there to `right` and to
		// `left`, or on them.
		bool anyBetween(const glm::dvec3& apex, const glm::dvec3& right, const glm::dvec3& left, double reach) const {
			constexpr double kAsideMillimeters = 1.0;
			const glm::dvec3 rightNormal = glm::cross(apex, right - apex);
			const glm::dvec3 leftNormal = glm::cross(left - apex, apex);
			const double	 rightLeast = -kAsideMillimeters * std::sqrt(glm::dot(rightNormal, rightNormal));
			const double	 leftLeast = -kAsideMillimeters * std::sqrt(glm::dot(leftNormal, leftNormal));
			return any({apex, apex}, reach, [&](const SpotLine& line) {
				const glm::dvec3 from = line.from - apex;
				const glm::dvec3 to = line.to - apex;
				if ((glm::dot(rightNormal, from) < rightLeast && glm::dot(rightNormal, to) < rightLeast) ||
					(glm::dot(leftNormal, from) < leftLeast && glm::dot(leftNormal, to) < leftLeast)) {
					return false;
				}
				return line.distanceTo(apex) < reach;
			});
		}

	  private:
		static constexpr std::size_t kRun = 8;

		struct Run {
			glm::dvec3 low;
			glm::dvec3 high;
		};

		static Run runRound(const SpotLine& line) {
			const double rise = line.rise();
			return {glm::min(line.from, line.to) - rise, glm::max(line.from, line.to) + rise};
		}

		// Visits the lines of each run that is within `reach` of a box, which is read again for each run.
		template <typename Visit>
		bool any(const Run& round, const double& reach, const Visit& visit) const {
			for (std::size_t run = 0; run < runs.size(); ++run) {
				const glm::dvec3 gap = glm::max(glm::max(runs[run].low - round.high, round.low - runs[run].high), glm::dvec3(0.0));
				if (glm::dot(gap, gap) > reach * reach) {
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
		constexpr double kPieceMillimeters = 8'000.0;
		constexpr double kMostPieces = 256.0;
		const glm::dvec3 way = line.to - line.from;
		const double	 margin = reach + line.rise();
		const double	 pieces = std::clamp(std::ceil(std::sqrt(glm::dot(way, way)) / kPieceMillimeters), 1.0, kMostPieces);
		glm::dvec3		 start = line.from;
		for (double piece = 1.0; piece <= pieces; ++piece) {
			const glm::dvec3 end = line.from + way * (piece / pieces);
			visit(SpaceBox{glm::i64vec3(glm::floor(glm::min(start, end) - margin)), glm::i64vec3(glm::ceil(glm::max(start, end) + margin))}
			);
			start = end;
		}
	}

} // namespace geometry::globe
