// SheetMapping: the landing-laid form is the landing projection to the bit, and the main sheet is
// section 2.1's cylinder (docs/technical/world-coordinates.md), checked at Earth radius.

#include "worldgen/sampling/SheetMapping.h"

#include "worldgen/data/PhysicalConstants.h"
#include "worldgen/sampling/SphericalProjection.h"

#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>

namespace worldgen {

	namespace {

		constexpr double kEarthWidth = 55296.0 * 512.0;
		constexpr int	 kEarthRowsEachWay = 11590;

		std::uint64_t bitsOf(double value) {
			return std::bit_cast<std::uint64_t>(value);
		}

	} // namespace

	TEST(SheetMapping, LandingLaidIsTheLandingProjection) {
		const SphericalProjection projection(kEarthRadiusMeters, 28.8, 24.5);
		const SheetMapping		  mapping = SheetMapping::landingLaid(kEarthRadiusMeters, 28.8, 24.5);
		EXPECT_FALSE(mapping.wraps());
		for (const double x : {-1.5e6, -512.25, 0.0, 731.5, 2.0e7}) {
			for (const double y : {-3.0e5, 0.0, 1024.75, 4.0e6}) {
				const LatLon expected = projection.worldToLatLon(x, y);
				const LatLon actual = mapping.toLatLon(x, y);
				EXPECT_EQ(bitsOf(actual.latDeg), bitsOf(expected.latDeg));
				EXPECT_EQ(bitsOf(actual.lonDeg), bitsOf(expected.lonDeg));
				const Vec3d expectedUnit = projection.worldToUnitVector(x, y);
				const Vec3d actualUnit = mapping.toUnitVector(x, y);
				EXPECT_EQ(bitsOf(actualUnit.x), bitsOf(expectedUnit.x));
				EXPECT_EQ(bitsOf(actualUnit.z), bitsOf(expectedUnit.z));
				const WorldPos2d expectedBack = projection.latLonToWorld(expected);
				const WorldPos2d actualBack = mapping.toSheet(expected);
				EXPECT_EQ(bitsOf(actualBack.x), bitsOf(expectedBack.x));
				EXPECT_EQ(bitsOf(actualBack.y), bitsOf(expectedBack.y));
				EXPECT_EQ(mapping.localScale(y), 1.0);
				EXPECT_EQ(mapping.wrapEast(x), x);
			}
		}
	}

	TEST(SheetMapping, NaturalLogMatchesKnownValues) {
		EXPECT_EQ(naturalLog(1.0), 0.0);
		EXPECT_NEAR(naturalLog(2.0), 0.69314718055994530942, 1e-16);
		EXPECT_NEAR(naturalLog(10.0), 2.30258509299404568402, 5e-16);
		EXPECT_NEAR(naturalLog(0.3), -1.20397280432593599263, 4e-16);
		EXPECT_NEAR(naturalLog(1e300) / 690.77552789821370520540, 1.0, 1e-15);
	}

	TEST(SheetMapping, MainSheetWrapsAndRoundTrips) {
		const SheetMapping mapping = SheetMapping::mainSheet(kEarthRadiusMeters, kEarthWidth);
		EXPECT_TRUE(mapping.wraps());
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

	TEST(SheetMapping, MainSheetScaleAndJoinLine) {
		const SheetMapping mapping = SheetMapping::mainSheet(kEarthRadiusMeters, kEarthWidth);
		// Life size near 45 degrees, 0.71 at the equator, 1.41 at the join line (section 2.2).
		EXPECT_NEAR(mapping.localScale(mapping.toSheet({44.99, 0.0}).y), 1.0, 1e-4);
		EXPECT_NEAR(mapping.localScale(0.0), 0.7071, 1e-3);
		const double joinLine = mapping.toSheet({60.0, 0.0}).y;
		EXPECT_NEAR(mapping.localScale(joinLine), 1.4142, 1e-3);
		// The rows end at the join line: M = floor(R s j / 512 m).
		EXPECT_EQ(static_cast<int>(std::floor(joinLine / 512.0)), kEarthRowsEachWay);
		EXPECT_EQ(mapping.rowsEachWay(), kEarthRowsEachWay);
		EXPECT_NEAR(mapping.toSheet({-60.0, 0.0}).y, -joinLine, 1e-6);
	}

	TEST(SheetMapping, WrapEastTakesTheNearWay) {
		const SheetMapping mapping = SheetMapping::mainSheet(kEarthRadiusMeters, kEarthWidth);
		EXPECT_EQ(mapping.wrapEast(100.0), 100.0);
		EXPECT_EQ(mapping.wrapEast(kEarthWidth - 100.0), -100.0);
		EXPECT_EQ(mapping.wrapEast(-kEarthWidth + 100.0), 100.0);
		EXPECT_EQ(mapping.wrapEast(kEarthWidth * 2.0 + 7.0), 7.0);
	}

} // namespace worldgen
