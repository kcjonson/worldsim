#pragma once

// Where the sun is, and how much sunlight arrives, at any place and planet time
// (docs/technical/planet-orbit-and-rotation.md, sections 5 to 7).

#include "worldgen/data/LatLon.h"
#include "worldgen/orbit/PlanetOrbit.h"

#include <optional>

namespace worldgen {

struct PlanetTime {
    double startOrbitFraction{};  // orbit cycles from the reference perihelion at planet time 0; [0, 1)
                                  // from the slider, may fall just below 0 or reach 1 or more after the
                                  // sunrise snap; never wrapped
    double secondsSinceStart{};   // planet time, game seconds
};

struct SunState {
    double orbitFraction{};                 // [0, 1), 0 = perihelion
    double seasonAngleRadians{};            // astronomical; 0 = the sun crossing the equator heading north
    double declinationRadians{};
    double distanceRatio{};                 // r / semi-major axis
    double fluxWattsPerSquareMeter{};       // at the planet's current distance
    double hourAngleRadians{};              // true sun; 0 = local noon, > 0 = afternoon
    double equationOfTimeRadians{};         // apparent minus mean
    double localMeanTimeFraction{};         // [0, 1), 0 = mean midnight
    double elevationRadians{};              // geometric centre of the star
    double azimuthRadians{};                // [0, 2 pi), from north, clockwise
    double sunEast{}, sunNorth{}, sunUp{};  // unit vector toward the star, local east-north-up
    double insolationWattsPerSquareMeter{}; // instantaneous, top of the atmosphere
    double dailyMeanInsolationWattsPerSquareMeter{}; // zonal daily mean at this latitude
    double sunriseHourAngleRadians{};       // to the top of the star's disk; 0 polar night, pi polar day
    double daylightFraction{};              // sunriseHourAngleRadians / pi
};

SunState sunAt(const PlanetOrbit& orbit, PlanetTime time, LatLon place);

// The time mean of the top-of-atmosphere sunlight over a window (section 7).
double meanInsolation(const PlanetOrbit& orbit, PlanetTime windowStart, double durationSeconds, LatLon place);

// The orbit fraction, in [0, 1), at which the sun stands at a season angle.
double orbitFractionAtSeasonAngle(const PlanetOrbit& orbit, double seasonAngleRadians);

enum class SunEventKind { Sunrise, Sunset };

// The first event of the kind after `from` within windowSeconds, as seconds after from.secondsSinceStart.
std::optional<double> nextSunEvent(const PlanetOrbit& orbit, PlanetTime from, double windowSeconds,
                                   LatLon place, SunEventKind kind);

} // namespace worldgen
