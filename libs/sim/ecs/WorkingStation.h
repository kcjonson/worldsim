#pragma once

#include "World.h"
#include "components/Packaged.h"
#include "components/WorkQueue.h"

namespace ecs {

	/// A station takes orders and work only once it is installed. One in its crate keeps its queue and its store,
	/// so it comes out of a crate as it went in, but nothing is ordered, hauled, or crafted at it.
	[[nodiscard]] inline bool isWorkingStation(const World& world, EntityID entity) {
		return world.hasComponent<WorkQueue>(entity) && !world.hasComponent<Packaged>(entity);
	}

} // namespace ecs
