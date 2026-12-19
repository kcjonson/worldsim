#pragma once

// The game tests' places: metres east and north of the landing, the landing-laid sheet's zero.

#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/vec2.hpp>

namespace world_sim::testing {

	inline const world::test::TestPoints fromLanding{world::WorldPoint{}};

	inline world::WorldPoint fromLandingPoint(glm::vec2 meters) {
		return fromLanding(meters.x, meters.y);
	}

	// A point's metres east and north of the landing.
	inline glm::vec2 landingMetersOf(world::WorldPoint point) {
		return world::offset(fromLanding.origin, point);
	}

} // namespace world_sim::testing
