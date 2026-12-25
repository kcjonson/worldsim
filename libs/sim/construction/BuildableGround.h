#pragma once

#include <world/coordinates/WorldPoint.h>

namespace construction {

	// Whether `point` is nearer to a pole than anything is built (worldgen::kUnbuildablePoleMeters). Things are dropped
	// and colonists walk there all the same.
	[[nodiscard]] bool tooCloseToPole(const world::WorldPoint& point);

} // namespace construction
