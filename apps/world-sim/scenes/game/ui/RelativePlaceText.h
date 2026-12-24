#pragma once

// A place as the ui shows it: whole metres east or west and north or south of someone (a colonist, the camera's
// centre), "12 m E, 4 m N". South is +y.

#include <glm/vec2.hpp>

#include <cmath>
#include <cstdlib>
#include <string>

namespace world_sim {

	[[nodiscard]] inline std::string relativePlaceText(glm::vec2 metersEastSouth) {
		const long east = std::lround(metersEastSouth.x);
		const long south = std::lround(metersEastSouth.y);
		return std::to_string(std::labs(east)) + " m " + (east < 0 ? "W" : "E") + ", " + std::to_string(std::labs(south)) + " m " +
			   (south > 0 ? "S" : "N");
	}

} // namespace world_sim
