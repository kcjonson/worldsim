#include "world/planet/PlanetLocator.h"

#include <utility>

namespace world {

	PlanetLocator::PlanetLocator(worldgen::SheetMapping sheetMapping)
		: mapping(std::move(sheetMapping)) {}

	worldgen::LatLon PlanetLocator::latLonAt(WorldPoint point) const {
		// The short way round from the sheet's zero; the mapping takes longitude past the seam back into range.
		const glm::dvec2 fromZero = offsetExact(WorldPoint{}, point);
		return mapping.toLatLon(fromZero.x, fromZero.y);
	}

} // namespace world
