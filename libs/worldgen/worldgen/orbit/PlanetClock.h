#pragma once

// The game clock's day count from the planet's mean solar time, and where planet time 0 falls at
// the first landing (docs/technical/planet-orbit-and-rotation.md#10-the-clock-and-the-first-landing).

#include "worldgen/data/LatLon.h"
#include "worldgen/orbit/PlanetOrbit.h"
#include "worldgen/orbit/SunPosition.h"

#include <cstdint>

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

ClockStart startClock(const PlanetOrbit& orbit, double sliderOrbitFraction, LatLon landingSite);
ClockReading readClock(const PlanetOrbit& orbit, const ClockStart& clockStart, double secondsSinceStart);

} // namespace worldgen
