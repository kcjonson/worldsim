#include "world/planet/PlanetLocator.h"

#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"

#include <gtest/gtest.h>

namespace world {
	namespace {

		constexpr double kEarthRadiusMeters = 6.371e6;

		// The landing origin is the 2D world's origin, +x is east and +y north, as the chunks sample the planet.
		TEST(PlanetLocatorTest, TheOriginIsTheLandingSiteAndYIsNorth) {
			const WorldGrid::Scope grid{WorldGrid::landingLaid()};
			const PlanetLocator	   locator(kEarthRadiusMeters, {.latDeg = 40.0, .lonDeg = -73.0});
			const worldgen::LatLon origin = locator.latLonAt(WorldPoint{});
			EXPECT_DOUBLE_EQ(origin.latDeg, 40.0);
			EXPECT_DOUBLE_EQ(origin.lonDeg, -73.0);

			const worldgen::LatLon northEast = locator.latLonAt(WorldPoint{} + glm::dvec2(1000.0, 1000.0));
			EXPECT_GT(northEast.latDeg, 40.0);
			EXPECT_GT(northEast.lonDeg, -73.0);
		}

	} // namespace
} // namespace world
