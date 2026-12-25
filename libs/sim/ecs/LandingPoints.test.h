#pragma once

// Tests place things in metres east and south of kLanding, near the north-west corner of a chunk, and read positions back
// as offsets from it (metersFromLanding): the sim's tests and the game's.

#include "TestPlanet.test.h"

#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/vec2.hpp>

#include <optional>
#include <vector>

namespace ecs::test {

	inline const world::WorldPoint		  kLanding = world::test::origin() + glm::dvec2(-256.0, -256.0);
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

	[[nodiscard]] inline glm::vec2 metersFromLanding(world::WorldPoint point) {
		return world::offset(kLanding, point);
	}

	[[nodiscard]] inline std::optional<glm::vec2> metersFromLanding(std::optional<world::WorldPoint> point) {
		return point.has_value() ? std::optional<glm::vec2>(world::offset(kLanding, *point)) : std::nullopt;
	}

	[[nodiscard]] inline std::vector<glm::vec2> metersFromLanding(const std::vector<world::WorldPoint>& points) {
		std::vector<glm::vec2> meters;
		meters.reserve(points.size());
		for (const world::WorldPoint point : points) {
			meters.push_back(world::offset(kLanding, point));
		}
		return meters;
	}

} // namespace ecs::test
