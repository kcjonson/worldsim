#include "worldgen/orbit/SunPosition.h"

#include "worldgen/orbit/OrbitGeometry.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace worldgen {

namespace math = foundation::det_math;

namespace orbit_geometry {

double wrap(double angle) {
    double wrapped = angle - kTwoPi * std::floor((angle + kPi) / kTwoPi);
    if (wrapped <= -kPi) wrapped += kTwoPi;
    if (wrapped > kPi) wrapped -= kTwoPi;
    return wrapped;
}

double wrapPositive(double angle) {
    double wrapped = angle - kTwoPi * std::floor(angle / kTwoPi);
    if (wrapped >= kTwoPi) wrapped -= kTwoPi;
    if (wrapped < 0.0) wrapped += kTwoPi;
    return wrapped;
}

double frac(double value) {
    const double fraction = value - std::floor(value);
    // A value a hair below a whole number rounds up to 1 here; it is the same point of the cycle.
    return fraction >= 1.0 ? 0.0 : fraction;
}

double sign(double value) {
    return value >= 0.0 ? 1.0 : -1.0;
}

double arcCosine(double value) {
    const double clamped = std::clamp(value, -1.0, 1.0);
    return math::atan2(math::sqrt((1.0 - clamped) * (1.0 + clamped)), clamped);
}

double solveKepler(double meanAnomaly, double eccentricity) {
    double eccentricAnomaly = meanAnomaly + 0.85 * eccentricity * sign(meanAnomaly);
    // A fixed count keeps the cost and the bits the same for every input.
    for (int step = 0; step < 8; ++step) {
        eccentricAnomaly -= (eccentricAnomaly - eccentricity * math::sin(eccentricAnomaly) - meanAnomaly)
                          / (1.0 - eccentricity * math::cos(eccentricAnomaly));
    }
    return eccentricAnomaly;
}

double orbitCyclesAt(const PlanetOrbit& orbit, PlanetTime time) {
    return time.startOrbitFraction + time.secondsSinceStart / orbit.orbitalPeriodSeconds;
}

namespace {
    double rightAscension(double cosTilt, double angle) {
        return math::atan2(cosTilt * math::sin(angle), math::cos(angle));
    }
}

SunGeometry sunGeometryAt(const PlanetOrbit& orbit, double orbitCycles) {
    const double eccentricity = orbit.eccentricity;
    SunGeometry geometry;
    geometry.orbitFraction = frac(orbitCycles);
    const double meanAnomaly = wrap(kTwoPi * geometry.orbitFraction);
    const double eccentricAnomaly = solveKepler(meanAnomaly, eccentricity);
    const double halfEccentricAnomaly = 0.5 * eccentricAnomaly;
    const double trueAnomaly = 2.0 * math::atan2(math::sqrt(1.0 + eccentricity) * math::sin(halfEccentricAnomaly),
                                                 math::sqrt(1.0 - eccentricity) * math::cos(halfEccentricAnomaly));
    geometry.distanceRatio = 1.0 - eccentricity * math::cos(eccentricAnomaly);
    const double inverseDistanceRatio = (1.0 + eccentricity * math::cos(trueAnomaly)) / (1.0 - eccentricity * eccentricity);
    geometry.seasonAngle = wrap(trueAnomaly + orbit.seasonAngleAtPerihelionRadians);

    const double sinTilt = math::sin(orbit.axialTiltRadians);
    const double cosTilt = math::cos(orbit.axialTiltRadians);
    geometry.sinDeclination = std::clamp(sinTilt * math::sin(geometry.seasonAngle), -1.0, 1.0);
    geometry.cosDeclination = math::sqrt(std::max(0.0, 1.0 - geometry.sinDeclination * geometry.sinDeclination));
    geometry.declination = math::asin(geometry.sinDeclination);
    geometry.flux = orbit.solarConstant * inverseDistanceRatio * inverseDistanceRatio;

    const double sunRightAscension = rightAscension(cosTilt, geometry.seasonAngle);
    const double rotationCycles = orbit.siderealRotationsPerOrbit * orbitCycles;
    geometry.noonLongitude = wrap(orbit.noonLongitudeAtPerihelionRadians + sunRightAscension
                                  - rightAscension(cosTilt, orbit.seasonAngleAtPerihelionRadians)
                                  - kTwoPi * frac(rotationCycles));
    const double meanRightAscension = spinSignForTilt(orbit.axialTiltDegrees) * (kTwoPi * geometry.orbitFraction + orbit.seasonAngleAtPerihelionRadians);
    geometry.equationOfTime = wrap(meanRightAscension - sunRightAscension);
    geometry.sinThreshold = -orbit.starRadiusMeters / (geometry.distanceRatio * orbit.semiMajorAxisMeters);
    return geometry;
}

double sunriseHourAngle(double sinLatitude, double cosLatitude, double sinDeclination,
                        double cosDeclination, double sinThreshold) {
    const double numerator = sinThreshold - sinLatitude * sinDeclination;
    const double denominator = cosLatitude * cosDeclination;
    if (numerator >= denominator) return 0.0;
    if (numerator <= -denominator) return kPi;
    return arcCosine(numerator / denominator);
}

double arcAverage(double sunHeight, double sunSwing, double centre, double halfWidth, double daylight) {
    if (halfWidth == 0.0) return std::max(0.0, sunHeight + sunSwing * math::cos(centre));
    double total = 0.0;
    for (int turn = -1; turn <= 1; ++turn) {
        const double arcStart = std::max(centre - halfWidth, -daylight + kTwoPi * turn);
        const double arcEnd = std::min(centre + halfWidth, daylight + kTwoPi * turn);
        if (arcEnd > arcStart) total += sunHeight * (arcEnd - arcStart) + sunSwing * (math::sin(arcEnd) - math::sin(arcStart));
    }
    return total / (2.0 * halfWidth);
}

double sunSampleStepSeconds(const PlanetOrbit& orbit) {
    const double period = orbit.orbitalPeriodSeconds;
    return (orbit.solarDaysPerOrbit == 0.0 ? period : std::min(orbit.solarDaySeconds, period)) / 96.0;
}

double seasonArcHalfWidth(const PlanetOrbit& orbit) {
    return kPi * std::min(1.0, std::fabs(orbit.solarDaysPerOrbit) / 12.0);
}

double seasonSignalAt(const SunGeometry& geometry, double sinLatitude, double cosLatitude,
                      double hourAngle, double halfWidth) {
    const double sunHeight = sinLatitude * geometry.sinDeclination;
    const double sunSwing = cosLatitude * geometry.cosDeclination;
    const double daylight = sunriseHourAngle(sinLatitude, cosLatitude, geometry.sinDeclination,
                                             geometry.cosDeclination, 0.0);
    return geometry.flux * arcAverage(sunHeight, sunSwing, hourAngle, halfWidth, daylight);
}

namespace {

