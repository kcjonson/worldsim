#pragma once

// Where a world point is on the planet. It reads the landing's own projection, the one chunk generation samples
// the planet through (worldgen::SphericalProjection), which distorts with distance from the landing site and is
// good only near it; the main sheet's mapping replaces it (docs/technical/world-coordinates.md 2.1 and 13, step 17).

#include "world/coordinates/WorldPoint.h"

#include <worldgen/data/LatLon.h>
#include <worldgen/sampling/SphericalProjection.h>

namespace world {

	class PlanetLocator {
	  public:
		PlanetLocator(double planetRadiusMeters, worldgen::LatLon landingOrigin);

		[[nodiscard]] worldgen::LatLon latLonAt(WorldPoint point) const;

	  private:
		worldgen::SphericalProjection projection;
	};

} // namespace world
