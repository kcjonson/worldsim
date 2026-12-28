#pragma once

// The ground a field may have (docs/technical/fields-architecture.md): one answer for the player's tool, the dev verb,
// and a replay.

#include <polygon/Polygon.h>
#include <world/coordinates/Frame.h>

#include <string>

namespace construction {
	class DrawnAreas;
}

namespace ecs {
	class World;
}

namespace fields {

	/// Why no field lies under `ring`, millimetres in `frame`, in the player's words; empty when one may. All of it must be
	/// seen, away from the poles, ground that can be built on once it is cleared, and clear of every other drawn area. What
	/// stands on it is no reason: a field may be drawn over an installed item, which stays.
	[[nodiscard]] std::string
	judgeGround(ecs::World& world, const construction::DrawnAreas& areas, const world::Frame& frame, const geometry::Ring& ring);

} // namespace fields