    struct PlaceAngles {
        double sinLatitude{};
        double cosLatitude{};
        double longitude{};
    };

    PlaceAngles placeAngles(LatLon place) {
        const double latitude = place.latDeg * kRadiansPerDegree;
        return {math::sin(latitude), math::cos(latitude), place.lonDeg * kRadiansPerDegree};
    }

    double elevationSine(const SunGeometry& geometry, const PlaceAngles& place, double hourAngle) {
        return std::clamp(place.sinLatitude * geometry.sinDeclination
                              + place.cosLatitude * geometry.cosDeclination * math::cos(hourAngle),
                          -1.0, 1.0);
    }

    double dailyMeanFromGeometry(const SunGeometry& geometry, const PlaceAngles& place) {
        const double geometricSunrise = sunriseHourAngle(place.sinLatitude, place.cosLatitude,
                                                         geometry.sinDeclination, geometry.cosDeclination, 0.0);
        return (geometry.flux / kPi)
             * (geometricSunrise * place.sinLatitude * geometry.sinDeclination
                + place.cosLatitude * geometry.cosDeclination * math::sin(geometricSunrise));
    }

    double localMeanTimeFraction(const PlanetOrbit& orbit, const SunGeometry& geometry, double hourAngle) {
        const double meanHourAngle = wrap(hourAngle - geometry.equationOfTime);
        return frac(sign(orbit.solarDaysPerOrbit) * meanHourAngle / kTwoPi + 0.5);
    }

    PlanetTime offsetTime(PlanetTime time, double seconds) {
        return {time.startOrbitFraction, time.secondsSinceStart + seconds};
    }

