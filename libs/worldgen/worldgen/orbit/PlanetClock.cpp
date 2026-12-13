#include "worldgen/orbit/PlanetClock.h"

#include "worldgen/orbit/OrbitGeometry.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace worldgen {

using namespace orbit_geometry;

ClockStart startClock(const PlanetOrbit& orbit, double sliderOrbitFraction, LatLon landingSite) {
    ClockStart start;
    start.timeZoneLongitudeDegrees = landingSite.lonDeg;
    start.planetTimeOrigin = {sliderOrbitFraction, 0.0};

    // Only a planet whose snap is under 1/60 of the year snaps; anywhere else it would move the season.
    if (orbit.dailyMeanIsLocal) {
        const double solarDay = orbit.solarDaySeconds;
        const double halfDay = 0.5 * solarDay;
        const std::vector<double> sunrises = sunEventsInWindow(
            orbit, {sliderOrbitFraction, -halfDay}, solarDay, landingSite, SunEventKind::Sunrise);
        std::optional<double> nearest;
        for (const double event : sunrises) {
            const double offset = event - halfDay;
            if (!nearest || std::fabs(offset) < std::fabs(*nearest)) nearest = offset;
        }
        if (!nearest) {
            // Polar day or night: the nearest moment the zone's clock reads the morning hour, which the
            // mean time reaches at exactly the solar rate.
            const double morningClockSeconds = std::min(kMorningClockSeconds, solarDay / 4.0);
            const double clockNow = sunAt(orbit, start.planetTimeOrigin, landingSite).localMeanTimeFraction * solarDay;
            const double gap = morningClockSeconds - clockNow;
            nearest = gap - solarDay * std::floor(gap / solarDay + 0.5);
        }
        // Not wrapped: a sunrise just before the reference perihelion starts below 0.
        start.planetTimeOrigin.startOrbitFraction = sliderOrbitFraction + *nearest / orbit.orbitalPeriodSeconds;
    }

    if (orbit.solarDaysPerOrbit == 0.0) {
        start.clockSecondsAtStart = kMorningClockSeconds;
    } else {
        start.clockSecondsAtStart =
            sunAt(orbit, start.planetTimeOrigin, landingSite).localMeanTimeFraction * orbit.solarDaySeconds;
    }
    return start;
}

ClockReading readClock(const PlanetOrbit& orbit, const ClockStart& clockStart, double secondsSinceStart) {
    const double clockSeconds = clockStart.clockSecondsAtStart + secondsSinceStart;
    if (orbit.solarDaysPerOrbit == 0.0) return {1, clockSeconds};
    const double solarDay = orbit.solarDaySeconds;
    const double secondsSinceMidnight = std::fmod(clockSeconds, solarDay);
    return {1 + static_cast<int64_t>(std::llround((clockSeconds - secondsSinceMidnight) / solarDay)), secondsSinceMidnight};
}

} // namespace worldgen
