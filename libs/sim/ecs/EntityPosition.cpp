#include "EntityPosition.h"

#include "World.h"
#include "components/Location.h"

#include <cassert>

namespace ecs {

	world::WorldPoint playFramePoint(glm::vec2 meters) {
		return world::WorldPoint{} + meters;
	}

	world::WorldPoint playFramePoint(geometry::Vec2i64 millimeters) {
		return world::WorldPoint::fromMillimeters(world::WorldPoint{}.sheet(), millimeters);
	}

	std::vector<world::WorldPoint> playFramePoints(const std::vector<glm::vec2>& meters) {
		std::vector<world::WorldPoint> points;
		points.reserve(meters.size());
		for (const glm::vec2 point : meters) {
			points.push_back(playFramePoint(point));
		}
		return points;
	}

	glm::vec2 playFrameMeters(world::WorldPoint point) {
		return world::offset(world::WorldPoint{}, point);
	}

	geometry::Vec2i64 playFrameMillimeters(world::WorldPoint point) {
		return point.millimeters();
	}

	std::vector<geometry::Vec2i64> playFrameMillimeters(const world::PointRing& ring) {
		std::vector<geometry::Vec2i64> millimeters;
		millimeters.reserve(ring.size());
		for (const world::WorldPoint& point : ring) {
			millimeters.push_back(point.millimeters());
		}
		return millimeters;
	}

	void setPosition(World& world, EntityID entity, world::WorldPoint point) {
		assert(world.isAlive(entity) && "setPosition on an entity that is not alive");
		if (auto* location = world.getComponent<Location>(entity)) {
			location->point = point;
		} else {
			world.addComponent<Location>(entity, Location{point});
		}
	}

} // namespace ecs
