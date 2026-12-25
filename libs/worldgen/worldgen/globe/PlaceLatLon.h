#pragma once

#include "worldgen/data/LatLon.h"

#include <globe/Place.h>

namespace worldgen::globe {

	// geometry::globe::placeAtLatitudeLongitude the other way. From -180 to 180 degrees east, and 0 at a pole.
	LatLon latLonOf(const geometry::globe::Place& place);

} // namespace worldgen::globe
