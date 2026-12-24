#include "PathQuery.h"

#include "ApexView.h"
#include "PathSurface.h"
#include "PlainVector.h"
#include "SnappedOutline.h"
#include "Spots.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace geometry::nav {

	template class PathSearch<globe::NavView>;

} // namespace geometry::nav

namespace geometry::globe {

	PathResult pathThrough(
		const NavView&			 mesh,
		const Place&			 start,
		const Place&			 goal,
		std::int64_t			 agentRadiusMillimeters,
		const nav::BeliefFilter& belief,
		const nav::PathLimits&	 limits
	) {
		return nav::search::pathOver(mesh.resolved(), start, goal, agentRadiusMillimeters, belief, limits);
	}

	std::int32_t standingTriangle(const NavView& mesh, const Place& place, const nav::BeliefFilter& belief) {
		return nav::search::standingOn(mesh.resolved(), place, belief);
	}

	bool passesWithin(const Planet& planet, std::span<const Place> path, const std::vector<Place>& outline, double meters) {
		if (path.empty() || outline.empty()) {
			return false;
		}
		const double reach = meters * static_cast<double>(kMillimetersPerMeter);
		// Most outlines are nowhere near, which a ball round one tells at once.
		const PlainVector3 middle = spotOf(planet, outline.front());
		double			   furthest = 0.0;
		for (const Place& corner : outline) {
			furthest = std::max(furthest, lengthOf(spotOf(planet, corner) - middle));
		}
		for (std::size_t at = 0; at < path.size(); ++at) {
			const SpotLine leg{spotOf(planet, path[at]), spotOf(planet, path[std::min(at + 1, path.size() - 1)])};
			const bool	   isPoint = leg.from == leg.to;
			if ((isPoint ? lengthOf(leg.from - middle) : leg.distanceTo(middle)) > furthest + reach) {
				continue;
			}
			for (std::size_t edge = 0; edge < outline.size(); ++edge) {
				const SpotLine side{spotOf(planet, outline[edge]), spotOf(planet, outline[(edge + 1) % outline.size()])};
				if (side.from == side.to) {
					continue;
				}
				if (isPoint ? side.distanceTo(leg.from) <= reach : side.isWithin(leg, reach)) {
					return true;
				}
			}
		}
		if (!SnappedOutline::canHold(outline)) {
			return false;
		}
		// It comes near no edge, so all of it is inside or none is.
		const SnappedOutline snapped(planet, outline);
		return snapped.middleOf(outline, path.front(), path.front(), path.front()).inside;
	}

} // namespace geometry::globe
