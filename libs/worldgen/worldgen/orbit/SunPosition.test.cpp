#include "worldgen/orbit/SunPosition.h"

#include "worldgen/orbit/OrbitGeometry.h"
#include "worldgen/orbit/OrbitTestPlanets.test.h"
#include "worldgen/orbit/Season.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

namespace worldgen {
namespace {

using namespace orbit_test;
using orbit_geometry::kPi;
using orbit_geometry::kTwoPi;

PlanetTime atSeasonAngle(const PlanetOrbit& orbit, double seasonAngleDegrees) {
    return {orbitFractionAtSeasonAngle(orbit, seasonAngleDegrees * kDegrees), 0.0};
}

// The longitude, in degrees, where the true sun is on the meridian.
double noonLongitudeDegrees(const PlanetOrbit& orbit, PlanetTime time) {
    return -sunAt(orbit, time, {0.0, 0.0}).hourAngleRadians / kDegrees;
}

TEST(SunPosition, EarthDeclinationAtTheNorthernSolstice) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0167);
    const SunState sun = sunAt(orbit, atSeasonAngle(orbit, 90.0), {0.0, 0.0});
    EXPECT_NEAR(sun.declinationRadians / kDegrees, 23.44, 1e-7);
}

TEST(SunPosition, EarthDayLength) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0);
    const PlanetTime solstice = atSeasonAngle(orbit, 90.0);
    const SunState sun = sunAt(orbit, solstice, {40.0, 0.0});
    const double latitude = 40.0 * kDegrees;
    const double geometric = orbit_geometry::sunriseHourAngle(
        std::sin(latitude), std::cos(latitude), std::sin(sun.declinationRadians), std::cos(sun.declinationRadians), 0.0);
    EXPECT_NEAR(geometric / kPi * 24.0, 14.84, 0.02);
    EXPECT_NEAR(sun.daylightFraction * 24.0, 14.90, 0.02);
}

TEST(SunPosition, EarthDailySunlight) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0);
    EXPECT_NEAR(sunAt(orbit, atSeasonAngle(orbit, 0.0), {0.0, 0.0}).dailyMeanInsolationWattsPerSquareMeter, 433.2, 0.1);
    EXPECT_NEAR(sunAt(orbit, atSeasonAngle(orbit, 90.0), {90.0, 0.0}).dailyMeanInsolationWattsPerSquareMeter, 541.4, 0.1);
}

TEST(SunPosition, AzimuthAndTheSunVector) {
    // Perihelion at season angle 0 on a circular orbit puts the sun exactly on the equator at time 0.
    const PlanetOrbit orbit = earthWithEarthDay(0.0);
    const PlanetTime time{0.0, 0.0};
    ASSERT_EQ(sunAt(orbit, time, {0.0, 0.0}).declinationRadians, 0.0);
    const double noon = noonLongitudeDegrees(orbit, time);

    const SunState equator = sunAt(orbit, time, {0.0, noon});
    EXPECT_NEAR(equator.sunUp, 1.0, 1e-12);
    EXPECT_NEAR(equator.sunEast, 0.0, 1e-12);
    EXPECT_NEAR(equator.sunNorth, 0.0, 1e-12);

    const SunState midLatitude = sunAt(orbit, time, {40.0, noon});
    EXPECT_NEAR(midLatitude.elevationRadians / kDegrees, 50.0, 1e-7);
    EXPECT_NEAR(midLatitude.azimuthRadians / kDegrees, 180.0, 1e-9);

    const SunState afternoon = sunAt(orbit, time, {40.0, noon + 90.0});
    EXPECT_NEAR(afternoon.hourAngleRadians / kDegrees, 90.0, 1e-9);
    EXPECT_NEAR(afternoon.elevationRadians / kDegrees, 0.0, 1e-7);
    EXPECT_NEAR(afternoon.azimuthRadians / kDegrees, 270.0, 1e-7);
}

