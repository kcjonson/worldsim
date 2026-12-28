#pragma once

#include <world/coordinates/WorldPoint.h>

#include <string>

namespace ecs {
	class NavigationSystem;
	class PlayerVisibilitySystem;
} // namespace ecs

namespace construction {

	// Whether `point` is nearer to a pole than anything is built (worldgen::kUnbuildablePoleMeters). Things are dropped
	// and colonists walk there all the same.
	[[nodiscard]] bool tooCloseToPole(const world::WorldPoint& point);

	// Why the ground under `outline`, the whole of it, takes no drawn area, in the player's words; empty when it does. The
	// ground alone: what stands on it is cleared before anything is built there. With no `visibility` all of it counts as
	// seen, and with no `navigation` all of it is buildable.
	[[nodiscard]] std::string
	groundRefusal(const ecs::PlayerVisibilitySystem* visibility, const ecs::NavigationSystem* navigation, const world::PointRing& outline);

} // namespace construction
