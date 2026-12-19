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

		// Read from the point's nanometres, not a float: 10,000 km out a float is a metre coarse, and this place sits
		// 0.3 m and 0.7 m past whole metres.
		TEST(PlanetLocatorTest, FarOutThePlaceIsExact) {
			const WorldGrid::Scope				 grid{WorldGrid::landingLaid()};
			const PlanetLocator				 locator(kEarthRadiusMeters, {.latDeg = 40.0, .lonDeg = -73.0});
			const worldgen::SphericalProjection projection(kEarthRadiusMeters, 40.0, -73.0);
			const glm::dvec2					 far(1.0e7 + 0.3, -3.0e6 - 0.7);
			const worldgen::LatLon				 expected = projection.worldToLatLon(far.x, far.y);
			const worldgen::LatLon				 place = locator.latLonAt(WorldPoint{} + far);
			EXPECT_NEAR(place.latDeg, expected.latDeg, 1e-9);
			EXPECT_NEAR(place.lonDeg, expected.lonDeg, 1e-9);
		}

	} // namespace
} // namespace world