TEST(SunPosition, VenusHasTheDeclinationsOfItsMirror) {
    const PlanetOrbit& venus = venusWithVenusDay();
    const PlanetOrbit mirror = withSpin(venus, venus.siderealRotationsPerOrbit, 2.64);
    for (int sample = 0; sample < 100; ++sample) {
        const PlanetTime time{sample / 100.0, 0.0};
        EXPECT_NEAR(sunAt(venus, time, {0.0, 0.0}).declinationRadians,
                    sunAt(mirror, time, {0.0, 0.0}).declinationRadians, 1e-12);
    }
}

TEST(SunPosition, NoTiltEccentric) {
    const PlanetOrbit orbit = earthWithEarthDay(0.1, 0.0);
    for (int sample = 0; sample < 100; ++sample) {
        EXPECT_EQ(sunAt(orbit, {sample / 100.0, 0.0}, {30.0, 0.0}).declinationRadians, 0.0);
    }
    EXPECT_NEAR(sunAt(orbit, {0.0, 0.0}, {0.0, 0.0}).dailyMeanInsolationWattsPerSquareMeter, 534.8, 0.1);
    EXPECT_NEAR(sunAt(orbit, {0.5, 0.0}, {0.0, 0.0}).dailyMeanInsolationWattsPerSquareMeter, 358.0, 0.1);
}

TEST(SunPosition, ResonantNoonLongitudeTurnsHalfwayEachYear) {
    const PlanetOrbit& orbit = mercuryWithResonantSpin();
    for (int year = 0; year < 4; ++year) {
        const double thisYear = noonLongitudeDegrees(orbit, {static_cast<double>(year), 0.0});
        const double nextYear = noonLongitudeDegrees(orbit, {static_cast<double>(year + 1), 0.0});
        EXPECT_NEAR(std::fabs(angleBetween(nextYear * kDegrees, thisYear * kDegrees)), kPi, 1e-9) << "year " << year;
    }
}

TEST(SunPosition, SynchronousHourAngleStaysPut) {
    const PlanetOrbit& orbit = synchronousOrbit(0.0);
    for (const double longitude : {0.0, 45.0, 170.0, -100.0}) {
        const double start = sunAt(orbit, {0.0, 0.0}, {10.0, longitude}).hourAngleRadians;
        for (int sample = 1; sample <= 50; ++sample) {
            const PlanetTime time{0.0, sample * 0.37 * orbit.orbitalPeriodSeconds};
            EXPECT_NEAR(angleBetween(sunAt(orbit, time, {10.0, longitude}).hourAngleRadians, start), 0.0, 1e-8);
        }
    }
}

TEST(SunPosition, SynchronousEccentricNoonLongitudeRocks) {
    const PlanetOrbit& orbit = synchronousOrbit(0.1);
    ASSERT_EQ(orbit.solarDaysPerOrbit, 0.0);
    double eastmost = 0.0;
    double westmost = 0.0;
    for (int sample = 0; sample < 3600; ++sample) {
        const double offset = angleBetween(noonLongitudeDegrees(orbit, {sample / 3600.0, 0.0}) * kDegrees,
                                           orbit.noonLongitudeAtPerihelionRadians);
        eastmost = std::max(eastmost, offset);
        westmost = std::min(westmost, offset);
    }
    EXPECT_NEAR(eastmost / kDegrees, 11.47, 0.01);
    EXPECT_NEAR(westmost / kDegrees, -11.47, 0.01);
}

TEST(SunPosition, SeasonAngleRoundTrip) {
    for (const double eccentricity : {0.0, 0.5, 0.95}) {
        const PlanetOrbit orbit = orbitFor(earthParams(eccentricity), {.seasonAngleAtPerihelionDegrees = 283.0});
        double largest = 0.0;
        for (int degree = 0; degree < 360; ++degree) {
            const double angle = degree * kDegrees;
            const SunState sun = sunAt(orbit, {orbitFractionAtSeasonAngle(orbit, angle), 0.0}, {0.0, 0.0});
            largest = std::max(largest, std::fabs(angleBetween(sun.seasonAngleRadians, angle)));
        }
        EXPECT_LE(largest, 5e-9) << "eccentricity " << eccentricity;
    }
}

