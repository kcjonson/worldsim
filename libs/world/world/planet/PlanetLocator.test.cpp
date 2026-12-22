#include "world/planet/PlanetLocator.h"

#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <worldgen/sampling/SheetMapping.h>

#include <gtest/gtest.h>

#include <cmath>
#include <optional>

namespace world {
	namespace {

		constexpr double kEarthRadiusMeters = 6.371e6;

		// The main sheet's zero is latitude 0, longitude 0, +x is east and +y south, as the chunks sample the planet.
		TEST(PlanetLocatorTest, TheSheetsZeroIsTheEquatorAtTheSeamAndYIsSouth) {
			const WorldGrid::Scope grid{test::earthSheet()};
			const PlanetLocator	   locator(WorldGrid::active().sheetMapping(kEarthRadiusMeters));
			const worldgen::LatLon origin = locator.latLonAt(WorldPoint{});
			EXPECT_DOUBLE_EQ(origin.latDeg, 0.0);
			EXPECT_DOUBLE_EQ(origin.lonDeg, 0.0);

			const worldgen::LatLon northEast = locator.latLonAt(WorldPoint{} + glm::dvec2(1000.0, -1000.0));
			EXPECT_GT(northEast.latDeg, 0.0);
			EXPECT_GT(northEast.lonDeg, 0.0);
		}

		// Read from the point's nanometres, not a float: 10,000 km out a float is a metre coarse, and this place sits
		// 0.3 m and 0.7 m past whole metres.
		TEST(PlanetLocatorTest, FarOutThePlaceIsExact) {
			const WorldGrid::Scope		 grid{test::earthSheet()};
			const worldgen::SheetMapping mapping = WorldGrid::active().sheetMapping(kEarthRadiusMeters);
			const PlanetLocator			 locator(mapping);
			const glm::dvec2			 far(1.0e7 + 0.3, -3.0e6 - 0.7);
			const worldgen::LatLon		 expected = mapping.toLatLon(far.x, far.y);
			const worldgen::LatLon				place = locator.latLonAt(WorldPoint{} + far);
			EXPECT_NEAR(place.latDeg, expected.latDeg, 1e-9);
			EXPECT_NEAR(place.lonDeg, expected.lonDeg, 1e-9);
		}

		// On the main sheet a point is where the sheet's own mapping puts it, east of the seam and west of it alike.
		TEST(PlanetLocatorTest, OnTheMainSheetThePlaceIsTheSheetsOwn) {
			const std::optional<WorldGrid> planet = WorldGrid::planet(kEarthRadiusMeters);
			ASSERT_TRUE(planet.has_value());
			const WorldGrid::Scope		 grid{*planet};
			const worldgen::SheetMapping mapping = planet->sheetMapping(kEarthRadiusMeters);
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

		// Every latitude and longitude has one native point, and a place near a line reads the same from either sheet.
		TEST(PlanetLocatorTest, EveryPlaceOnThePlanetHasItsPoint) {
			const WorldGrid::Scope grid{test::earthSheet()};
			const WorldGrid&	   sheets = WorldGrid::active();
			const PlanetLocator	   locator(sheets.sheetMapping(kEarthRadiusMeters));
			for (const double latitude : {-90.0, -75.0, -60.001, -59.999, 0.0, 59.999, 60.001, 75.0, 89.9999, 90.0}) {
				for (const double longitude : {-120.0, 0.0, 37.0, 90.0, 180.0}) {
					const WorldPoint point = pointAt(sheets, kEarthRadiusMeters, {.latDeg = latitude, .lonDeg = longitude});
					EXPECT_EQ(point.sheet(), latitude > 60.0 ? Sheet::North : latitude < -60.0 ? Sheet::South : Sheet::Main);
					EXPECT_TRUE(sheets.isNative(point));
					const worldgen::LatLon back = locator.latLonAt(point);
					EXPECT_NEAR(back.latDeg, latitude, 5e-8) << longitude;
					if (std::abs(latitude) < 90.0) {
						EXPECT_NEAR(std::remainder(back.lonDeg - longitude, 360.0), 0.0, 1e-7) << latitude;
					}
					if (std::abs(std::abs(latitude) - 60.0) < 0.01) {
						const worldgen::LatLon across = locator.latLonAt(sheets.across(point).point);
						EXPECT_NEAR(across.latDeg, back.latDeg, 5e-8) << longitude;
						EXPECT_NEAR(std::remainder(across.lonDeg - back.lonDeg, 360.0), 0.0, 1e-7) << latitude;
					}
				}
			}
		}

	} // namespace
} // namespace world
