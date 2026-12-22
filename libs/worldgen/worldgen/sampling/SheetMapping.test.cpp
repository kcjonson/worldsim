// SheetMapping: the main sheet is section 2.1's cylinder (docs/technical/world-coordinates.md), checked at Earth radius.

#include "worldgen/sampling/SheetMapping.h"

#include "worldgen/data/PhysicalConstants.h"

#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <utility>

namespace worldgen {

	namespace {

		constexpr double kEarthWidth = 55296.0 * 512.0;
		constexpr int	 kEarthRowsEachWay = 11590;

		std::uint64_t bitsOf(double value) {
			return std::bit_cast<std::uint64_t>(value);
		}

	} // namespace

	TEST(SheetMapping, NaturalLogMatchesKnownValues) {
		EXPECT_EQ(naturalLog(1.0), 0.0);
		EXPECT_NEAR(naturalLog(2.0), 0.69314718055994530942, 1e-16);
		EXPECT_NEAR(naturalLog(10.0), 2.30258509299404568402, 5e-16);
		EXPECT_NEAR(naturalLog(0.3), -1.20397280432593599263, 4e-16);
		EXPECT_NEAR(naturalLog(1e300) / 690.77552789821370520540, 1.0, 1e-15);
	}

	TEST(SheetMapping, MainSheetWrapsAndRoundTrips) {
		const SheetMapping mapping = SheetMapping::mainSheet(kEarthRadiusMeters, kEarthWidth);
		EXPECT_EQ(mapping.toLatLon(0.0, 0.0).latDeg, 0.0);
		EXPECT_EQ(mapping.toLatLon(0.0, 0.0).lonDeg, 0.0);
		EXPECT_NEAR(mapping.toLatLon(kEarthWidth / 4.0, 0.0).lonDeg, 90.0, 1e-12);
		EXPECT_NEAR(mapping.toLatLon(kEarthWidth * 0.75, 0.0).lonDeg, -90.0, 1e-12);
		// The deterministic trig holds a round trip to about 5e-8 degrees, a few millimetres at Earth radius.
		constexpr double kDegrees = 5e-8;
		for (const double lat : {-59.9, -30.0, 0.0, 15.0, 44.99, 59.9}) {
			for (const double lon : {-179.75, -90.0, 0.0, 33.3, 179.5}) {
				const WorldPos2d sheet = mapping.toSheet({lat, lon});
				EXPECT_GE(sheet.x, 0.0);
				EXPECT_LT(sheet.x, kEarthWidth);
				const LatLon back = mapping.toLatLon(sheet.x, sheet.y);
				EXPECT_NEAR(back.latDeg, lat, kDegrees);
				EXPECT_NEAR(back.lonDeg, lon, kDegrees);
				const LatLon lapped = mapping.toLatLon(sheet.x + kEarthWidth, sheet.y);
				EXPECT_NEAR(lapped.lonDeg, lon, kDegrees);
				EXPECT_EQ(lapped.latDeg, back.latDeg);
			}
		}
	}

	// Screen up is -y and screen right +x, everywhere on the sheet.
	TEST(SheetMapping, UpTheScreenIsNorthAndRightIsEast) {
		const SheetMapping mapping = SheetMapping::mainSheet(kEarthRadiusMeters, kEarthWidth);
		constexpr double   kStep = 100.0;
		for (const double lat : {-59.0, -30.0, 0.0, 30.0, 59.0}) {
			for (const double lon : {-120.0, 0.0, 75.0}) {
				const WorldPos2d here = mapping.toSheet({lat, lon});
				const LatLon	 up = mapping.toLatLon(here.x, here.y - kStep);
				const LatLon	 right = mapping.toLatLon(here.x + kStep, here.y);
				EXPECT_GT(up.latDeg, lat) << lat << ", " << lon;
				EXPECT_NEAR(up.lonDeg, lon, 5e-8);
				EXPECT_GT(right.lonDeg, lon) << lat << ", " << lon;
				EXPECT_NEAR(right.latDeg, lat, 5e-8);
			}
		}
		// Row -M is the northernmost: it runs up to the northern join line.
		EXPECT_NEAR(mapping.toLatLon(0.0, -kEarthRowsEachWay * 512.0).latDeg, 60.0, 5e-3);
		EXPECT_NEAR(mapping.toLatLon(0.0, kEarthRowsEachWay * 512.0).latDeg, -60.0, 5e-3);
	}