    // The time within [low, high] where value() crosses zero going up, by 50 halvings; the ends must
    // straddle it.
    template <typename Value>
    double bisectRising(Value&& value, double low, double high) {
        for (int step = 0; step < 50; ++step) {
            const double middle = 0.5 * (low + high);
            if (value(middle) < 0.0) {
                low = middle;
            } else {
                high = middle;
            }
        }
        return 0.5 * (low + high);
    }

} // namespace

std::vector<double> sunEventsInWindow(const PlanetOrbit& orbit, PlanetTime from, double windowSeconds,
                                      LatLon place, SunEventKind kind) {
    std::vector<double> events;
    // An infinite window would overflow the sample count.
    if (!(windowSeconds > 0.0) || !std::isfinite(windowSeconds)) return events;

    const PlaceAngles angles = placeAngles(place);
    const double period = orbit.orbitalPeriodSeconds;
    const double solarDaysPerOrbit = orbit.solarDaysPerOrbit;
    const auto geometryAt = [&](double offset) {
        return sunGeometryAt(orbit, orbitCyclesAt(orbit, offsetTime(from, offset)));
    };
    const auto eventValue = [&](double offset) {
        const SunGeometry geometry = geometryAt(offset);
        return elevationSine(geometry, angles, wrap(angles.longitude - geometry.noonLongitude)) - geometry.sinThreshold;
    };

    const double step = sunSampleStepSeconds(orbit);
    const auto sampleCount = static_cast<int64_t>(std::max(1.0, std::ceil(windowSeconds / step)));
    std::vector<double> sampleTimes;
    sampleTimes.reserve(static_cast<size_t>(sampleCount) + 1);
    for (int64_t index = 0; index <= sampleCount; ++index) {
        sampleTimes.push_back(windowSeconds * static_cast<double>(index) / static_cast<double>(sampleCount));
    }

    // The true noons and midnights are the day's elevation extremes, so with them among the samples
    // every sunrise and sunset is bracketed, however short the day or night.
    if (solarDaysPerOrbit != 0.0) {
        const double solarRate = kTwoPi * solarDaysPerOrbit / period;
        const double rateSign = sign(solarRate);
        const double bracketSeconds = std::min(orbit.maxEquationOfTimeRadians + 0.1, 0.9 * kPi) / std::fabs(solarRate);
        const double solarDay = orbit.solarDaySeconds;
        const SunGeometry startGeometry = geometryAt(0.0);
        const double startMeanTime = localMeanTimeFraction(
            orbit, startGeometry, wrap(angles.longitude - startGeometry.noonLongitude));
        const auto dayCount = static_cast<int64_t>(std::floor(windowSeconds / solarDay)) + 3;
        // Mean noon is local mean time 0.5 and mean midnight 0; true noon is where the hour angle
        // crosses 0, true midnight where it crosses pi.
        for (const double meanTimeOfEvent : {0.5, 0.0}) {
            const double hourAngleOfEvent = meanTimeOfEvent == 0.5 ? 0.0 : kPi;
            const double firstMean = frac(meanTimeOfEvent - startMeanTime) * solarDay - solarDay;
            const auto crossing = [&](double offset) {
                const SunGeometry geometry = geometryAt(offset);
                return rateSign * wrap(angles.longitude - geometry.noonLongitude - hourAngleOfEvent);
            };
            for (int64_t day = 0; day < dayCount; ++day) {
                const double mean = firstMean + solarDay * static_cast<double>(day);
                const double low = mean - bracketSeconds;
                const double high = mean + bracketSeconds;
                if (!(crossing(low) < 0.0 && crossing(high) > 0.0)) continue;
                const double extreme = bisectRising(crossing, low, high);
                if (extreme > 0.0 && extreme < windowSeconds) sampleTimes.push_back(extreme);
            }
        }
        std::sort(sampleTimes.begin(), sampleTimes.end());
    }

    double previousTime = sampleTimes.front();
    double previousValue = eventValue(previousTime);
    for (size_t index = 1; index < sampleTimes.size(); ++index) {
        const double time = sampleTimes[index];
        const double value = eventValue(time);
        const bool rises = previousValue < 0.0 && value >= 0.0;
        const bool sets = previousValue >= 0.0 && value < 0.0;
        if (kind == SunEventKind::Sunrise && rises) {
            events.push_back(bisectRising(eventValue, previousTime, time));
        } else if (kind == SunEventKind::Sunset && sets) {
            events.push_back(bisectRising([&](double offset) { return -eventValue(offset); }, previousTime, time));
        }
        previousTime = time;
        previousValue = value;
    }
    return events;
}

} // namespace orbit_geometry

using namespace orbit_geometry;

