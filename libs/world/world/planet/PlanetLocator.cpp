#include "world/planet/PlanetLocator.h"

namespace world {

	PlanetLocator::PlanetLocator(double planetRadiusMeters, worldgen::LatLon landingOrigin)
		: projection(planetRadiusMeters, landingOrigin.latDeg, landingOrigin.lonDeg) {}

	worldgen::LatLon PlanetLocator::latLonAt(WorldPosition position) const {
		return projection.worldToLatLon(static_cast<double>(position.x), static_cast<double>(position.y));
	}

} // namespace world
