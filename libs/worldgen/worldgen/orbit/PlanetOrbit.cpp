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

void applyActualSpin(PlanetOrbit& orbit, double siderealRotationsPerOrbit, double axialTiltDegrees) {
    constexpr double kInfinity = std::numeric_limits<double>::infinity();
    constexpr int kEquationOfTimeSamples = 360;

    orbit.siderealRotationsPerOrbit = siderealRotationsPerOrbit;
    orbit.axialTiltDegrees = axialTiltDegrees;
    orbit.axialTiltRadians = axialTiltDegrees * kRadiansPerDegree;
    orbit.solarDaysPerOrbit = siderealRotationsPerOrbit - spinSign(orbit);

    const double period = orbit.orbitalPeriodSeconds;
    orbit.solarDaySeconds = orbit.solarDaysPerOrbit == 0.0 ? kInfinity : period / std::fabs(orbit.solarDaysPerOrbit);
    orbit.siderealDaySeconds = siderealRotationsPerOrbit == 0.0 ? kInfinity : period / siderealRotationsPerOrbit;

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

    buildSeasonProfiles(orbit);
}

PlanetOrbit derivePlanetOrbit(const PlanetParams& params, const DerivedPlanetValues& derived,
                              const OrbitalAlignment& alignment) {
    PlanetOrbit orbit;
    const double gravitationalParameter =
        kSunGravitationalParameter
        * (params.starMass + params.planetMass * kEarthGravitationalParameter / kSunGravitationalParameter);
    const double semiMajorAxisMeters = params.semiMajorAxis * kAstronomicalUnitMeters;
    orbit.orbitalPeriodSeconds =
        kTwoPi * math::sqrt(semiMajorAxisMeters * semiMajorAxisMeters * semiMajorAxisMeters / gravitationalParameter);
    orbit.meanMotionRadiansPerSecond = kTwoPi / orbit.orbitalPeriodSeconds;
    orbit.eccentricity = params.eccentricity;
    orbit.semiMajorAxisMeters = semiMajorAxisMeters;
    orbit.starRadiusMeters = params.starRadius * kSunRadiusMeters;
    orbit.solarConstant = derived.solarConstant;
    orbit.seasonAngleAtPerihelionRadians = alignment.seasonAngleAtPerihelionDegrees * kRadiansPerDegree;
    orbit.noonLongitudeAtPerihelionRadians = alignment.noonLongitudeAtPerihelionDegrees * kRadiansPerDegree;

    // Tidal despinning, constant Q (Gladman et al. 1996): the spin changes linearly in time.
    const double starMassKilograms = params.starMass * kSunGravitationalParameter / kGravitationalConstant;
    const double planetMassKilograms = params.planetMass * kEarthGravitationalParameter / kGravitationalConstant;
    const double planetRadiusMeters = params.planetRadius * kEarthRadiusMeters;
    const double radiusSquared = planetRadiusMeters * planetRadiusMeters;
    const double momentOfInertia = kMomentOfInertiaFactor * planetMassKilograms * radiusSquared;
    const double axisCubed = semiMajorAxisMeters * semiMajorAxisMeters * semiMajorAxisMeters;
    const double spinChangeRate = 3.0 * kTidalLoveNumber * kGravitationalConstant * starMassKilograms * starMassKilograms
                                * radiusSquared * radiusSquared * planetRadiusMeters
                                / (kTidalQualityFactor * momentOfInertia * axisCubed * axisCubed);

    const double equilibriumPerOrbit = equilibriumSpinPerOrbit(params.eccentricity);
    const double initialSpinSign = params.axialTilt <= 90.0 ? 1.0 : -1.0;
    const double initialSpin = initialSpinSign * kTwoPi / (params.rotationRate * kSecondsPerEarthDay);
    const double equilibriumSpin = equilibriumPerOrbit * orbit.meanMotionRadiansPerSecond;
    const double spinGap = std::fabs(initialSpin - equilibriumSpin);
    const double ageSpinChange = spinChangeRate * params.planetAge * kSecondsPerYear;
    const bool settled = ageSpinChange >= spinGap;
    const double settledSpin = settled ? equilibriumSpin
                                       : initialSpin + sign(equilibriumSpin - initialSpin) * ageSpinChange;
    orbit.tidalSettlingTimeYears = spinGap / spinChangeRate / kSecondsPerYear;

    // A settled planet takes the exact half-integer: equilibriumSpin / meanMotion is not exactly it
    // in doubles, and a 1:1 planet's zero solar rate depends on it.
    const double rotationsPerOrbit = settled ? equilibriumPerOrbit : std::fabs(settledSpin) / orbit.meanMotionRadiansPerSecond;
    double tiltDegrees = 0.0;
    if (!settled) {
        const double tiltLine = std::min(params.axialTilt, 180.0 - params.axialTilt);
        tiltDegrees = settledSpin >= 0.0 ? tiltLine : 180.0 - tiltLine;
    }
    applyActualSpin(orbit, rotationsPerOrbit, tiltDegrees);
    return orbit;
}

} // namespace worldgen