// At the bar, the zonal daily mean stands for a place's own day to within 2.5% of the flux, however
// eccentric the orbit.
TEST(SunPosition, DailyMeanAgainstTheIntegral) {
    constexpr int kSteps = 2000;
    for (const double eccentricity : {0.0, 0.3, 0.6, 0.9}) {
        const double oneMinusSquared = 1.0 - eccentricity * eccentricity;
        // A relative 1e-12 over the bar, so rounding doesn't land the planet a hair under it.
        const double solarDaysPerOrbit = 30.0 * (1.0 + eccentricity) * (1.0 + eccentricity)
                                       / (oneMinusSquared * std::sqrt(oneMinusSquared)) * (1.0 + 1e-12);
        const PlanetOrbit orbit = withSpin(orbitFor(earthParams(eccentricity)), solarDaysPerOrbit + 1.0, 23.44);
        ASSERT_TRUE(orbit.dailyMeanIsLocal) << "eccentricity " << eccentricity;
        const double day = orbit.solarDaySeconds;
        // Every longitude's window is the same span of time, so the sun is found once a step and each
        // longitude only shifts its hour angle; the instantaneous sunlight is recomputed from that here.
        constexpr int kLongitudes = 12;
        const double sinLatitude = std::sin(40.0 * kDegrees);
        const double cosLatitude = std::cos(40.0 * kDegrees);
        double largest = 0.0;
        for (const double fraction : {0.0, 0.005, 0.01, 0.02, 0.05, 0.1, 0.25, 0.5, 0.9, 0.95, 0.98}) {
            double sums[kLongitudes] = {};
            for (int step = 0; step <= kSteps; ++step) {
                const double weight = (step == 0 || step == kSteps) ? 0.5 : 1.0;
                const SunState sun = sunAt(orbit, {fraction, -0.5 * day + day * step / kSteps}, {40.0, 0.0});
                const double sunHeight = sinLatitude * std::sin(sun.declinationRadians);
                const double sunSwing = cosLatitude * std::cos(sun.declinationRadians);
                for (int longitude = 0; longitude < kLongitudes; ++longitude) {
                    const double hourAngle = sun.hourAngleRadians + 30.0 * longitude * kDegrees;
                    sums[longitude] += weight * sun.fluxWattsPerSquareMeter
                                     * std::max(0.0, sunHeight + sunSwing * std::cos(hourAngle));
                }
            }
            for (int longitude = 0; longitude < kLongitudes; ++longitude) {
                const SunState centre = sunAt(orbit, {fraction, 0.0}, {40.0, 30.0 * longitude});
                largest = std::max(largest, std::fabs(sums[longitude] / kSteps - centre.dailyMeanInsolationWattsPerSquareMeter)
                                                / centre.fluxWattsPerSquareMeter);
            }
        }
        EXPECT_LE(largest, 0.025) << "eccentricity " << eccentricity;
        RecordProperty("largestShareOfFlux_e" + std::to_string(eccentricity), std::to_string(largest));
    }
}

TEST(SunPosition, TiltCrossover) {
    for (const auto& [tilt, poleAhead] : {std::pair{53.5, false}, std::pair{54.5, true}}) {
        const PlanetOrbit orbit = earthWithEarthDay(0.0, tilt);
        const double pole = meanInsolation(orbit, {0.0, 0.0}, orbit.orbitalPeriodSeconds, {90.0, 0.0});
        const double equator = meanInsolation(orbit, {0.0, 0.0}, orbit.orbitalPeriodSeconds, {0.0, 0.0});
        EXPECT_EQ(pole > equator, poleAhead) << "tilt " << tilt << ": pole " << pole << ", equator " << equator;
        EXPECT_NEAR(pole, kSolarConstant * std::sin(tilt * kDegrees) / kPi, 0.01 * pole);
    }
}

