#include "worldgen/orbit/PlanetOrbit.h"

#include "worldgen/orbit/OrbitGeometry.h"
#include "worldgen/orbit/OrbitTestPlanets.test.h"
#include "worldgen/orbit/Season.h"

#include <math/DeterministicMath.h>

#include <gtest/gtest.h>

#include <cmath>
#include <limits>

namespace worldgen {
namespace {

using namespace orbit_test;
namespace math = foundation::det_math;

TEST(PlanetOrbit, EarthYear) {
    const PlanetOrbit orbit = orbitFor(earthParams(0.0167));
    EXPECT_NEAR(orbit.orbitalPeriodSeconds * kDaysPerSecond, 365.2563, 0.001);
}

TEST(PlanetOrbit, EarthSolarDayFromItsSiderealDay) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0167);
    EXPECT_NEAR(orbit.solarDaySeconds, 86400.0, 0.1);
}

TEST(PlanetOrbit, Mars) {
    PlanetParams params;
    params.semiMajorAxis = 1.523679;
    params.planetMass = 0.107;
    const PlanetOrbit orbit = withSiderealDay(orbitFor(params), 88642.66, 25.19);
    EXPECT_NEAR(orbit.orbitalPeriodSeconds * kDaysPerSecond, 686.97, 0.01);
    EXPECT_NEAR(orbit.solarDaySeconds, 88775.2, 0.5);
}

// Under the right-hand rule Venus spins forwards about its south pole; its sun still rises in the
// local east.
TEST(PlanetOrbit, Venus) {
    const PlanetOrbit orbit = venusWithVenusDay();
    EXPECT_NEAR(orbit.orbitalPeriodSeconds * kDaysPerSecond, 224.70, 0.01);
    EXPECT_NEAR(orbit.solarDaysPerOrbit, 1.9246, 1e-4);
    EXPECT_GT(orbit.solarDaysPerOrbit, 0.0);
    EXPECT_NEAR(orbit.solarDaySeconds * kDaysPerSecond, 116.75, 0.01);
}

TEST(PlanetOrbit, ResonantSlowRotator) {
    const PlanetOrbit orbit = mercuryWithResonantSpin();
    EXPECT_NEAR(orbit.orbitalPeriodSeconds * kDaysPerSecond, 87.969, 0.001);
    EXPECT_EQ(orbit.solarDaysPerOrbit, 0.5);
    EXPECT_NEAR(orbit.solarDaySeconds * kDaysPerSecond, 175.94, 0.01);
    EXPECT_EQ(orbit.solarDaySeconds, 2.0 * orbit.orbitalPeriodSeconds);
    EXPECT_FALSE(orbit.dailyMeanIsLocal);
}

TEST(PlanetOrbit, SynchronousByTides) {
    const PlanetParams params = synchronousParams(0.0);
    const PlanetOrbit& orbit = synchronousOrbit(0.0);
    EXPECT_NEAR(orbit.orbitalPeriodSeconds * kDaysPerSecond, 21.09, 0.01);
    EXPECT_NEAR(orbit.tidalSettlingTimeYears, 8.79e5, 8.79e5 * 0.01);
    EXPECT_LE(orbit.tidalSettlingTimeYears, params.planetAge);
    EXPECT_EQ(orbit.siderealRotationsPerOrbit, 1.0);
    EXPECT_EQ(orbit.axialTiltDegrees, 0.0);
    EXPECT_EQ(orbit.solarDaysPerOrbit, 0.0);
    EXPECT_EQ(orbit.solarDaySeconds, std::numeric_limits<double>::infinity());
}

TEST(PlanetOrbit, SynchronousEccentricSettlesOneToOne) {
    EXPECT_NEAR(orbit_geometry::pseudoSynchronousSpinPerOrbit(0.1), 1.060, 0.0005);
    const PlanetOrbit& orbit = synchronousOrbit(0.1);
    EXPECT_EQ(orbit.siderealRotationsPerOrbit, 1.0);
    EXPECT_EQ(orbit.solarDaysPerOrbit, 0.0);
}

TEST(PlanetOrbit, ResonanceRule) {
    EXPECT_EQ(orbit_geometry::equilibriumSpinPerOrbit(0.19), 1.0);
    EXPECT_EQ(orbit_geometry::equilibriumSpinPerOrbit(0.21), 1.5);
    EXPECT_EQ(orbit_geometry::equilibriumSpinPerOrbit(0.2056), 1.5);
    EXPECT_EQ(orbit_geometry::equilibriumSpinPerOrbit(0.3), 1.5);
    EXPECT_EQ(orbit_geometry::equilibriumSpinPerOrbit(0.5), 3.0);
}

