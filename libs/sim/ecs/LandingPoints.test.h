#pragma once

// Tests place things in metres east and south of kLanding, which is the sheet's zero, and read positions back as
// offsets from it (metersFromSheetZero): the sim's tests and the game's.

#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/vec2.hpp>

#include <optional>
#include <vector>

namespace ecs::test {

	inline const world::WorldPoint		  kLanding = world::test::earthOrigin();
	inline const world::test::TestPoints fromLanding{kLanding};

	[[nodiscard]] inline world::WorldPoint pointFromLanding(glm::vec2 meters) {
		return kLanding + meters;
	}

	[[nodiscard]] inline std::vector<world::WorldPoint> pointsFromLanding(const std::vector<glm::vec2>& meters) {
		std::vector<world::WorldPoint> points;
		points.reserve(meters.size());
		for (const glm::vec2 offset : meters) {
			points.push_back(kLanding + offset);
		}
		return points;
	}

	[[nodiscard]] inline std::optional<world::WorldPoint> pointFromLanding(std::optional<glm::vec2> meters) {
		return meters.has_value() ? std::optional<world::WorldPoint>(kLanding + *meters) : std::nullopt;
	}

	[[nodiscard]] inline glm::vec2 metersFromSheetZero(world::WorldPoint point) {
		return world::offset(kLanding, point);
	}

	[[nodiscard]] inline std::optional<glm::vec2> metersFromSheetZero(std::optional<world::WorldPoint> point) {
		return point.has_value() ? std::optional<glm::vec2>(world::offset(kLanding, *point)) : std::nullopt;
	}

	[[nodiscard]] inline std::vector<glm::vec2> metersFromSheetZero(const std::vector<world::WorldPoint>& points) {
		std::vector<glm::vec2> meters;
		meters.reserve(points.size());
		for (const world::WorldPoint point : points) {
			meters.push_back(world::offset(kLanding, point));
		}
		return meters;
	}

} // namespace ecs::test
