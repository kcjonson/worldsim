#pragma once

#include "TakeApart.h"
#include "World.h"
#include "components/Packaged.h"
#include "components/WorkQueue.h"

namespace ecs {

	[[nodiscard]] inline bool isInstalledStation(const World& world, EntityID entity) {
		return world.hasComponent<WorkQueue>(entity) && !world.hasComponent<Packaged>(entity);
	}

	/// A station takes orders and work only once it is installed, and while it isn't ordered taken apart. One in its crate
	/// or under that order keeps its queue and its store, so it comes out of either as it went in, but nothing is ordered,
	/// hauled, or crafted at it.
	[[nodiscard]] inline bool isWorkingStation(const World& world, EntityID entity) {
		return isInstalledStation(world, entity) && !isOrderedApart(world, entity);
	}

} // namespace ecs
