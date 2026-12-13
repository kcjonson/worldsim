#include "worldgen/orbit/PlanetClock.h"

#include "worldgen/orbit/OrbitTestPlanets.test.h"

#include <gtest/gtest.h>

#include <cmath>
#include <optional>

namespace worldgen {
namespace {

using namespace orbit_test;
using orbit_geometry::kPi;

double diskTopThreshold(const PlanetOrbit& orbit, const SunState& sun) {
    return -std::asin(orbit.starRadiusMeters / (sun.distanceRatio * orbit.semiMajorAxisMeters));
}

// A longitude at which the slider's instant falls `hoursAfterSunrise` after sunrise at latitude 40.
LatLon landingHoursAfterSunrise(const PlanetOrbit& orbit, double slider, double hoursAfterSunrise) {
    const SunState atZero = sunAt(orbit, {slider, 0.0}, {40.0, 0.0});
    const double noonLongitude = -atZero.hourAngleRadians;
    const SunState there = sunAt(orbit, {slider, 0.0}, {40.0, noonLongitude / kDegrees});
    const double hourAngle = -there.sunriseHourAngleRadians + hoursAfterSunrise / 24.0 * 2.0 * kPi;
    return {40.0, (noonLongitude + hourAngle) / kDegrees};
}

TEST(PlanetClock, SynchronousClockStaysOnDayOneFromSixInTheMorning) {
    const PlanetOrbit& orbit = synchronousOrbit(0.0);
    const ClockStart start = startClock(orbit, 0.4, {20.0, 50.0});
    EXPECT_EQ(start.clockSecondsAtStart, kMorningClockSeconds);
    EXPECT_EQ(start.planetTimeOrigin.startOrbitFraction, 0.4);
    for (const double seconds : {0.0, 3600.0, 1.0e7, 1.0e10}) {
        const ClockReading reading = readClock(orbit, start, seconds);
        EXPECT_EQ(reading.dayNumber, 1);
        EXPECT_EQ(reading.secondsSinceMidnight, kMorningClockSeconds + seconds);
    }
}

TEST(PlanetClock, MorningStartInPolarNightOnAShortDay) {
    PlanetOrbit tenHours = orbitFor(earthParams(0.0167));
    applyActualSpin(tenHours, tenHours.orbitalPeriodSeconds / 36000.0 + 1.0, 23.44);
    ASSERT_NEAR(tenHours.solarDaySeconds, 36000.0, 1e-6);
    ASSERT_TRUE(tenHours.dailyMeanIsLocal);
    const PlanetTime winter{orbitFractionAtSeasonAngle(tenHours, 1.5 * kPi), 0.0};
    const LatLon landing{85.0, 10.0};
    ASSERT_EQ(sunAt(tenHours, winter, landing).sunriseHourAngleRadians, 0.0);
    const ClockStart start = startClock(tenHours, winter.startOrbitFraction, landing);
    EXPECT_NEAR(start.clockSecondsAtStart, 9000.0, 1e-3);
    EXPECT_LE(std::fabs(start.planetTimeOrigin.startOrbitFraction - winter.startOrbitFraction) * tenHours.orbitalPeriodSeconds,
              18000.0);
}

TEST(PlanetClock, ClockRollsOverAtMidnight) {
    // readClock reads only the solar rate and day.
    PlanetOrbit orbit;
    orbit.solarDaysPerOrbit = 365.0;
    orbit.solarDaySeconds = 86400.0;
    const ClockStart start{.clockSecondsAtStart = 0.0};
    const ClockReading before = readClock(orbit, start, 86399.9);
    EXPECT_EQ(before.dayNumber, 1);
    EXPECT_NEAR(before.secondsSinceMidnight, 86399.9, 1e-9);
    const ClockReading after = readClock(orbit, start, 86400.0);
    EXPECT_EQ(after.dayNumber, 2);
    EXPECT_EQ(after.secondsSinceMidnight, 0.0);
}

TEST(PlanetClock, BackwardSunCountsDaysForwards) {
    const PlanetOrbit orbit = withSpin(orbitFor(earthParams(0.0167, 0.0)), 0.5, 0.0);
    ASSERT_EQ(orbit.solarDaysPerOrbit, -0.5);
    EXPECT_EQ(orbit.solarDaySeconds, 2.0 * orbit.orbitalPeriodSeconds);
    const LatLon place{0.0, 30.0};
    double previous = sunAt(orbit, {0.0, 0.0}, place).localMeanTimeFraction;
    for (int step = 1; step < 100; ++step) {
        const double current = sunAt(orbit, {0.0, step * 0.019 * orbit.orbitalPeriodSeconds}, place).localMeanTimeFraction;
        // Each step is 0.019 of a year, 0.0095 of the two-year day, forwards through midnight too.
        EXPECT_NEAR(orbit_geometry::frac(current - previous), 0.0095, 1e-9);
        previous = current;
    }
    const ClockStart start = startClock(orbit, 0.0, place);
    const int64_t firstDay = readClock(orbit, start, 0.0).dayNumber;
    const double toMidnight = orbit.solarDaySeconds - start.clockSecondsAtStart;
    EXPECT_EQ(readClock(orbit, start, toMidnight - 1.0).dayNumber, firstDay);
    EXPECT_EQ(readClock(orbit, start, toMidnight + 1.0).dayNumber, firstDay + 1);
    EXPECT_EQ(readClock(orbit, start, toMidnight + orbit.solarDaySeconds + 1.0).dayNumber, firstDay + 2);
}

TEST(PlanetClock, LandingSnapsToTheNearestSunrise) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0167);
    const LatLon landing{40.0, -73.0};
    const ClockStart start = startClock(orbit, 0.25, landing);
    const double movedSeconds = (start.planetTimeOrigin.startOrbitFraction - 0.25) * orbit.orbitalPeriodSeconds;
    EXPECT_LE(std::fabs(movedSeconds), 0.5 * orbit.solarDaySeconds);
    const SunState sun = sunAt(orbit, start.planetTimeOrigin, landing);
    EXPECT_NEAR(sun.elevationRadians, diskTopThreshold(orbit, sun), 1e-6);
    const PlanetTime later{start.planetTimeOrigin.startOrbitFraction, 60.0};
    EXPECT_GT(sunAt(orbit, later, landing).elevationRadians, sun.elevationRadians);
    EXPECT_EQ(start.timeZoneLongitudeDegrees, -73.0);

