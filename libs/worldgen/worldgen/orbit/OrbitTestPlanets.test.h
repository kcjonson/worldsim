#pragma once

// The planets of docs/technical/planet-orbit-and-rotation.md#11-worked-checks, shared by the orbit
// tests. The solar constant is 1361 W/m^2 wherever the spec quotes a value.

#include "worldgen/data/GeneratedWorld.h"
#include "worldgen/data/PlanetParams.h"
#include "worldgen/orbit/OrbitGeometry.h"
#include "worldgen/orbit/PlanetOrbit.h"
#include "worldgen/orbit/Season.h"

#include <utility>

namespace worldgen::orbit_test {

inline constexpr double kSolarConstant = 1361.0;
inline constexpr double kDegrees = orbit_geometry::kRadiansPerDegree;
inline constexpr double kHoursPerSecond = 1.0 / 3600.0;
inline constexpr double kDaysPerSecond = 1.0 / kSecondsPerEarthDay;

inline PlanetOrbit orbitFor(const PlanetParams& params, OrbitalAlignment alignment = {}) {
    DerivedPlanetValues derived = derive(params);
    derived.solarConstant = kSolarConstant;
    return derivePlanetOrbit(params, derived, alignment);
}

// The default planet with an eccentricity and a tilt, its spin from the tides.
inline PlanetParams earthParams(double eccentricity, double axialTilt = 23.44) {
    PlanetParams params;
    params.eccentricity = eccentricity;
    params.axialTilt = axialTilt;
    return params;
}

// "Spin given": the actual spin set directly, bypassing the tides. The season profiles stay those of
// the spin before; a test that reads seasons takes withSeasons.
inline PlanetOrbit withSpin(PlanetOrbit orbit, double siderealRotationsPerOrbit, double axialTiltDegrees) {
    applyActualSpin(orbit, siderealRotationsPerOrbit, axialTiltDegrees);
    return orbit;
}

inline PlanetOrbit withSeasons(PlanetOrbit orbit) {
    buildSeasonProfiles(orbit);
    return orbit;
}

inline PlanetOrbit withSiderealDay(PlanetOrbit orbit, double siderealDaySeconds, double axialTiltDegrees) {
    const double rotationsPerOrbit = orbit.orbitalPeriodSeconds / siderealDaySeconds;
    return withSpin(std::move(orbit), rotationsPerOrbit, axialTiltDegrees);
}

// An Earth turning once in 86164.0905 s, a 24 h solar day.
inline PlanetOrbit earthWithEarthDay(double eccentricity, double axialTilt = 23.44, OrbitalAlignment alignment = {}) {
    return withSiderealDay(orbitFor(earthParams(eccentricity, axialTilt), alignment), 86164.0905, axialTilt);
}

inline PlanetParams mercuryParams(double eccentricity) {
    PlanetParams params;
    params.semiMajorAxis = 0.387098;
    params.planetMass = 0.0553;
    params.planetRadius = 0.383;
    params.rotationRate = 1.0;
    params.eccentricity = eccentricity;
    return params;
}

inline PlanetParams synchronousParams(double eccentricity) {
    PlanetParams params;
    params.starMass = 0.3;
    params.starRadius = 0.3;
    params.semiMajorAxis = 0.1;
    params.rotationRate = 1.0;
    params.axialTilt = 23.4;
    params.eccentricity = eccentricity;
    params.planetAge = 4.5e9;
    return params;
}

inline PlanetParams venusParams() {
    PlanetParams params;
    params.semiMajorAxis = 0.723332;
    params.planetMass = 0.815;
    return params;
}

// The planets below are reused across the orbit tests, so each is derived once.

inline const PlanetOrbit& venusWithVenusDay() {
    static const PlanetOrbit orbit = withSiderealDay(orbitFor(venusParams()), 243.0185 * kSecondsPerEarthDay, 177.36);
    return orbit;
}

// Mercury's orbit with its 3:2 spin given. Derived young, before the tides settle it, so the derive
// builds a cheap full-day profile rather than the resonant one the given spin then replaces.
inline const PlanetOrbit& mercuryWithResonantSpin() {
    static const PlanetOrbit orbit = [] {
        PlanetParams params = mercuryParams(0.2056);
        params.axialTilt = 0.0;
        params.planetAge = 1.0e6;
        return withSpin(orbitFor(params), 1.5, 0.0);
    }();
    return orbit;
}

// Tidally settled 1:1, circular and at eccentricity 0.1, seasons built.
inline const PlanetOrbit& synchronousOrbit(double eccentricity) {
    static const PlanetOrbit circular = orbitFor(synchronousParams(0.0));
    static const PlanetOrbit eccentric = orbitFor(synchronousParams(0.1));
    return eccentricity == 0.0 ? circular : eccentric;
}

// The angle difference wrapped into (-pi, pi].
inline double angleBetween(double first, double second) {
    return orbit_geometry::wrap(first - second);
}

} // namespace worldgen::orbit_test
