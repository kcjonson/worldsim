#pragma once

// Where a 2D world position is on the planet. It reads the landing's own projection, the one chunk generation
// samples the planet through (worldgen::SphericalProjection), which distorts with distance from the landing site
// and is good only near it. WOR-1308 (accurate latitude and longitude anywhere a colonist can walk) and WOR-1327
// (world coordinates: play anywhere on the planet with no loss of precision) replace these internals with
// positions that stay true however far a colonist goes; WOR-1327 also replaces the float WorldPosition it takes.

#include "world/chunk/ChunkCoordinate.h"

#include <worldgen/data/LatLon.h>
#include <worldgen/sampling/SphericalProjection.h>

namespace world {

	class PlanetLocator {
	  public:
		PlanetLocator(double planetRadiusMeters, worldgen::LatLon landingOrigin);

		[[nodiscard]] worldgen::LatLon latLonAt(WorldPosition position) const;

	  private:
		worldgen::SphericalProjection projection;
	};

} // namespace world
