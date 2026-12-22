#pragma once

// Where a world point is on the planet: its sheet metres from the sheet's zero, read through the sheet's mapping
// (docs/technical/world-coordinates.md 2.1).

#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"

#include <worldgen/data/LatLon.h>
#include <worldgen/sampling/SheetMapping.h>

namespace world {

	class PlanetLocator {
	  public:
		// Of the main sheet, whose caps the mapping knows.
		explicit PlanetLocator(worldgen::SheetMapping mainSheet);

		[[nodiscard]] worldgen::LatLon latLonAt(WorldPoint point) const;

	  private:
		worldgen::SheetMapping main;
		worldgen::SheetMapping northCap;
		worldgen::SheetMapping southCap;
	};

	// The native point at a place on the planet, on `grid`: the place's sheet metres split into the whole chunk
	// and the metres in it, so the point keeps a double's precision in the chunk wherever on the planet it is.
	[[nodiscard]] WorldPoint pointAt(const WorldGrid& grid, double planetRadiusMeters, worldgen::LatLon place);

} // namespace world