    // The sunrise nextSunEvent finds nearest the slider's instant is where the clock starts.
    const double day = orbit.solarDaySeconds;
    const std::optional<double> following = nextSunEvent(orbit, {0.25, 0.0}, day, landing, SunEventKind::Sunrise);
    const std::optional<double> preceding = nextSunEvent(orbit, {0.25, -day}, day, landing, SunEventKind::Sunrise);
    ASSERT_TRUE(following && preceding);
    const double precedingOffset = *preceding - day;
    const double nearest = std::fabs(precedingOffset) < std::fabs(*following) ? precedingOffset : *following;
    EXPECT_NEAR(movedSeconds, nearest, 1e-3);

    // The clock is the zone's mean time: midway between sunrise and sunset it reads noon, give or take
    // the equation of time.
    const std::optional<double> sunset = nextSunEvent(orbit, start.planetTimeOrigin, day, landing, SunEventKind::Sunset);
    ASSERT_TRUE(sunset);
    const double middayClock = readClock(orbit, start, 0.5 * *sunset).secondsSinceMidnight;
    EXPECT_LE(std::fabs(middayClock - 0.5 * day), orbit.maxEquationOfTimeRadians / (2.0 * kPi) * day + 60.0);
}

TEST(PlanetClock, SnapBeforePerihelionIsNotWrapped) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0167);
    const LatLon landing = landingHoursAfterSunrise(orbit, 0.0005, 6.0);
    const ClockStart start = startClock(orbit, 0.0005, landing);
    EXPECT_LT(start.planetTimeOrigin.startOrbitFraction, 0.0);
    const double period = orbit.orbitalPeriodSeconds;
    // The snapped origin is the same instant as the slider's position moved by the snap.
    const double snapSeconds = (start.planetTimeOrigin.startOrbitFraction - 0.0005) * period;
    const SunState atOrigin = sunAt(orbit, {start.planetTimeOrigin.startOrbitFraction, 0.0}, landing);
    const SunState atSlider = sunAt(orbit, {0.0005, snapSeconds}, landing);
    EXPECT_NEAR(atOrigin.elevationRadians, atSlider.elevationRadians, 1e-9);
    EXPECT_NEAR(atOrigin.declinationRadians, atSlider.declinationRadians, 1e-9);
    EXPECT_NEAR(atOrigin.distanceRatio, atSlider.distanceRatio, 1e-9);
    // Across the perihelion crossing itself.
    const double crossing = -start.planetTimeOrigin.startOrbitFraction * period;
    const SunState before = sunAt(orbit, {start.planetTimeOrigin.startOrbitFraction, crossing - 1.0}, landing);
    const SunState after = sunAt(orbit, {start.planetTimeOrigin.startOrbitFraction, crossing + 1.0}, landing);
    EXPECT_NEAR(after.elevationRadians, before.elevationRadians, 1e-3);
    EXPECT_NEAR(after.declinationRadians, before.declinationRadians, 1e-6);
    EXPECT_NEAR(after.distanceRatio, before.distanceRatio, 1e-6);
}

