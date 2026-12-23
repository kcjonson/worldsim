#pragma once

#include "../predicates/Predicates.h"
#include "Place.h"

#include <compare>

// Exact questions about places (docs/technical/world-coordinates.md section 3.1). Lines are the shortest on the ground.
// Every answer is worked out in whole numbers with nothing rounded, for any places on the planet, near or far.

namespace geometry::globe {

	enum class Side {
		Left,
		On,
		Right,
	};

	// Which side of the line from `from` to `to`, walked that way and seen from above, `place` is on. In a Frame, where y
	// runs south, Left is orientation()'s Clockwise.
	Side sideOf(const Place& from, const Place& to, const Place& place);

	// Where `place` falls against the circle through three places that run counter-clockwise seen from above (the third
	// is Left of the line from the first to the second).
	InCircle inCircle(const Planet& planet, const Place& first, const Place& second, const Place& third, const Place& place);

	// The shortest line on the ground between two places, which are not opposite each other on the planet.
	struct Segment {
		Place start;
		Place end;
	};

	struct PlaceIntersection {
		SegmentRelation relation = SegmentRelation::Disjoint;

		// ProperCrossing: the place where the exact crossing meets the ground, the same whichever segment comes first and
		// whichever way each runs. EndpointTouch: the end that touches.
		Place point{};

		// CollinearOverlap: the ends of the shared part, in order.
		Place overlapStart{};
		Place overlapEnd{};
	};

	PlaceIntersection intersectSegments(const Planet& planet, const Segment& first, const Segment& second);

	// Which of two segments that meet `edge` does so nearer its start. Neither runs along it.
	std::strong_ordering compareAlongEdge(const Segment& edge, const Segment& first, const Segment& second);

} // namespace geometry::globe
