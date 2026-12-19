#pragma once

// The one way an entity's position is written (docs/technical/world-coordinates.md section 13, step 2), and the
// play frame's conversions for the callers that have not left it.

#include "EntityID.h"

#include <world/coordinates/WorldPoint.h>

#include <core/Vec2i64.h>

#include <glm/vec2.hpp>

#include <vector>

namespace ecs {

	class World;

	// The play frame: float metres from the landing, which is the landing-laid sheet's zero, and integer millimetres
	// measured from the same zero, which the task-side copies of construction's footprints hold until step 16.
	[[nodiscard]] world::WorldPoint playFramePoint(glm::vec2 meters);
	[[nodiscard]] world::WorldPoint playFramePoint(geometry::Vec2i64 millimeters);
	[[nodiscard]] std::vector<world::WorldPoint> playFramePoints(const std::vector<glm::vec2>& meters);
	[[nodiscard]] glm::vec2			playFrameMeters(world::WorldPoint point);
	[[nodiscard]] geometry::Vec2i64 playFrameMillimeters(world::WorldPoint point); // nearest, ties up
	[[nodiscard]] std::vector<geometry::Vec2i64> playFrameMillimeters(const world::PointRing& ring);

	// Metres between two points, as the float the decisions and actions rank and compare by.
	[[nodiscard]] inline float metersApart(world::WorldPoint first, world::WorldPoint second) {
		return static_cast<float>(world::distanceMeters(first, second));
	}

	// Sets the entity's Location, adding it if the entity lacks one.
	void setPosition(World& world, EntityID entity, world::WorldPoint point);

} // namespace ecs
