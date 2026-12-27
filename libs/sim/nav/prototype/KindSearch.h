#pragma once

#include "KindMesh.h"

#include <globe/PathQuery.h>
#include <nav/PathQuery.h>

#include <cstdint>

// The game's path search over a KindMesh, by its own code (nav/PathSearch.h): only what a mover may cross is different. The
// truth keeps to detailed ground, and a belief crosses sparse ground too.

namespace geometry::nav {

	extern template class PathSearch<globe::KindView>;

} // namespace geometry::nav

namespace geometry::globe {

	using KindSearch = nav::PathSearch<KindView>;

	// `goalSidePhase` is SearchArgs', and nothing without one: from the start only.
	PathResult pathThrough(
		const KindView&			 mesh,
		const Place&			 start,
		const Place&			 goal,
		std::int64_t			 agentRadiusMillimeters,
		const nav::BeliefFilter& belief = {},
		std::uint32_t			 goalSidePhase = 0
	);

	std::int32_t standingTriangle(const KindView& mesh, const Place& place, const nav::BeliefFilter& belief = {});

} // namespace geometry::globe
