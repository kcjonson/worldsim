#pragma once

#include <functional>

#include <world/coordinates/WorldPoint.h>

namespace ecs {

	/// Where packaged furniture set down at `at` lands: walkable ground off every doorway, off every field but one `at` is
	/// well inside, and off every unbuilt footprint but one `at` is well inside that is still being cleared (sitesToKeepOff), clear of what lies around, by the loose-drop rule.
	/// The one set-down rule, given to the colonist setting an item down (AIDecisionSystem, ActionSystem), the crate of a
	/// colonist who is killed (followDestroyedHoldersAndOwners),
	/// and the move of items off a site completed at once (ConstructionSystem).
	using SetDownSpotCallback = std::function<world::WorldPoint(world::WorldPoint at)>;

} // namespace ecs
