#pragma once

// The one way an entity's position is written (docs/technical/world-coordinates.md section 13, step 2).
// Location is the truth; Position is its play-frame value, kept beside it for the readers that have not
// moved to points yet.

#include "EntityID.h"

#include <world/coordinates/WorldPoint.h>

#include <core/Vec2i64.h>

#include <glm/vec2.hpp>

#include <optional>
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

	// Sets the entity's Location and, in the same call, its Position to the Location's play-frame value, adding
	// either one the entity lacks.
	void setPosition(World& world, EntityID entity, world::WorldPoint point);
	void setPosition(World& world, EntityID entity, glm::vec2 playFrame);

	// The first entity whose Position is not its Location's play-frame value, or that holds one without the other.
	[[nodiscard]] std::optional<EntityID> findPositionOffLocation(const World& world);

#ifndef NDEBUG
	// Run at the end of every tick in Debug builds: a position written past setPosition aborts the game. Not in
	// RelWithDebInfo, which perf captures time: it visits every positioned entity, tens of microseconds a tick for a colony.
	void checkPositionsFollowLocations(const World& world);
#endif

} // namespace ecs
