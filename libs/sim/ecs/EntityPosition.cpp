#include "EntityPosition.h"

#include "World.h"
#include "components/Location.h"

#include <cassert>

namespace ecs {

	void setPosition(World& world, EntityID entity, world::WorldPoint point) {
		assert(world.isAlive(entity) && "setPosition on an entity that is not alive");
		if (auto* location = world.getComponent<Location>(entity)) {
			location->point = point;
		} else {
			world.addComponent<Location>(entity, Location{point});
		}
		world.chunkHolds().moved(entity, point);
	}

} // namespace ecs