TEST(PlanetClock, SnapPastPerihelionIsNotWrapped) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0167);
    const LatLon landing = landingHoursAfterSunrise(orbit, 0.9995, -6.0);
    const ClockStart start = startClock(orbit, 0.9995, landing);
    EXPECT_GE(start.planetTimeOrigin.startOrbitFraction, 1.0);
    const double period = orbit.orbitalPeriodSeconds;
    // The snapped origin is the same instant as the slider's position moved by the snap.
    const double snapSeconds = (start.planetTimeOrigin.startOrbitFraction - 0.9995) * period;
    const SunState atOrigin = sunAt(orbit, {start.planetTimeOrigin.startOrbitFraction, 0.0}, landing);
    const SunState atSlider = sunAt(orbit, {0.9995, snapSeconds}, landing);
    EXPECT_NEAR(atOrigin.elevationRadians, atSlider.elevationRadians, 1e-9);
    EXPECT_NEAR(atOrigin.declinationRadians, atSlider.declinationRadians, 1e-9);
    EXPECT_NEAR(atOrigin.distanceRatio, atSlider.distanceRatio, 1e-9);
    // Across the perihelion crossing itself.
    const double crossing = (1.0 - start.planetTimeOrigin.startOrbitFraction) * period;
    const SunState before = sunAt(orbit, {start.planetTimeOrigin.startOrbitFraction, crossing - 1.0}, landing);
    const SunState after = sunAt(orbit, {start.planetTimeOrigin.startOrbitFraction, crossing + 1.0}, landing);
    EXPECT_NEAR(after.elevationRadians, before.elevationRadians, 1e-3);
    EXPECT_NEAR(after.declinationRadians, before.declinationRadians, 1e-6);
    EXPECT_NEAR(after.distanceRatio, before.distanceRatio, 1e-6);
}

TEST(PlanetClock, LongSolarDayDoesNotSnap) {
    const PlanetOrbit& orbit = mercuryWithResonantSpin();
    const ClockStart start = startClock(orbit, 0.37, {10.0, 20.0});
    EXPECT_EQ(start.planetTimeOrigin.startOrbitFraction, 0.37);
}

// The longest day is the hemisphere's own solstice: the most daylight of the year there, on an eccentric orbit and a
// planet spinning backwards alike.
TEST(PlanetClock, LongestDayIsTheHemispheresOwnSolstice) {
    const OrbitalAlignment alignment{.seasonAngleAtPerihelionDegrees = 283.0, .noonLongitudeAtPerihelionDegrees = 0.0};
    for (const double tilt : {23.44, 160.0}) {
        const PlanetOrbit orbit = earthWithEarthDay(0.0167, tilt, alignment);
        for (const double latitude : {40.0, -40.0}) {
            const std::optional<double> longest = longestDayOrbitFraction(orbit, latitude);
            ASSERT_TRUE(longest);
            EXPECT_GE(*longest, 0.0);
            EXPECT_LT(*longest, 1.0);
            const LatLon place{latitude, 0.0};
            const SunState there = sunAt(orbit, {*longest, 0.0}, place);
            const double solstice = latitude > 0.0 ? 0.5 * kPi : 1.5 * kPi;
            EXPECT_NEAR(std::remainder(there.seasonAngleRadians - solstice, 2.0 * kPi), 0.0, 1e-8);
            for (const double away : {-0.05, 0.05, 0.25, 0.5}) {
                EXPECT_GT(there.daylightFraction, sunAt(orbit, {*longest + away, 0.0}, place).daylightFraction)
                    << "tilt " << tilt << ", latitude " << latitude << ", " << away << " of the year away";
            }
        }
    }
}

TEST(PlanetClock, LandingStartsAFifthOfTheYearBeforeTheLongestDay) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0167, 23.44, {.seasonAngleAtPerihelionDegrees = 283.0});
    for (const LatLon site : {LatLon{40.0, 10.0}, LatLon{-35.0, 150.0}, LatLon{0.0, 0.0}}) {
        const double longest = *longestDayOrbitFraction(orbit, site.latDeg);
        const double start = landingOrbitFraction(orbit, site);
        EXPECT_GE(start, 0.0);
        EXPECT_LT(start, 1.0);
        EXPECT_NEAR(std::fmod(longest - start + 1.0, 1.0), kLandingYearFractionBeforeLongestDay, 1e-12);
    }
}

TEST(PlanetClock, APlanetWithNoTiltHasNoLongestDayAndStartsTheYear) {
    for (const double tilt : {0.0, 180.0}) {
        const PlanetOrbit orbit = earthWithEarthDay(0.1, tilt);
        EXPECT_FALSE(longestDayOrbitFraction(orbit, 40.0));
        EXPECT_EQ(landingOrbitFraction(orbit, {40.0, 0.0}), 0.0);
    }
}

} // namespace
} // namespace worldgen
