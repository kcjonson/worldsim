#pragma once

#include "../triangulation/ConstrainedDelaunay.h"
#include "Place.h"

#include <array>
#include <cstdint>
#include <vector>

// The triangulation of triangulation/ConstrainedDelaunay.h for places, with the shortest lines on the ground as its
// edges. Counter-clockwise is as seen from above.
//
// Every edge that isn't a constraint passes PlacePredicates' circle test, and only four places exactly on one circle
// leave a diagonal to the order the places came in. So two triangulations of the same places and constraints agree on
// every other edge.

namespace geometry::globe {

	using PlaceTriangulation = Triangulation<Place>;

	// The places are distinct and the constraints meet only at their ends, as cutLines leaves them. A frame round the
	// places, three times as wide as they are, has to fit on the ground a Frame can see: all of them must lie less than an
	// eighth of the way round the planet from the first, or this throws std::invalid_argument.
	void buildConstrainedDelaunay(
		const Planet&									 planet,
		const std::vector<Place>&						 places,
		const std::vector<std::array<std::uint32_t, 2>>& constraints,
		CdtWorkspace&									 workspace,
		PlaceTriangulation&								 out
	);

} // namespace geometry::globe
