#include "EntityPosition.h"

#include "World.h"
#include "components/Location.h"
#include "components/Transform.h"

#include <cedar/utils/Log.h>

#include <cassert>
#include <cstdlib>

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
		const glm::vec2 meters = playFrameMeters(point);
		if (auto* location = world.getComponent<Location>(entity)) {
			location->point = point;
		} else {
			world.addComponent<Location>(entity, Location{point});
		}
		if (auto* position = world.getComponent<Position>(entity)) {
			position->value = meters;
		} else {
			world.addComponent<Position>(entity, Position{meters});
		}
	}

	void setPosition(World& world, EntityID entity, glm::vec2 playFrame) {
		setPosition(world, entity, playFramePoint(playFrame));
	}

	std::optional<EntityID> findPositionOffLocation(const World& world) {
		std::optional<EntityID> found;
		world.visitEach<Position>([&](EntityID entity, const Position& position) {
			const auto* location = world.getComponent<Location>(entity);
			if (location == nullptr || position.value != playFrameMeters(location->point)) {
				found = entity;
				return false;
			}
			return true;
		});
		if (!found) {
			world.visitEach<Location>([&](EntityID entity, const Location&) {
				if (!world.hasComponent<Position>(entity)) {
					found = entity;
					return false;
				}
				return true;
			});
		}
		return found;
	}

#ifndef NDEBUG
	void checkPositionsFollowLocations(const World& world) {
		const std::optional<EntityID> entity = findPositionOffLocation(world);
		if (!entity) {
			return;
		}
		const auto* position = world.getComponent<Position>(*entity);
		const auto* location = world.getComponent<Location>(*entity);
		if (position != nullptr && location != nullptr) {
			const glm::vec2 expected = playFrameMeters(location->point);
			LOG_ERROR(
				Engine,
				"Entity %llu's Position (%.9g, %.9g) is not its Location (%.9g, %.9g): a position was written past ecs::setPosition",
				static_cast<unsigned long long>(*entity),
				position->value.x,
				position->value.y,
				expected.x,
				expected.y
			);
		} else {
			LOG_ERROR(
				Engine,
				"Entity %llu holds a %s without a %s: a position was written past ecs::setPosition",
				static_cast<unsigned long long>(*entity),
				position != nullptr ? "Position" : "Location",
				position != nullptr ? "Location" : "Position"
			);
		}
		std::abort();
	}
#endif

} // namespace ecs