TEST(PlanetOrbit, MercurySizedBodySettles) {
    const SettledSpin circular = settleSpin(mercuryParams(0.0));
    EXPECT_TRUE(circular.settled);
    EXPECT_NEAR(circular.tidalSettlingTimeYears, 2.72e8, 2.72e8 * 0.01);
    EXPECT_EQ(circular.siderealRotationsPerOrbit, 1.0);

    const SettledSpin eccentric = settleSpin(mercuryParams(0.2056));
    EXPECT_TRUE(eccentric.settled);
    EXPECT_NEAR(eccentric.tidalSettlingTimeYears, 2.70e8, 2.70e8 * 0.01);
    EXPECT_EQ(eccentric.siderealRotationsPerOrbit, 1.5);
    EXPECT_EQ(eccentric.solarDaysPerOrbit, 0.5);
    EXPECT_EQ(eccentric.axialTiltDegrees, 0.0);
}

TEST(PlanetOrbit, EarthDespinning) {
    PlanetParams params;
    params.rotationRate = 1.0;
    const PlanetOrbit orbit = orbitFor(params);
    EXPECT_NEAR(orbit.siderealDaySeconds * kHoursPerSecond, 25.374, 0.005);
    EXPECT_NEAR(orbit.solarDaySeconds * kHoursPerSecond, 25.448, 0.005);
    EXPECT_GT(orbit.tidalSettlingTimeYears, params.planetAge);
    EXPECT_EQ(orbit.axialTiltDegrees, params.axialTilt);
}

// The default rotationRate is chosen so the default planet's tides leave a 24 h day.
TEST(PlanetOrbit, DefaultPlanetHasATwentyFourHourDay) {
    const PlanetParams params;
    EXPECT_EQ(params.rotationRate, 0.946165);
    const PlanetOrbit orbit = orbitFor(params);
    EXPECT_NEAR(orbit.siderealDaySeconds * kHoursPerSecond, 23.934, 0.005);
    EXPECT_NEAR(orbit.solarDaySeconds * kHoursPerSecond, 24.000, 0.005);
}

TEST(PlanetOrbit, EquationOfTimeFromTiltOnly) {
    const PlanetOrbit orbit = earthWithEarthDay(0.0);
    EXPECT_NEAR(orbit.maxEquationOfTimeRadians / kDegrees, 2.467, 0.001);
}

TEST(PlanetOrbit, EquationOfTimeFromEccentricityOnly) {
    const PlanetOrbit orbit = earthWithEarthDay(0.1, 0.0);
    EXPECT_NEAR(orbit.maxEquationOfTimeRadians / kDegrees, 11.47, 0.01);
}

TEST(PlanetOrbit, KeplerConvergesAtTheLargestEccentricity) {
    constexpr double kEccentricity = 0.95;
    constexpr int kSamples = 10000;
    double largestResidual = 0.0;
    for (int sample = 1; sample <= kSamples; ++sample) {
        const double meanAnomaly = -orbit_geometry::kPi + orbit_geometry::kTwoPi * sample / kSamples;
        const double eccentricAnomaly = orbit_geometry::solveKepler(meanAnomaly, kEccentricity);
        const double residual = meanAnomaly - (eccentricAnomaly - kEccentricity * math::sin(eccentricAnomaly));
        largestResidual = std::max(largestResidual, std::fabs(residual));
    }
    EXPECT_LT(largestResidual, 1e-12);
}

// The full-day way fills the latitude profile, the resonant way the place profile, the slow way the
// latitude profile again at its own count.
TEST(PlanetOrbit, SeasonProfileCost) {
    PlanetOrbit fastEccentric = withSpin(orbitFor(earthParams(0.95)), 1309.0, 23.44);
    ASSERT_EQ(fastEccentric.solarDaysPerOrbit, 1308.0);
    EXPECT_EQ(buildSeasonProfiles(fastEccentric), 65160);
    EXPECT_TRUE(fastEccentric.placeSeasonProfile.empty());

    PlanetOrbit resonant = mercuryWithResonantSpin();
    ASSERT_EQ(resonant.solarDaysPerOrbit, 0.5);
    EXPECT_EQ(buildSeasonProfiles(resonant), 1918080);
    EXPECT_EQ(resonant.placeSeasonProfile.size(), static_cast<size_t>(kPlaceProfileLatitudeCount * kPlaceProfileLongitudeCount));

    PlanetOrbit slow = withSpin(orbitFor(earthParams(0.0167)), 1.37, 23.44);
    ASSERT_DOUBLE_EQ(slow.solarDaysPerOrbit, 0.37);
    EXPECT_EQ(buildSeasonProfiles(slow), 1668096);
    EXPECT_TRUE(slow.placeSeasonProfile.empty());
}

