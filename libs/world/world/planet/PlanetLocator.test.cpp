#include "world/planet/PlanetLocator.h"

#include <gtest/gtest.h>

namespace world {
	namespace {

		constexpr double kEarthRadiusMeters = 6.371e6;

		// The landing origin is the 2D world's origin, +x is east and +y north, as the chunks sample the planet.
		TEST(PlanetLocatorTest, TheOriginIsTheLandingSiteAndYIsNorth) {
			const PlanetLocator locator(kEarthRadiusMeters, {.latDeg = 40.0, .lonDeg = -73.0});
			const worldgen::LatLon origin = locator.latLonAt({0.0F, 0.0F});
			EXPECT_DOUBLE_EQ(origin.latDeg, 40.0);
			EXPECT_DOUBLE_EQ(origin.lonDeg, -73.0);

			const worldgen::LatLon northEast = locator.latLonAt({1000.0F, 1000.0F});
			EXPECT_GT(northEast.latDeg, 40.0);
			EXPECT_GT(northEast.lonDeg, -73.0);
		}

	} // namespace
} // namespace world
