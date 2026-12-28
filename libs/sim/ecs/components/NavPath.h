#pragma once

#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace ecs {

// A computed route for a mobile agent: an ordered list of waypoints from near the agent's current
// position to its goal. MovementSystem steers toward waypoints[current] and advances `current` on
// arrival; NavigationSystem answers the query that fills `waypoints`. Empty/invalid until a path is set.
struct NavPath {
	std::vector<world::WorldPoint> waypoints; // start..goal; [0] is near current pos
	std::size_t					   current = 0; // index of the next waypoint to steer toward
	float						   toCorner = std::numeric_limits<float>::max(); // metres to waypoints[current] as MovementSystem's last tick sent him there; max if it didn't
	bool						   valid = false;
	std::uint64_t				   routeNumber = 0; // its own for every route that lands, so that what is worked out for one is not read for the next

	// Staleness stamps captured when this route was planned. The replan-on-discovery
	// loop compares them against the colonist's current Memory::beliefVersion and the
	// NavigationSystem's generation(); a mismatch means the belief or the mesh moved
	// since planning, so the same-goal path must be re-requested. Cheap to compare, no
	// re-query needed to know the route is stale.
	std::uint64_t builtBeliefVersion = 0; // Memory::beliefVersion at plan time
	std::uint64_t builtNavVersion = 0;	  // NavigationSystem::generation() at plan time

	[[nodiscard]] bool done() const { return !valid || current >= waypoints.size(); }
};

} // namespace ecs