TEST(SunPosition, MeanInsolationOverTheYearIsTheGlobalMean) {
    const PlanetOrbit orbit = earthWithEarthDay(0.3);
    // A quarter of the flux, over the sphere, by Gauss-Legendre-free equal-area bands.
    constexpr int kBands = 90;
    double total = 0.0;
    for (int band = 0; band < kBands; ++band) {
        const double sine = -1.0 + (2.0 * band + 1.0) / kBands;
        total += meanInsolation(orbit, {0.0, 0.0}, orbit.orbitalPeriodSeconds, {std::asin(sine) / kDegrees, 0.0});
    }
    EXPECT_NEAR(total / kBands, kSolarConstant / (4.0 * std::sqrt(1.0 - 0.09)), 0.5);
}

TEST(SunPosition, MeanInsolationOnASlowRotatorDependsOnLongitude) {
    const PlanetOrbit& orbit = mercuryWithResonantSpin();
    const double window = orbit.orbitalPeriodSeconds / 12.0;
    const double facing = meanInsolation(orbit, {0.0, 0.0}, window, {0.0, 0.0});
    const double away = meanInsolation(orbit, {0.0, 0.0}, window, {0.0, 180.0});
    EXPECT_GT(std::fabs(facing - away), 100.0);
}

TEST(SunPosition, ShortDaysAndNightsAtThePolarCircleAreFound) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0);
    const double day = orbit.solarDaySeconds;

    const PlanetTime winter = atSeasonAngle(orbit, 270.0);
    const LatLon dayPlace{66.82, noonLongitudeDegrees(orbit, winter)};
    const PlanetTime dayFrom{winter.startOrbitFraction, -0.5 * day};
    const std::optional<double> sunrise = nextSunEvent(orbit, dayFrom, day, dayPlace, SunEventKind::Sunrise);
    const std::optional<double> sunset = nextSunEvent(orbit, dayFrom, day, dayPlace, SunEventKind::Sunset);
    ASSERT_TRUE(sunrise && sunset);
    const double dayMinutes = (*sunset - *sunrise) / 60.0;
    EXPECT_GT(dayMinutes, 0.0);
    EXPECT_LT(dayMinutes, 15.0);
    EXPECT_NEAR(dayMinutes, 11.4, 0.5);
    RecordProperty("shortDayMinutes", std::to_string(dayMinutes));

    const PlanetTime summer = atSeasonAngle(orbit, 90.0);
    const LatLon nightPlace{66.29, noonLongitudeDegrees(orbit, summer) + 180.0};
    const PlanetTime nightFrom{summer.startOrbitFraction, -0.5 * day};
    const std::optional<double> nightfall = nextSunEvent(orbit, nightFrom, day, nightPlace, SunEventKind::Sunset);
    const std::optional<double> dawn = nextSunEvent(orbit, nightFrom, day, nightPlace, SunEventKind::Sunrise);
    ASSERT_TRUE(nightfall && dawn);
    const double nightMinutes = (*dawn - *nightfall) / 60.0;
    EXPECT_GT(nightMinutes, 0.0);
    EXPECT_LT(nightMinutes, 15.0);
    EXPECT_NEAR(nightMinutes, 8.0, 0.5);
    RecordProperty("shortNightMinutes", std::to_string(nightMinutes));
}