SunState sunAt(const PlanetOrbit& orbit, PlanetTime time, LatLon place) {
    const SunGeometry geometry = sunGeometryAt(orbit, orbitCyclesAt(orbit, time));
    const PlaceAngles angles = placeAngles(place);

    SunState state;
    state.orbitFraction = geometry.orbitFraction;
    state.seasonAngleRadians = geometry.seasonAngle;
    state.declinationRadians = geometry.declination;
    state.distanceRatio = geometry.distanceRatio;
    state.fluxWattsPerSquareMeter = geometry.flux;
    state.hourAngleRadians = wrap(angles.longitude - geometry.noonLongitude);
    state.equationOfTimeRadians = geometry.equationOfTime;
    state.localMeanTimeFraction = localMeanTimeFraction(orbit, geometry, state.hourAngleRadians);

    const double sinHourAngle = math::sin(state.hourAngleRadians);
    const double cosHourAngle = math::cos(state.hourAngleRadians);
    state.sunUp = elevationSine(geometry, angles, state.hourAngleRadians);
    state.sunEast = -geometry.cosDeclination * sinHourAngle;
    state.sunNorth = geometry.sinDeclination * angles.cosLatitude
                   - geometry.cosDeclination * angles.sinLatitude * cosHourAngle;
    state.elevationRadians = math::asin(state.sunUp);
    state.azimuthRadians = wrapPositive(math::atan2(state.sunEast, state.sunNorth));

    state.insolationWattsPerSquareMeter = geometry.flux * std::max(0.0, state.sunUp);
    state.dailyMeanInsolationWattsPerSquareMeter = dailyMeanFromGeometry(geometry, angles);
    state.sunriseHourAngleRadians = sunriseHourAngle(angles.sinLatitude, angles.cosLatitude, geometry.sinDeclination,
                                                     geometry.cosDeclination, geometry.sinThreshold);
    state.daylightFraction = state.sunriseHourAngleRadians / kPi;
    return state;
}

double meanInsolation(const PlanetOrbit& orbit, PlanetTime windowStart, double durationSeconds, LatLon place) {
    constexpr double kMaxInsolationSteps = 100000.0;
    const PlaceAngles angles = placeAngles(place);
    const double step = orbit.dailyMeanIsLocal ? orbit.orbitalPeriodSeconds / 360.0 : sunSampleStepSeconds(orbit);
    const auto sunlightAt = [&](double offset) {
        const SunGeometry geometry = sunGeometryAt(orbit, orbitCyclesAt(orbit, offsetTime(windowStart, offset)));
        if (orbit.dailyMeanIsLocal) return dailyMeanFromGeometry(geometry, angles);
        const double hourAngle = wrap(angles.longitude - geometry.noonLongitude);
        return geometry.flux * std::max(0.0, elevationSine(geometry, angles, hourAngle));
    };

    const double rawCount = std::ceil(durationSeconds / step);
    const auto stepCount = static_cast<int64_t>(std::isnan(rawCount) ? 1.0 : std::clamp(rawCount, 1.0, kMaxInsolationSteps));
    double sum = 0.5 * (sunlightAt(0.0) + sunlightAt(durationSeconds));
    for (int64_t index = 1; index < stepCount; ++index) {
        sum += sunlightAt(durationSeconds * static_cast<double>(index) / static_cast<double>(stepCount));
    }
    return sum / static_cast<double>(stepCount);
}

double orbitFractionAtSeasonAngle(const PlanetOrbit& orbit, double seasonAngleRadians) {
    const double eccentricity = orbit.eccentricity;
    const double halfTrueAnomaly = 0.5 * wrap(seasonAngleRadians - orbit.seasonAngleAtPerihelionRadians);
    const double eccentricAnomaly = 2.0 * math::atan2(math::sqrt(1.0 - eccentricity) * math::sin(halfTrueAnomaly),
                                                      math::sqrt(1.0 + eccentricity) * math::cos(halfTrueAnomaly));
    const double meanAnomaly = eccentricAnomaly - eccentricity * math::sin(eccentricAnomaly);
    return frac(meanAnomaly / kTwoPi);
}

std::optional<double> nextSunEvent(const PlanetOrbit& orbit, PlanetTime from, double windowSeconds,
                                   LatLon place, SunEventKind kind) {
    const std::vector<double> events = sunEventsInWindow(orbit, from, windowSeconds, place, kind);
    if (events.empty()) return std::nullopt;
    return events.front();
}

} // namespace worldgen
