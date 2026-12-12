#include "worldgen/orbit/Season.h"

#include "worldgen/orbit/OrbitGeometry.h"
#include "worldgen/orbit/OrbitTestPlanets.test.h"

#include <gtest/gtest.h>

#include <cmath>

namespace worldgen {
namespace {

using namespace orbit_test;
using orbit_geometry::kHalfPi;
using orbit_geometry::kPi;

TEST(Season, EarthSeasons) {
    const PlanetOrbit orbit = withSeasons(earthWithEarthDay(0.0167, 23.44, {.seasonAngleAtPerihelionDegrees = 283.0}));
    EXPECT_TRUE(orbit.hasSeasons);
    const SeasonState equator = seasonAt(orbit, {0.0, 0.0}, {0.0, 0.0});
    EXPECT_NEAR(equator.swingFraction, 0.157, 0.003);
    EXPECT_FALSE(equator.hasSeasonalSwing);
    const SeasonState tropics = seasonAt(orbit, {0.0, 0.0}, {8.5, 0.0});
    EXPECT_NEAR(tropics.swingFraction, 0.209, 0.003);
    EXPECT_TRUE(tropics.hasSeasonalSwing);
    const SeasonState edge = seasonAt(orbit, {0.0, 0.0}, {10.0, 0.0});
    EXPECT_NEAR(edge.swingFraction, 0.237, 0.003);
    EXPECT_TRUE(edge.hasSeasonalSwing);
}

// The phase lines up with the season angle on an Earth: the sun furthest north is the north's peak.
TEST(Season, EarthPhaseFollowsTheSun) {
    const PlanetOrbit orbit = withSeasons(earthWithEarthDay(0.0167, 23.44, {.seasonAngleAtPerihelionDegrees = 283.0}));
    const PlanetTime northernSummer{orbitFractionAtSeasonAngle(orbit, kHalfPi), 0.0};
    EXPECT_NEAR(seasonAt(orbit, northernSummer, {45.0, 0.0}).phaseRadians, kHalfPi, 0.1);
    EXPECT_NEAR(seasonAt(orbit, northernSummer, {-45.0, 0.0}).phaseRadians, 3.0 * kHalfPi, 0.1);
}

TEST(Season, NoTiltNoEccentricityHasNoSeasons) {
    const PlanetOrbit orbit = withSeasons(earthWithEarthDay(0.0, 0.0));
    EXPECT_FALSE(orbit.hasSeasons);
    for (double latitude = -90.0; latitude <= 90.0; latitude += 7.5) {
        for (const double fraction : {0.0, 0.3, 0.71}) {
            const SeasonState state = seasonAt(orbit, {fraction, 0.0}, {latitude, 40.0});
            EXPECT_EQ(state.phaseRadians, 0.0);
            EXPECT_EQ(state.swingFraction, 0.0);
            EXPECT_FALSE(state.hasSeasonalSwing);
        }
    }
}

TEST(Season, NoTiltEccentricPeaksAtPerihelion) {
    const PlanetOrbit orbit = withSeasons(earthWithEarthDay(0.1, 0.0));
    for (const double latitude : {-60.0, 0.0, 30.0}) {
        const LatLon place{latitude, 0.0};
        EXPECT_NEAR(seasonAt(orbit, {0.0, 0.0}, place).phaseRadians, kHalfPi, 1e-6);
        EXPECT_NEAR(seasonAt(orbit, {0.5, 0.0}, place).phaseRadians, 3.0 * kHalfPi, 1e-6);
        EXPECT_NEAR(seasonAt(orbit, {0.99, 0.0}, place).phaseRadians, kHalfPi, 0.2);
        EXPECT_NEAR(seasonAt(orbit, {0.01, 0.0}, place).phaseRadians, kHalfPi, 0.2);
        EXPECT_NEAR(seasonAt(orbit, {0.49, 0.0}, place).phaseRadians, 3.0 * kHalfPi, 0.2);
        EXPECT_NEAR(seasonAt(orbit, {0.51, 0.0}, place).phaseRadians, 3.0 * kHalfPi, 0.2);
    }
}

TEST(Season, ResonantSlowRotatorSeasonsDifferByLongitude) {
    const PlanetOrbit orbit = withSeasons(mercuryWithResonantSpin());
    ASSERT_FALSE(orbit.placeSeasonProfile.empty());
    const SeasonState hot = seasonAt(orbit, {0.0, 0.0}, {0.0, 0.0});
    const SeasonState warm = seasonAt(orbit, {0.0, 0.0}, {0.0, 90.0});
    EXPECT_GT(std::fabs(hot.swingFraction - warm.swingFraction), 0.5);
}

TEST(Season, FullArcSignalIsTheDailyMean) {
    for (const double eccentricity : {0.0, 0.0167, 0.5}) {
        const PlanetOrbit orbit = earthWithEarthDay(eccentricity);
        ASSERT_EQ(orbit_geometry::seasonArcHalfWidth(orbit), kPi);
        for (const double fraction : {0.0, 0.2, 0.47, 0.8}) {
            for (double latitude = -90.0; latitude <= 90.0; latitude += 2.5) {
                const LatLon place{latitude, 33.0};
                const double daily = sunAt(orbit, {fraction, 0.0}, place).dailyMeanInsolationWattsPerSquareMeter;
                const double signal = seasonSignal(orbit, {fraction, 0.0}, place);
                EXPECT_NEAR(signal, daily, 1e-9 * std::max(daily, 1.0))
                    << "eccentricity " << eccentricity << " latitude " << latitude;
            }
        }
    }
}

TEST(Season, TiltAboveNinetyHasTheSeasonsOfItsMirror) {
    const PlanetOrbit backward = withSeasons(withSpin(orbitFor(earthParams(0.0167, 120.0)), 366.0, 120.0));
    const PlanetOrbit forward = withSeasons(withSpin(orbitFor(earthParams(0.0167, 60.0)), 366.0, 60.0));
    for (double latitude = -80.0; latitude <= 80.0; latitude += 20.0) {
        EXPECT_NEAR(seasonAt(backward, {0.3, 0.0}, {latitude, 0.0}).swingFraction,
                    seasonAt(forward, {0.3, 0.0}, {latitude, 0.0}).swingFraction, 1e-9);
    }
}

// The swing bar sits where section 9 puts it, for tilt alone and eccentricity alone.
TEST(Season, SwingBarForTiltAndEccentricity) {
    EXPECT_FALSE(withSeasons(earthWithEarthDay(0.03, 0.0)).hasSeasons);
    EXPECT_TRUE(withSeasons(earthWithEarthDay(0.05, 0.0)).hasSeasons);
    EXPECT_FALSE(withSeasons(earthWithEarthDay(0.0, 2.0)).hasSeasons);
    EXPECT_TRUE(withSeasons(earthWithEarthDay(0.0, 3.0)).hasSeasons);
}

} // namespace
} // namespace worldgen
