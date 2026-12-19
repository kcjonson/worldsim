#include "world/planet/PlanetLocator.h"

namespace world {

	PlanetLocator::PlanetLocator(double planetRadiusMeters, worldgen::LatLon landingOrigin)
		: projection(planetRadiusMeters, landingOrigin.latDeg, landingOrigin.lonDeg) {}

	worldgen::LatLon PlanetLocator::latLonAt(WorldPoint point) const {
		// The projection is laid from the landing, which is the landing-laid sheet's zero.
		const glm::dvec2 fromLanding = offsetExact(WorldPoint{}, point);
		return projection.worldToLatLon(fromLanding.x, fromLanding.y);
	}

} // namespace world
