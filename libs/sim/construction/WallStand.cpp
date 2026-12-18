#include "WallStand.h"

#include <predicates/Predicates.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace construction {

	namespace {
		// A stepped-out disc lands this far past the band's edge, so rounding never leaves it touching.
		constexpr float kStepOutSlackMeters = 0.001F;
		// Rounding allowed on the serves test's distance and span.
		constexpr float kServesSlackMeters = 0.001F;
		// Closer than this to the band's body, a point gives no direction out of it.
		constexpr float kOnTheLineMeters = 1e-4F;
	} // namespace

	glm::vec2 closestOnSegment(glm::vec2 position, glm::vec2 start, glm::vec2 end) {
		const glm::vec2 along = end - start;
		const float		lengthSquared = glm::dot(along, along);
		if (lengthSquared <= 0.0F) {
			return start;
		}
		return start + along * std::clamp(glm::dot(position - start, along) / lengthSquared, 0.0F, 1.0F);
	}

	glm::vec2 WallBand::closestPoint(glm::vec2 position) const {
		return closestOnSegment(position, start, end);
	}

	WallBand::Nearest WallBand::nearestOfBody(glm::vec2 position) const {
		const glm::vec2 centreline = closestPoint(position);
		const glm::vec2 run		   = end - start;
		const float		length	   = glm::length(run);
		if (length <= 0.0F) {
			return {.point = centreline, .depth = halfThicknessMeters};
		}
		const glm::vec2 direction = run / length;
		const glm::vec2 across{-direction.y, direction.x};
		const float		along = glm::dot(position - start, direction);
		if ((along < 0.0F && freeStart) || (along > length && freeEnd)) {
			const float offCentre = std::clamp(glm::dot(position - centreline, across), -halfThicknessMeters, halfThicknessMeters);
			return {.point = centreline + across * offCentre, .depth = 0.0F, .outwardOnBody = along < 0.0F ? -direction : direction};
		}
		return {.point = centreline, .depth = halfThicknessMeters, .outwardOnBody = across};
	}

	bool WallBand::overlaps(glm::vec2 position, float radiusMeters) const {
		const Nearest nearest = nearestOfBody(position);
		return glm::distance(position, nearest.point) < nearest.depth + radiusMeters;
	}

	glm::vec2 WallBand::offsetClear(glm::vec2 position, float radiusMeters) const {
		const Nearest	nearest	  = nearestOfBody(position);
		const glm::vec2 outward	  = position - nearest.point;
		const float		distance  = glm::length(outward);
		const float		clearance = nearest.depth + radiusMeters;
		if (distance >= clearance) {
			return {0.0F, 0.0F};
		}
		if (distance > kOnTheLineMeters) {
			return outward * ((clearance - distance) / distance);
		}
		return nearest.outwardOnBody * clearance - outward;
	}

	glm::vec2 WallBand::stepOut(glm::vec2 position, float radiusMeters, glm::vec2 outward) const {
		return closestPoint(position) + outward * (halfThicknessMeters + radiusMeters + kStepOutSlackMeters);
	}

	float WallStand::standOffset(float agentRadiusMeters) const {
		return halfThicknessMeters + agentRadiusMeters + kStandMarginMeters;
	}

	world::WorldPoint WallStand::standPoint(float agentRadiusMeters, float alongMeters) const {
		const glm::vec2 along{outward.y, -outward.x};
		return midpoint + (along * alongMeters + outward * standOffset(agentRadiusMeters));
	}

	std::array<world::WorldPoint, 5> WallStand::standPoints(float agentRadiusMeters) const {
		const float						 reach = std::max(0.0F, halfLengthMeters - standOffset(agentRadiusMeters));
		std::array<world::WorldPoint, 5> points{};
		for (std::size_t probe = 0; probe < points.size(); ++probe) {
			points[probe] = standPoint(agentRadiusMeters, std::clamp(kProbeFractions[probe] * halfLengthMeters, -reach, reach));
		}
		return points;
	}

	bool WallStand::onSide(const world::WorldPoint& position) const {
		return glm::dot(world::offset(midpoint, position), outward) > 0.0F;
	}

	bool WallStand::shutIn(const world::WorldPoint& point) const {
		if (shutRegion == nullptr || !shutRegion->frame.reaches(point)) {
			return false;
		}
		const geometry::Vec2i64 millimeters = shutRegion->frame.millimeters(point);
		return std::any_of(shutRegion->rooms.begin(), shutRegion->rooms.end(), [&](const ShutRoom& room) {
			if (geometry::pointInPolygon(millimeters, room.ring) == geometry::PointInPolygon::Outside) {
				return false;
			}
			return std::none_of(room.holes.begin(), room.holes.end(), [&](const geometry::Ring& hole) {
				return geometry::pointInPolygon(millimeters, hole) == geometry::PointInPolygon::Inside;
			});
		});
	}

	bool WallStand::serves(const world::WorldPoint& point, const world::WorldPoint& stand, float agentRadiusMeters) const {
		const glm::vec2 along{outward.y, -outward.x};
		return onSide(point) && world::distanceMeters(point, stand) <= static_cast<double>(standOffset(agentRadiusMeters) + kServesSlackMeters) &&
			   std::abs(glm::dot(world::offset(midpoint, point), along)) <= halfLengthMeters + kServesSlackMeters && !shutIn(point);
	}

} // namespace construction