	TEST(SheetMapping, MainSheetScaleAndJoinLine) {
		const SheetMapping mapping = SheetMapping::mainSheet(kEarthRadiusMeters, kEarthWidth);
		// Life size near 45 degrees, 0.71 at the equator, 1.41 at the join line (section 2.2).
		EXPECT_NEAR(mapping.localScale(0.0, mapping.toSheet({44.99, 0.0}).y), 1.0, 1e-4);
		EXPECT_NEAR(mapping.localScale(0.0, 0.0), 0.7071, 1e-3);
		const double joinLine = mapping.toSheet({-60.0, 0.0}).y;
		EXPECT_NEAR(mapping.localScale(0.0, joinLine), 1.4142, 1e-3);
		// The rows end at the join line: M = floor(R s j / 512 m).
		EXPECT_EQ(static_cast<int>(std::floor(joinLine / 512.0)), kEarthRowsEachWay);
		EXPECT_EQ(mapping.rowsEachWay(), kEarthRowsEachWay);
		EXPECT_NEAR(mapping.toSheet({60.0, 0.0}).y, -joinLine, 1e-6);
	}

	// A cap carries the main sheet on: one place, one latitude and longitude, and one scale at the line, then section 2.2's
	// table to the pole.
	TEST(SheetMapping, ACapCarriesTheMainSheetOn) {
		const SheetMapping mapping = SheetMapping::mainSheet(kEarthRadiusMeters, kEarthWidth);
		const double	   lineY = kEarthRowsEachWay * 512.0;
		const double	   capRadius = kEarthWidth / (2.0 * 3.14159265358979323846);
		constexpr double   kDegrees = 5e-8;
		for (const double way : {1.0, -1.0}) {
			const SheetMapping cap = way > 0.0 ? mapping.northCap() : mapping.southCap();
			// Longitude 0 is toward +y on the north cap and -y on the south, and east of it is +x on both.
			const double lineLat = mapping.toLatLon(0.0, -way * lineY).latDeg;
			EXPECT_NEAR(cap.toLatLon(0.0, way * capRadius).latDeg, lineLat, kDegrees);
			EXPECT_NEAR(cap.toLatLon(0.0, way * capRadius).lonDeg, 0.0, kDegrees);
			EXPECT_NEAR(cap.toLatLon(capRadius, 0.0).lonDeg, 90.0, kDegrees);
			EXPECT_NEAR(cap.toLatLon(capRadius, 0.0).latDeg, lineLat, kDegrees);
			EXPECT_NEAR(cap.localScale(capRadius, 0.0), mapping.localScale(0.0, lineY), 1e-8);
			EXPECT_EQ(cap.toLatLon(0.0, 0.0).latDeg, way * 90.0);
			EXPECT_EQ(cap.wrapEast(kEarthWidth), kEarthWidth);
			for (const double lat : {60.5, 75.0, 89.999}) {
				for (const double lon : {-179.75, -90.0, 0.0, 37.0, 180.0}) {
					const WorldPos2d at = cap.toSheet({way * lat, lon});
					const LatLon	 back = cap.toLatLon(at.x, at.y);
					EXPECT_NEAR(back.latDeg, way * lat, kDegrees);
					// A degree of longitude is short near the pole.
					EXPECT_NEAR(std::remainder(back.lonDeg - lon, 360.0), 0.0, kDegrees);
				}
			}
			for (const auto& [lat, scale] : {std::pair{70.0, 1.36}, {80.0, 1.33}, {90.0, 1.32}}) {
				const WorldPos2d at = cap.toSheet({way * lat, 37.0});
				EXPECT_NEAR(cap.localScale(at.x, at.y), scale, 0.005);
				EXPECT_NEAR(
					mapping.localScaleAtSine(way * std::sin(lat * 3.14159265358979323846 / 180.0)), cap.localScale(at.x, at.y), 1e-8
				);
			}
		}
		EXPECT_NEAR(mapping.localScaleAtSine(0.5), mapping.localScale(0.0, mapping.toSheet({30.0, 0.0}).y), 1e-8);
	}

	TEST(SheetMapping, WrapEastTakesTheNearWay) {
		const SheetMapping mapping = SheetMapping::mainSheet(kEarthRadiusMeters, kEarthWidth);
		EXPECT_EQ(mapping.wrapEast(100.0), 100.0);
		EXPECT_EQ(mapping.wrapEast(kEarthWidth - 100.0), -100.0);
		EXPECT_EQ(mapping.wrapEast(-kEarthWidth + 100.0), 100.0);
		EXPECT_EQ(mapping.wrapEast(kEarthWidth * 2.0 + 7.0), 7.0);
	}

} // namespace worldgen
