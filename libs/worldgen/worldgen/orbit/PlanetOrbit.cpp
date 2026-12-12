#include "worldgen/orbit/PlanetOrbit.h"

#include "worldgen/data/GeneratedWorld.h"
#include "worldgen/data/PhysicalConstants.h"
#include "worldgen/orbit/OrbitGeometry.h"
#include "worldgen/orbit/Season.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace worldgen {

namespace math = foundation::det_math;
using namespace orbit_geometry;

namespace orbit_geometry {

double pseudoSynchronousSpinPerOrbit(double eccentricity) {
    const double squared = eccentricity * eccentricity;
    const double numerator = 1.0 + 7.5 * squared + 5.625 * squared * squared + 0.3125 * squared * squared * squared;
    const double oneMinusSquared = 1.0 - squared;
    const double denominator = (1.0 + 3.0 * squared + 0.375 * squared * squared) * oneMinusSquared * math::sqrt(oneMinusSquared);
    return numerator / denominator;
}

double equilibriumSpinPerOrbit(double eccentricity) {
    return std::max(1.0, std::floor(2.0 * pseudoSynchronousSpinPerOrbit(eccentricity) + 0.5) / 2.0);
}

} // namespace orbit_geometry

namespace {

    constexpr double kInfinity = std::numeric_limits<double>::infinity();

    struct OrbitSize {
        double semiMajorAxisMeters{};
        double orbitalPeriodSeconds{};
        double meanMotionRadiansPerSecond{};
    };

    OrbitSize orbitSize(const PlanetParams& params) {
        const double gravitationalParameter =
            kSunGravitationalParameter
            * (params.starMass + params.planetMass * kEarthGravitationalParameter / kSunGravitationalParameter);
        OrbitSize size;
        size.semiMajorAxisMeters = params.semiMajorAxis * kAstronomicalUnitMeters;
        const double axisMeters = size.semiMajorAxisMeters;
        size.orbitalPeriodSeconds = kTwoPi * math::sqrt(axisMeters * axisMeters * axisMeters / gravitationalParameter);
        size.meanMotionRadiansPerSecond = kTwoPi / size.orbitalPeriodSeconds;
        return size;
    }

    struct SpinDays {
        double solarDaysPerOrbit{};
        double solarDaySeconds{};
        double siderealDaySeconds{};
    };

    // Section 5: turns per orbit against the stars, less one forwards or plus one backwards.
    SpinDays spinDays(double orbitalPeriodSeconds, double siderealRotationsPerOrbit, double axialTiltDegrees) {
        SpinDays days;
        days.solarDaysPerOrbit = siderealRotationsPerOrbit - spinSignForTilt(axialTiltDegrees);
        days.solarDaySeconds = days.solarDaysPerOrbit == 0.0 ? kInfinity
                                                             : orbitalPeriodSeconds / std::fabs(days.solarDaysPerOrbit);
        days.siderealDaySeconds = siderealRotationsPerOrbit == 0.0 ? kInfinity
                                                                   : orbitalPeriodSeconds / siderealRotationsPerOrbit;
        return days;
    }

} // namespace

double spinSignForTilt(double axialTiltDegrees) {
    return axialTiltDegrees <= 90.0 ? 1.0 : -1.0;
}

