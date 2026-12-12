#pragma once

// The planet's year, its actual spin and tilt after tides, its solar day, and its season
// profiles, derived from the stored planet data. docs/technical/planet-orbit-and-rotation.md is
// the contract; every function in worldgen/orbit/ is a pure function on det_math.

#include "worldgen/data/PlanetParams.h"

#include <array>
#include <vector>

namespace worldgen {

struct OrbitalAlignment;

struct SeasonRange {
    double leastSunlight{};    // W/m^2, the lowest season signal over the profile's span
    double greatestSunlight{}; // W/m^2, the highest
};

inline constexpr int kLatitudeProfileCount = 181;      // whole degrees, -90 to 90
inline constexpr int kPlaceProfileLatitudeCount = 37;  // every 5 degrees, -90 to 90
inline constexpr int kPlaceProfileLongitudeCount = 72; // every 5 degrees, 0 to 355

// A planet whose sun goes round the sky at least this many times a year at perihelion's pace has a
// daily mean that stands for each place's own day (section 7).
inline constexpr double kMinimumSolarDaysPerYearForDailyMean = 30.0;

// Derived on load from stored data; never serialized.
struct PlanetOrbit {
    double orbitalPeriodSeconds{};
    double meanMotionRadiansPerSecond{};
    double eccentricity{};
    double semiMajorAxisMeters{};
    double starRadiusMeters{};
    double solarConstant{};                     // W/m^2 at the semi-major axis
    double seasonAngleAtPerihelionRadians{};
    double noonLongitudeAtPerihelionRadians{};
    double axialTiltRadians{};                  // actual, after tides
    double axialTiltDegrees{};                  // actual; spinSign is decided on this
    double siderealRotationsPerOrbit{};         // actual, >= 0
    double solarDaysPerOrbit{};                 // signed; 0 means the sun stands still
    double siderealDaySeconds{};                // +infinity when siderealRotationsPerOrbit == 0; display only
    double solarDaySeconds{};                   // +infinity when solarDaysPerOrbit == 0; display only
    double maxEquationOfTimeRadians{};          // largest |equation of time| over the year; brackets true noon
    double tidalSettlingTimeYears{};            // how long the tides need; settled when <= planetAge
    bool dailyMeanIsLocal{};                    // section 7
    bool hasSeasons{};                          // some place's swing reaches kSeasonSwingThreshold
    std::array<SeasonRange, kLatitudeProfileCount> latitudeSeasonProfile{}; // the full-day and slow cases
    std::vector<SeasonRange> placeSeasonProfile;  // latitude-major, 37 x 72; the resonant case only, else empty
};

PlanetOrbit derivePlanetOrbit(const PlanetParams& params, const DerivedPlanetValues& derived,
                              const OrbitalAlignment& alignment);

// Sets the actual spin and tilt and everything that follows from them: the solar rate and day,
// dailyMeanIsLocal, the largest equation of time, and the season profiles. derivePlanetOrbit ends
// here with the spin the tides leave; a caller that gives the spin itself (a test) calls it directly.
void applyActualSpin(PlanetOrbit& orbit, double siderealRotationsPerOrbit, double axialTiltDegrees);

// Hut's pseudo-synchronous spin in turns per orbit; it only picks the resonance.
double pseudoSynchronousSpinPerOrbit(double eccentricity);

// The half-integer nearest the pseudo-synchronous spin, never below 1.
double equilibriumSpinPerOrbit(double eccentricity);

} // namespace worldgen