// Edge cases (section 11).

TEST(PlanetOrbit, SpinBrakedThroughZero) {
    const PlanetOrbit orbit = withSpin(orbitFor(earthParams(0.0167)), 0.0, 23.44);
    EXPECT_EQ(orbit.siderealDaySeconds, std::numeric_limits<double>::infinity());
    EXPECT_EQ(orbit.solarDaysPerOrbit, -1.0);
    EXPECT_NEAR(orbit.solarDaySeconds, orbit.orbitalPeriodSeconds, 1e-6);
}

TEST(PlanetOrbit, TiltOfExactlyNinetySpinsForwards) {
    const PlanetOrbit orbit = withSpin(orbitFor(earthParams(0.0167, 90.0)), 366.0, 90.0);
    EXPECT_EQ(orbit.solarDaysPerOrbit, 365.0);
    EXPECT_TRUE(std::isfinite(orbit.maxEquationOfTimeRadians));
}

TEST(PlanetOrbit, TiltAboveNinetyGainsASolarDay) {
    const PlanetOrbit orbit = withSpin(orbitFor(earthParams(0.0167, 120.0)), 366.0, 120.0);
    EXPECT_EQ(orbit.solarDaysPerOrbit, 367.0);
}

TEST(PlanetOrbit, ZeroSolarRateHasNoFiniteDay) {
    const PlanetOrbit orbit = withSeasons(withSpin(orbitFor(earthParams(0.0167, 0.0)), 1.0, 0.0));
    EXPECT_EQ(orbit.solarDaysPerOrbit, 0.0);
    EXPECT_EQ(orbit.solarDaySeconds, std::numeric_limits<double>::infinity());
    EXPECT_FALSE(orbit.dailyMeanIsLocal);
    EXPECT_FALSE(orbit.placeSeasonProfile.empty());
}

TEST(PlanetOrbit, SolarDayLongerThanTheYearIsNotLocal) {
    const PlanetOrbit orbit = withSpin(orbitFor(earthParams(0.0167)), 1.37, 23.44);
    EXPECT_GT(orbit.solarDaySeconds, orbit.orbitalPeriodSeconds);
    EXPECT_FALSE(orbit.dailyMeanIsLocal);
}

// A backward spin braked through zero turns forwards, and the right-hand pole flips: tilt 150 becomes 30.
TEST(PlanetOrbit, TiltFlipsWhenTheSpinIsBrakedThroughZero) {
    PlanetParams params;
    params.semiMajorAxis = 0.3;
    params.axialTilt = 150.0;
    params.rotationRate = 5.0;
    params.planetAge = 1.25e7;
    const PlanetOrbit orbit = orbitFor(params);
    EXPECT_GT(orbit.tidalSettlingTimeYears, params.planetAge);
    EXPECT_NEAR(orbit.axialTiltDegrees, 30.0, 1e-12);
    EXPECT_NEAR(orbit.siderealRotationsPerOrbit, 0.3825, 1e-4);
    EXPECT_NEAR(orbit.solarDaysPerOrbit, -0.6175, 1e-4);
    const SettledSpin spin = settleSpin(params);
    EXPECT_FALSE(spin.settled);
    EXPECT_EQ(spin.siderealRotationsPerOrbit, orbit.siderealRotationsPerOrbit);
    EXPECT_EQ(spin.solarDaySeconds, orbit.solarDaySeconds);
}

TEST(PlanetOrbit, BackwardSpinStaysBackwardUntilBrakedThroughZero) {
    PlanetParams params = venusParams();
    params.axialTilt = 177.36;
    params.rotationRate = 0.5;
    params.planetAge = 1.0e6; // too young for the tides to reverse it
    const PlanetOrbit orbit = orbitFor(params);
    EXPECT_GT(orbit.tidalSettlingTimeYears, params.planetAge);
    EXPECT_NEAR(orbit.axialTiltDegrees, 177.36, 1e-9);
}

} // namespace
} // namespace worldgen
