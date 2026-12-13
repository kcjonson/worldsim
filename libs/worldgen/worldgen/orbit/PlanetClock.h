#pragma once

// The game clock's day count from the planet's mean solar time, and where planet time 0 falls at
// the first landing (docs/technical/planet-orbit-and-rotation.md#10-the-clock-and-the-first-landing).

#include "worldgen/data/LatLon.h"
#include "worldgen/orbit/PlanetOrbit.h"
#include "worldgen/orbit/SunPosition.h"

#include <cstdint>
#include <optional>

namespace worldgen {

inline constexpr double kMorningClockSeconds = 21600.0; // 06:00

struct ClockStart {
    PlanetTime planetTimeOrigin;        // the orbital position at planet time 0, after the snap
    double clockSecondsAtStart{};       // game seconds since the time zone's mean midnight at planet time 0
    double timeZoneLongitudeDegrees{};  // the first landing site's longitude
};

struct ClockReading {
    int64_t dayNumber{};                // 1 = the landing day
    double secondsSinceMidnight{};      // game seconds; grows without bound when the solar rate is 0
};

// A reading within this of a boundary is on it: planet time plus the clock offset loses its last bits, so a clock
// moved to 07:00 would otherwise read 06:59:59.99999.
inline constexpr double kClockRoundingSeconds = 1e-6;

// How far back from the landing site's longest day a game starts, as a fraction of the year.
inline constexpr double kLandingYearFractionBeforeLongestDay = 0.2;

// The orbit fraction, in [0, 1), of the longest day at a latitude: the solstice of its own hemisphere, the
// northern one on the equator, where the days are all about as long. None on a planet with no tilt, whose days
// are all as long as each other.
std::optional<double> longestDayOrbitFraction(const PlanetOrbit& orbit, double latitudeDegrees);

// Where a landing starts in the year until the landing screen has its orbital position slider: the site's
// longest day, then kLandingYearFractionBeforeLongestDay of the year back, in [0, 1). The start of the year,
// 0, on a planet with no tilt.
double landingOrbitFraction(const PlanetOrbit& orbit, LatLon landingSite);

ClockStart startClock(const PlanetOrbit& orbit, double sliderOrbitFraction, LatLon landingSite);
ClockReading readClock(const PlanetOrbit& orbit, const ClockStart& clockStart, double secondsSinceStart);

} // namespace worldgen
