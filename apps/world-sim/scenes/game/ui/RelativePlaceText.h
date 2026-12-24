#pragma once

// A place as the ui shows it: how far it is from someone (a colonist, the camera's centre) in whole metres, and which way
// of the eight compass points the straight line to it sets off, "13 m NE". South is +y.

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>

namespace world_sim {

	[[nodiscard]] inline std::string relativePlaceText(glm::vec2 metersEastSouth) {
		const long meters = std::lround(glm::length(metersEastSouth));
		if (meters == 0) {
			return "0 m";
		}
		constexpr std::array<const char*, 8> kPoints{"E", "SE", "S", "SW", "W", "NW", "N", "NE"};
		const float							 eighths = std::atan2(metersEastSouth.y, metersEastSouth.x) * 4.0F / std::numbers::pi_v<float>;
		const auto							 point = static_cast<std::size_t>((std::lround(eighths) + 8) % 8);
		return std::to_string(meters) + " m " + kPoints[point];
	}

} // namespace world_sim
