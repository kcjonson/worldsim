#include "EntityPosition.h"

#include "World.h"
#include "components/Location.h"

#include <cassert>

namespace ecs {

	world::WorldPoint placeOf(const World& world, EntityID entity) {
		const auto* location = world.getComponent<Location>(entity);
		return location != nullptr ? location->point : world::WorldPoint{};
	}

	void setPosition(World& world, EntityID entity, world::WorldPoint point) {
		assert(world.isAlive(entity) && "setPosition on an entity that is not alive");
		if (auto* location = world.getComponent<Location>(entity)) {
			*location = Location{point};
		} else {
			world.addComponent<Location>(entity, Location{point});
		}
		world.chunkHolds().moved(entity, point);
	}

} // namespace ecs