TEST(SunPosition, SunEventsSitOnTheDiskTopThreshold) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0167);
    const LatLon place{40.0, 10.0};
    const std::optional<double> sunrise = nextSunEvent(orbit, {0.3, 0.0}, orbit.solarDaySeconds, place, SunEventKind::Sunrise);
    ASSERT_TRUE(sunrise);
    const SunState sun = sunAt(orbit, {0.3, *sunrise}, place);
    const double threshold = -std::asin(orbit.starRadiusMeters / (sun.distanceRatio * orbit.semiMajorAxisMeters));
    EXPECT_NEAR(sun.elevationRadians, threshold, 1e-6);
    EXPECT_GT(sunAt(orbit, {0.3, *sunrise + 60.0}, place).elevationRadians, sun.elevationRadians);
    EXPECT_FALSE(nextSunEvent(orbit, {0.3, 0.0}, 0.0, place, SunEventKind::Sunrise));
    for (const double unbounded : {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        EXPECT_FALSE(nextSunEvent(orbit, {0.3, 0.0}, unbounded, place, SunEventKind::Sunrise));
    }
}

// Edge cases (section 11).

TEST(SunPosition, ZeroTilt) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0167, 0.0);
    double previousSeasonAngle = sunAt(orbit, {0.0, 0.0}, {0.0, 0.0}).seasonAngleRadians;
    for (int sample = 1; sample <= 12; ++sample) {
        const PlanetTime time{sample / 12.0 - 1e-3, 0.0};
        for (const double latitude : {-89.0, -45.0, 0.0, 45.0, 89.0}) {
            const SunState sun = sunAt(orbit, time, {latitude, 0.0});
            EXPECT_EQ(sun.declinationRadians, 0.0);
            EXPECT_GT(sun.sunriseHourAngleRadians, 0.0);
            EXPECT_LT(sun.sunriseHourAngleRadians, kPi);
        }
        const double seasonAngle = sunAt(orbit, time, {0.0, 0.0}).seasonAngleRadians;
        EXPECT_GT(angleBetween(seasonAngle, previousSeasonAngle), 0.0);
        previousSeasonAngle = seasonAngle;
    }
}

TEST(SunPosition, TiltOfNinety) {
    const PlanetOrbit orbit = withSpin(orbitFor(earthParams(0.0, 90.0)), 366.0, 90.0);
    const SunState solstice = sunAt(orbit, atSeasonAngle(orbit, 90.0), {90.0, 0.0});
    EXPECT_NEAR(solstice.declinationRadians / kDegrees, 90.0, 1e-6);
    EXPECT_NEAR(sunAt(orbit, atSeasonAngle(orbit, 270.0), {0.0, 0.0}).declinationRadians / kDegrees, -90.0, 1e-6);
    for (const double latitude : {-90.0, 0.0, 90.0}) {
        const SunState sun = sunAt(orbit, atSeasonAngle(orbit, 90.0), {latitude, 0.0});
        EXPECT_TRUE(std::isfinite(sun.sunriseHourAngleRadians));
        EXPECT_TRUE(std::isfinite(sun.azimuthRadians));
        EXPECT_TRUE(std::isfinite(sun.dailyMeanInsolationWattsPerSquareMeter));
    }
}

TEST(SunPosition, PolarDayAndNight) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0);
    const PlanetTime solstice = atSeasonAngle(orbit, 90.0);
    const SunState day = sunAt(orbit, solstice, {80.0, 0.0});
    EXPECT_EQ(day.sunriseHourAngleRadians, kPi);
    EXPECT_EQ(day.daylightFraction, 1.0);
    EXPECT_NEAR(day.dailyMeanInsolationWattsPerSquareMeter,
                day.fluxWattsPerSquareMeter * std::sin(80.0 * kDegrees) * std::sin(day.declinationRadians), 1e-6);
    const SunState night = sunAt(orbit, solstice, {-80.0, 0.0});
    EXPECT_EQ(night.sunriseHourAngleRadians, 0.0);
    EXPECT_EQ(night.dailyMeanInsolationWattsPerSquareMeter, 0.0);
}