SettledSpin settleSpin(const PlanetParams& params) {
    const OrbitSize size = orbitSize(params);

    // Tidal despinning, constant Q (Gladman et al. 1996): the spin changes linearly in time.
    const double starMassKilograms = params.starMass * kSunGravitationalParameter / kGravitationalConstant;
    const double planetMassKilograms = params.planetMass * kEarthGravitationalParameter / kGravitationalConstant;
    const double planetRadiusMeters = params.planetRadius * kEarthRadiusMeters;
    const double radiusSquared = planetRadiusMeters * planetRadiusMeters;
    const double momentOfInertia = kMomentOfInertiaFactor * planetMassKilograms * radiusSquared;
    const double axisMeters = size.semiMajorAxisMeters;
    const double axisCubed = axisMeters * axisMeters * axisMeters;
    const double spinChangeRate = 3.0 * kTidalLoveNumber * kGravitationalConstant * starMassKilograms * starMassKilograms
                                * radiusSquared * radiusSquared * planetRadiusMeters
                                / (kTidalQualityFactor * momentOfInertia * axisCubed * axisCubed);

    const double equilibriumPerOrbit = equilibriumSpinPerOrbit(params.eccentricity);
    const double initialSpin = spinSignForTilt(params.axialTilt) * kTwoPi / (params.rotationRate * kSecondsPerEarthDay);
    const double equilibriumSpin = equilibriumPerOrbit * size.meanMotionRadiansPerSecond;
    const double spinGap = std::fabs(initialSpin - equilibriumSpin);
    const double ageSpinChange = spinChangeRate * params.planetAge * kSecondsPerYear;

    SettledSpin spin;
    spin.settled = ageSpinChange >= spinGap;
    spin.orbitalPeriodSeconds = size.orbitalPeriodSeconds;
    spin.tidalSettlingTimeYears = spinGap / spinChangeRate / kSecondsPerYear;
    const double settledSpin = spin.settled ? equilibriumSpin
                                            : initialSpin + sign(equilibriumSpin - initialSpin) * ageSpinChange;
    // A settled planet takes the exact half-integer: equilibriumSpin / meanMotion is not exactly it
    // in doubles, and a 1:1 planet's zero solar rate depends on it.
    spin.siderealRotationsPerOrbit = spin.settled ? equilibriumPerOrbit
                                                  : std::fabs(settledSpin) / size.meanMotionRadiansPerSecond;
    if (!spin.settled) {
        const double tiltLine = std::min(params.axialTilt, 180.0 - params.axialTilt);
        spin.axialTiltDegrees = settledSpin >= 0.0 ? tiltLine : 180.0 - tiltLine;
    }
    const SpinDays days = spinDays(spin.orbitalPeriodSeconds, spin.siderealRotationsPerOrbit, spin.axialTiltDegrees);
    spin.solarDaysPerOrbit = days.solarDaysPerOrbit;
    spin.solarDaySeconds = days.solarDaySeconds;
    spin.siderealDaySeconds = days.siderealDaySeconds;
    return spin;
}

void applyActualSpin(PlanetOrbit& orbit, double siderealRotationsPerOrbit, double axialTiltDegrees) {
    constexpr int kEquationOfTimeSamples = 360;

    orbit.siderealRotationsPerOrbit = siderealRotationsPerOrbit;
    orbit.axialTiltDegrees = axialTiltDegrees;
    orbit.axialTiltRadians = axialTiltDegrees * kRadiansPerDegree;
    const SpinDays days = spinDays(orbit.orbitalPeriodSeconds, siderealRotationsPerOrbit, axialTiltDegrees);
    orbit.solarDaysPerOrbit = days.solarDaysPerOrbit;
    orbit.solarDaySeconds = days.solarDaySeconds;
    orbit.siderealDaySeconds = days.siderealDaySeconds;

    // The sun moves round the sky fastest at perihelion; the daily mean stands for a place's own day
    // only if days at that pace still number kMinimumSolarDaysPerYearForDailyMean a year.
    const double eccentricity = orbit.eccentricity;
    const double oneMinusSquared = 1.0 - eccentricity * eccentricity;
    const double perihelionSolarDaysPerYear = std::fabs(orbit.solarDaysPerOrbit) * oneMinusSquared
                                            * math::sqrt(oneMinusSquared)
                                            / ((1.0 + eccentricity) * (1.0 + eccentricity));
    orbit.dailyMeanIsLocal = perihelionSolarDaysPerYear >= kMinimumSolarDaysPerYearForDailyMean;

    double largest = 0.0;
    for (int sample = 0; sample < kEquationOfTimeSamples; ++sample) {
        const SunGeometry geometry = sunGeometryAt(orbit, static_cast<double>(sample) / kEquationOfTimeSamples);
        largest = std::max(largest, std::fabs(geometry.equationOfTime));
    }
    orbit.maxEquationOfTimeRadians = largest;
}

PlanetOrbit derivePlanetOrbit(const PlanetParams& params, const DerivedPlanetValues& derived,
                              const OrbitalAlignment& alignment) {
    const OrbitSize size = orbitSize(params);
    PlanetOrbit orbit;
    orbit.orbitalPeriodSeconds = size.orbitalPeriodSeconds;
    orbit.meanMotionRadiansPerSecond = size.meanMotionRadiansPerSecond;
    orbit.eccentricity = params.eccentricity;
    orbit.semiMajorAxisMeters = size.semiMajorAxisMeters;
    orbit.starRadiusMeters = params.starRadius * kSunRadiusMeters;
    orbit.solarConstant = derived.solarConstant;
    orbit.seasonAngleAtPerihelionRadians = alignment.seasonAngleAtPerihelionDegrees * kRadiansPerDegree;
    orbit.noonLongitudeAtPerihelionRadians = alignment.noonLongitudeAtPerihelionDegrees * kRadiansPerDegree;

    const SettledSpin spin = settleSpin(params);
    orbit.tidalSettlingTimeYears = spin.tidalSettlingTimeYears;
    applyActualSpin(orbit, spin.siderealRotationsPerOrbit, spin.axialTiltDegrees);
    buildSeasonProfiles(orbit);
    return orbit;
}

} // namespace worldgen
