#pragma once

#include "../predicates/Predicates.h"
#include "Place.h"

#include <compare>
#include <optional>

// Exact questions about places (docs/technical/world-coordinates.md section 3.1). Lines are the shortest on the ground.
// Every answer is the one whole numbers give with nothing rounded, for any places on the planet, near or far. Doubles
// answer first where they can't be wrong.

namespace geometry::globe {

	enum class Side {
		Left,
		On,
		Right,
	};

	// Which side of the line from `from` to `to`, walked that way and seen from above, `place` is on. In a Frame, where y
	// runs south, Left is orientation()'s Clockwise. When `from` and `to` are equal, or opposite each other on the planet,
	// there is no one line and every place is On.
	Side sideOf(const Place& from, const Place& to, const Place& place);

	// Where `place` falls against the circle through three places that run counter-clockwise seen from above (the third
	// is Left of the line from the first to the second).
	//
	// A place that rounding left off the globe is judged by its size, which is rounded too, so a hair from the circle
	// the answer may not be the true one. It is the same one whichever three of the four are the circle, and it never
	// leaves a place out of a mesh, which are what building one needs. Only four exactly OnCircle leave
	// a mesh's diagonal to the order its places were added in.
	InCircle inCircle(const Place& first, const Place& second, const Place& third, const Place& place);

	// 2^40 times how far a place is from the planet's centre in its own numbers, rounded down.
	Int128 size(const Place& place);

	// inCircle for places whose sizes are known. Working them out costs more than the rest of the test.
	struct SizedPlace {
		const Place&  place;
		const Int128& size;
	};
	InCircle inCircle(const SizedPlace& first, const SizedPlace& second, const SizedPlace& third, const SizedPlace& place);

	// The shortest line on the ground between two places, which are not opposite each other on the planet.
	struct Segment {
		Place start;
		Place end;
	};

	struct PlaceIntersection {
		SegmentRelation relation = SegmentRelation::Disjoint;

		// ProperCrossing: the place where the exact crossing meets the ground, the same whichever segment comes first and
		// whichever way each runs. EndpointTouch: the end that touches.
		std::optional<Place> point = std::nullopt;

		// CollinearOverlap: the shared part, its lesser end first.
		std::optional<Segment> overlap = std::nullopt;
	};

	PlaceIntersection intersectSegments(const Planet& planet, const Segment& first, const Segment& second);

	// Which of two segments that meet `edge` does so nearer its start. Neither runs along it.
	std::strong_ordering compareAlongEdge(const Segment& edge, const Segment& first, const Segment& second);

} // namespace geometry::globe