TEST(SunPosition, AtThePolesTheElevationIsTheDeclination) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0167);
    const PlanetTime time = atSeasonAngle(orbit, 60.0);
    for (const double longitude : {0.0, 77.0, 180.0, -123.0}) {
        const SunState north = sunAt(orbit, time, {90.0, longitude});
        const SunState south = sunAt(orbit, time, {-90.0, longitude});
        EXPECT_NEAR(north.elevationRadians, north.declinationRadians, 1e-12);
        EXPECT_NEAR(south.elevationRadians, -south.declinationRadians, 1e-12);
    }
}

TEST(SunPosition, LargestEccentricityStaysFinite) {
    const PlanetOrbit orbit = earthWithEarthDay(0.95);
    const SunState perihelion = sunAt(orbit, {0.0, 0.0}, {0.0, 0.0});
    const SunState aphelion = sunAt(orbit, {0.5, 0.0}, {0.0, 0.0});
    EXPECT_NEAR(perihelion.fluxWattsPerSquareMeter / aphelion.fluxWattsPerSquareMeter, 1521.0, 1521.0 * 1e-9);
    for (int sample = 0; sample < 1000; ++sample) {
        const SunState sun = sunAt(orbit, {sample / 1000.0, 0.0}, {35.0, 20.0});
        EXPECT_TRUE(std::isfinite(sun.fluxWattsPerSquareMeter) && std::isfinite(sun.seasonAngleRadians));
    }
}


// The orbit functions feed WorldHash and the sim, so their bits must match on every compiler. If this
// moves on purpose, re-pin it; if it differs on one CI compiler only, something left det_math.
TEST(SunPosition, BitIdentity) {
    uint64_t hash = 0xcbf29ce484222325ULL;
    const auto mix = [&hash](double value) {
        const auto bits = std::bit_cast<uint64_t>(value);
        for (int byte = 0; byte < 8; ++byte) {
            hash ^= (bits >> (8 * byte)) & 0xffU;
            hash *= 0x100000001b3ULL;
        }
    };
    const PlanetOrbit planets[] = {
        withSeasons(earthWithEarthDay(0.0167, 23.44, {.seasonAngleAtPerihelionDegrees = 283.0, .noonLongitudeAtPerihelionDegrees = 40.0})),
        withSeasons(venusWithVenusDay()),
        withSeasons(mercuryWithResonantSpin()),
        synchronousOrbit(0.1),
    };
    for (const PlanetOrbit& orbit : planets) {
        for (int sample = 0; sample < 9; ++sample) {
            const PlanetTime time{sample * 0.13, sample * 1234.5};
            for (double latitude = -90.0; latitude <= 90.0; latitude += 30.0) {
                for (double longitude = -180.0; longitude <= 180.0; longitude += 45.0) {
                    const SunState sun = sunAt(orbit, time, {latitude, longitude});
                    for (const double value : {sun.orbitFraction, sun.seasonAngleRadians, sun.declinationRadians,
                                               sun.distanceRatio, sun.fluxWattsPerSquareMeter, sun.hourAngleRadians,
                                               sun.equationOfTimeRadians, sun.localMeanTimeFraction, sun.elevationRadians,
                                               sun.azimuthRadians, sun.sunEast, sun.sunNorth, sun.sunUp,
                                               sun.insolationWattsPerSquareMeter, sun.dailyMeanInsolationWattsPerSquareMeter,
                                               sun.sunriseHourAngleRadians, sun.daylightFraction}) {
                        mix(value);
                    }
                    const SeasonState season = seasonAt(orbit, time, {latitude, longitude});
                    mix(season.phaseRadians);
                    mix(season.swingFraction);
                    mix(season.hasSeasonalSwing ? 1.0 : 0.0);
                }
            }
        }
    }
    constexpr uint64_t kGoldenHash = 0xf46ed1678164caacULL;
    EXPECT_EQ(hash, kGoldenHash) << "orbit bits drifted: 0x" << std::hex << hash;
}

} // namespace
} // namespace worldgen
