#pragma once

#include "../nav/PathQuery.h"
#include "PatchableMesh.h"
#include "Place.h"

#include <cstdint>
#include <span>
#include <vector>

// nav/PathQuery.h's searches on the round planet: the same search, belief, limits, and answers, with places for points.
//
// Lengths, costs, and radii are millimetres along the ground: a path runs from bend to bend by the shortest line, and its
// cost is the true length of those. Which way a path turns at a corner is worked out in doubles, good to a hundred-thousandth
// of a millimetre wherever it is, so nothing is special about a pole or a cube's edge. A leg must be shorter than half the way
// round the planet, past which there is no telling left from right.
//
// Which triangle a place is in is exact. But a place on the edge of an obstacle, or of the mesh, is rounded, and so is the
// edge, and it may come out a millimetre or two on the wrong side. An end that near to open ground stands on it.

namespace geometry::nav {

	extern template class PathSearch<globe::NavView>;

} // namespace geometry::nav

namespace geometry::globe {

	using PathResult = nav::PathResultOn<Place>;
	using SearchArgs = nav::SearchArgsOn<Place>;
	using SearchState = nav::PathSearch<NavView>;

	PathResult pathThrough(
		const NavView&			 mesh,
		const Place&			 start,
		const Place&			 goal,
		std::int64_t			 agentRadiusMillimeters,
		const nav::BeliefFilter& belief = {},
		const nav::PathLimits&	 limits = {}
	);

	std::int32_t standingTriangle(const NavView& mesh, const Place& place, const nav::BeliefFilter& belief = {});

	// Whether a path comes this near an outline anywhere, or runs inside it: whether ground closed there is in its way.
	bool passesWithin(const Planet& planet, std::span<const Place> path, const std::vector<Place>& outline, double meters);

} // namespace geometry::globe
