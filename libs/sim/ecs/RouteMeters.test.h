#pragma once

// Tests write routes in play-frame metres; nav takes and gives them as world points.

#include "EntityPosition.h"
#include "systems/NavigationSystem.h"

#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <vector>

namespace ecs::test {

	[[nodiscard]] inline std::vector<world::WorldPoint> playFramePointsOf(const std::vector<glm::vec2>& meters) {
		std::vector<world::WorldPoint> points;
		points.reserve(meters.size());
		for (const glm::vec2 waypoint : meters) {
			points.push_back(playFramePoint(waypoint));
		}
		return points;
	}

	[[nodiscard]] inline std::vector<glm::vec2> playFrameMetersOf(const std::vector<world::WorldPoint>& points) {
		std::vector<glm::vec2> meters;
		meters.reserve(points.size());
		for (const world::WorldPoint point : points) {
			meters.push_back(playFrameMeters(point));
		}
		return meters;
	}

	template <typename Goals>
	[[nodiscard]] nav::RouteTicket requestRouteMeters(NavigationSystem& navigation, glm::vec2 start, const Goals& goals, float radiusMeters,
													  const geometry::nav::BeliefFilter& belief = {}) {
		std::vector<world::WorldPoint> points;
		for (const glm::vec2 goal : goals) {
			points.push_back(playFramePoint(goal));
		}
		return navigation.requestRoute(playFramePoint(start), points, radiusMeters, belief);
	}

} // namespace ecs::test
