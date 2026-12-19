#include "world/planet/PlanetLocator.h"

#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"

#include <worldgen/sampling/SheetMapping.h>
#include <worldgen/sampling/SphericalProjection.h>

#include <gtest/gtest.h>

#include <optional>

namespace world {
	namespace {

		constexpr double kEarthRadiusMeters = 6.371e6;

		// The landing origin is the 2D world's origin, +x is east and +y north, as the chunks sample the planet.
		TEST(PlanetLocatorTest, TheOriginIsTheLandingSiteAndYIsNorth) {
			const WorldGrid::Scope grid{WorldGrid::landingLaid()};
			const PlanetLocator	   locator(worldgen::SheetMapping::landingLaid(kEarthRadiusMeters, 40.0, -73.0));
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
			const WorldGrid::Scope				grid{WorldGrid::landingLaid()};
			const PlanetLocator					locator(worldgen::SheetMapping::landingLaid(kEarthRadiusMeters, 40.0, -73.0));
			const worldgen::SphericalProjection projection(kEarthRadiusMeters, 40.0, -73.0);
			const glm::dvec2					far(1.0e7 + 0.3, -3.0e6 - 0.7);
			const worldgen::LatLon				expected = projection.worldToLatLon(far.x, far.y);
			const worldgen::LatLon				place = locator.latLonAt(WorldPoint{} + far);
			EXPECT_NEAR(place.latDeg, expected.latDeg, 1e-9);
			EXPECT_NEAR(place.lonDeg, expected.lonDeg, 1e-9);
		}

		// On the main sheet a point is where the sheet's own mapping puts it, east of the seam and west of it alike.
		TEST(PlanetLocatorTest, OnTheMainSheetThePlaceIsTheSheetsOwn) {
			const std::optional<WorldGrid> planet = WorldGrid::planet(kEarthRadiusMeters);
			ASSERT_TRUE(planet.has_value());
			const WorldGrid::Scope		 grid{*planet};
			const worldgen::SheetMapping mapping = planet->sheetMapping(kEarthRadiusMeters, 0.0, 0.0);
			const PlanetLocator			 locator(mapping);
			for (const worldgen::LatLon picked : {worldgen::LatLon{.latDeg = 40.0, .lonDeg = 107.0},
												  worldgen::LatLon{.latDeg = -52.5, .lonDeg = -73.0},
												  worldgen::LatLon{.latDeg = 0.5, .lonDeg = -0.001}}) {
				const worldgen::WorldPos2d onSheet = mapping.toSheet(picked);
				const worldgen::LatLon	   expected = mapping.toLatLon(onSheet.x, onSheet.y);
				const worldgen::LatLon	   place = locator.latLonAt(WorldPoint{} + glm::dvec2(onSheet.x, onSheet.y));
				EXPECT_NEAR(place.latDeg, expected.latDeg, 1e-9) << picked.lonDeg;
				EXPECT_NEAR(place.lonDeg, expected.lonDeg, 1e-9) << picked.lonDeg;
				EXPECT_NEAR(place.lonDeg, picked.lonDeg, 5e-8) << "the round trip, " << picked.lonDeg;
			}
		}

	} // namespace
} // namespace world
