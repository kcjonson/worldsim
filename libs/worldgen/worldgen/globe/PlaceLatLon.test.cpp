#include "PlaceLatLon.h"

#include <globe/PlaceSamples.test.h>

#include <gtest/gtest.h>

#include <cmath>

using geometry::globe::groundDistanceMeters;
using geometry::globe::Place;
using geometry::globe::placeAtLatitudeLongitude;
using geometry::globe::Planet;
using worldgen::globe::latLonOf;

TEST(PlaceLatLon, GoesThereAndBack) {
	const Planet earth(geometry::globe::testing::kEarthRadiusMillimeters);
	for (const double latitude : {-90.0, -89.99999, -89.54, -60.0, -45.0, -0.00001, 0.0, 10.0, 44.99999, 60.0, 89.99999, 90.0}) {
		for (const double longitude : {-179.99999, -135.0, -90.0, -0.00001, 0.0, 33.3, 45.0, 90.0, 135.0, 180.0}) {
			const Place			   place = placeAtLatitudeLongitude(earth, latitude, longitude);
			const worldgen::LatLon found = latLonOf(place);
			EXPECT_NEAR(found.latDeg, latitude, 1.0e-7) << longitude;
			EXPECT_LT(groundDistanceMeters(earth, placeAtLatitudeLongitude(earth, found.latDeg, found.lonDeg), place), 0.01)
				<< latitude << ", " << longitude;
			if (std::abs(latitude) < 90.0) {
				EXPECT_LT(std::abs(std::remainder(found.lonDeg - longitude, 360.0)) * std::cos(latitude * 0.017453292519943295), 1.0e-7)
					<< latitude;
			}
		}
	}
	EXPECT_EQ(latLonOf(placeAtLatitudeLongitude(earth, 90.0, 0.0)).lonDeg, 0.0);
}
