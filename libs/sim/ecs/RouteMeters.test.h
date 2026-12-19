#pragma once

// Tests write routes in metres from the landing; nav takes and gives them as world points.

#include "LandingPoints.test.h"
#include "systems/NavigationSystem.h"

#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <vector>

namespace ecs::test {

	template <typename Goals>
	[[nodiscard]] nav::RouteTicket requestRouteMeters(NavigationSystem& navigation, glm::vec2 start, const Goals& goals, float radiusMeters,
													  const geometry::nav::BeliefFilter& belief = {}) {
		std::vector<world::WorldPoint> points;
		for (const glm::vec2 goal : goals) {
			points.push_back(kLanding + goal);
		}
		return navigation.requestRoute(kLanding + start, points, radiusMeters, belief);
	}

} // namespace ecs::test
