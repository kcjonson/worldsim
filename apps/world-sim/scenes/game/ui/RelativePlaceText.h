#pragma once

// A place as the ui shows it: whole metres east or west and north or south of someone (a colonist, the camera's
// centre), "12 m E, 4 m N". North is +y.

#include <glm/vec2.hpp>

#include <cmath>
#include <cstdlib>
#include <string>

namespace world_sim {

	[[nodiscard]] inline std::string relativePlaceText(glm::vec2 metersEastNorth) {
		const long east = std::lround(metersEastNorth.x);
		const long north = std::lround(metersEastNorth.y);
		return std::to_string(std::labs(east)) + " m " + (east < 0 ? "W" : "E") + ", " + std::to_string(std::labs(north)) + " m " +
			   (north < 0 ? "S" : "N");
	}

} // namespace world_sim
