#pragma once

// A place as the ui shows it: how far it is from someone (a colonist, the camera's centre) in whole metres, and which way
// of the eight compass points the straight line to it sets off, "13 m NE". South is +y.

#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>

namespace world_sim {

	[[nodiscard]] inline std::string relativePlaceText(world::WorldPoint from, world::WorldPoint place) {
		const long meters = std::lround(world::distanceMeters(from, place));
		if (meters == 0) {
			return "0 m";
		}
		constexpr std::array<const char*, 8> kPoints{"E", "SE", "S", "SW", "W", "NW", "N", "NE"};
		const glm::dvec2					 way = world::directionTo(from, place);
		const double						 eighths = std::atan2(way.y, way.x) * 4.0 / std::numbers::pi;
		const auto							 point = static_cast<std::size_t>((std::lround(eighths) + 8) % 8);
		return std::to_string(meters) + " m " + kPoints[point];
	}

} // namespace world_sim
