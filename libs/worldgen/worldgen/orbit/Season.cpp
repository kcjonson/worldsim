#include "worldgen/orbit/Season.h"

#include "worldgen/orbit/OrbitGeometry.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <cmath>

namespace worldgen {

namespace math = foundation::det_math;
using namespace orbit_geometry;

namespace {

    constexpr int kFullDayOrbitSamples = 360;
    constexpr int kResonantTimeSamples = 720;
    constexpr int kSlowGridSamples = 96;
    constexpr double kPlaceProfileStepDegrees = 5.0;

    struct LatitudeAngles {
        double sinLatitude{};
        double cosLatitude{};
    };

    LatitudeAngles latitudeAngles(double latitudeDegrees) {
        const double latitude = latitudeDegrees * kRadiansPerDegree;
        return {math::sin(latitude), math::cos(latitude)};
    }

    void include(SeasonRange& range, double signal, bool first) {
        if (first) {
            range = {signal, signal};
            return;
        }
        range.leastSunlight = std::min(range.leastSunlight, signal);
        range.greatestSunlight = std::max(range.greatestSunlight, signal);
    }

    SeasonRange interpolate(const SeasonRange& low, const SeasonRange& high, double weight) {
        return {low.leastSunlight + (high.leastSunlight - low.leastSunlight) * weight,
                low.greatestSunlight + (high.greatestSunlight - low.greatestSunlight) * weight};
    }

    SeasonRange rangeAt(const PlanetOrbit& orbit, LatLon place) {
        if (orbit.placeSeasonProfile.empty()) {
            const double index = std::clamp(place.latDeg + 90.0, 0.0, static_cast<double>(kLatitudeProfileCount - 1));
            const int low = std::min(static_cast<int>(std::floor(index)), kLatitudeProfileCount - 2);
            return interpolate(orbit.latitudeSeasonProfile[low], orbit.latitudeSeasonProfile[low + 1], index - low);
        }
        const double latitudeIndex = std::clamp((place.latDeg + 90.0) / kPlaceProfileStepDegrees, 0.0,
                                                static_cast<double>(kPlaceProfileLatitudeCount - 1));
        const int latitudeLow = std::min(static_cast<int>(std::floor(latitudeIndex)), kPlaceProfileLatitudeCount - 2);
        const double longitudeIndex = (place.lonDeg - 360.0 * std::floor(place.lonDeg / 360.0)) / kPlaceProfileStepDegrees;
        const int longitudeLow = std::min(static_cast<int>(std::floor(longitudeIndex)), kPlaceProfileLongitudeCount - 1);
        const int longitudeHigh = (longitudeLow + 1) % kPlaceProfileLongitudeCount;
        const double longitudeWeight = longitudeIndex - longitudeLow;
        const auto entry = [&](int latitude, int longitude) {
            return orbit.placeSeasonProfile[static_cast<size_t>(latitude * kPlaceProfileLongitudeCount + longitude)];
        };
        const SeasonRange below = interpolate(entry(latitudeLow, longitudeLow), entry(latitudeLow, longitudeHigh), longitudeWeight);
        const SeasonRange above = interpolate(entry(latitudeLow + 1, longitudeLow), entry(latitudeLow + 1, longitudeHigh), longitudeWeight);
        return interpolate(below, above, latitudeIndex - latitudeLow);
    }

} // namespace

double planetAnnualMeanInsolation(const PlanetOrbit& orbit) {
    return orbit.solarConstant / (4.0 * math::sqrt(1.0 - orbit.eccentricity * orbit.eccentricity));
}

double seasonSignal(const PlanetOrbit& orbit, PlanetTime time, LatLon place) {
    const SunGeometry geometry = sunGeometryAt(orbit, orbitCyclesAt(orbit, time));
    const LatitudeAngles angles = latitudeAngles(place.latDeg);
    const double hourAngle = wrap(place.lonDeg * kRadiansPerDegree - geometry.noonLongitude);
    return seasonSignalAt(geometry, angles.sinLatitude, angles.cosLatitude, hourAngle, seasonArcHalfWidth(orbit));
}

SeasonState seasonAt(const PlanetOrbit& orbit, PlanetTime time, LatLon place) {
    const SeasonRange range = rangeAt(orbit, place);
    const double annualMean = planetAnnualMeanInsolation(orbit);
    const double width = range.greatestSunlight - range.leastSunlight;

    SeasonState state;
    state.swingFraction = width / annualMean;
    state.hasSeasonalSwing = state.swingFraction >= kSeasonSwingThreshold;
    if (width < kSeasonFlatFraction * annualMean) return state;

    const double now = seasonSignal(orbit, time, place);
    const PlanetTime laterTime{time.startOrbitFraction, time.secondsSinceStart + orbit.orbitalPeriodSeconds / 720.0};
    const double later = seasonSignal(orbit, laterTime, place);
    const double level = std::clamp(2.0 * (now - range.leastSunlight) / width - 1.0, -1.0, 1.0);
    const double fromPeak = arcCosine(level);
    state.phaseRadians = later > now ? wrapPositive(kHalfPi - fromPeak) : kHalfPi + fromPeak;
    return state;
}

SeasonProfileBuild buildSeasonProfiles(PlanetOrbit& orbit) {
    SeasonProfileBuild build;
    orbit.placeSeasonProfile.clear();
    orbit.latitudeSeasonProfile = {};
    const double solarDaysPerOrbit = orbit.solarDaysPerOrbit;
    const double halfWidth = seasonArcHalfWidth(orbit);

    std::array<LatitudeAngles, kLatitudeProfileCount> wholeDegrees{};
    for (int latitude = 0; latitude < kLatitudeProfileCount; ++latitude) {
        wholeDegrees[latitude] = latitudeAngles(static_cast<double>(latitude - 90));
    }

    if (std::fabs(solarDaysPerOrbit) >= 12.0) {
        // The arc is the whole day, so the signal is the same round each circle of latitude.
        build.kind = SeasonProfileKind::FullDay;
        for (int sample = 0; sample < kFullDayOrbitSamples; ++sample) {
            const SunGeometry geometry = sunGeometryAt(orbit, static_cast<double>(sample) / kFullDayOrbitSamples);
            for (int latitude = 0; latitude < kLatitudeProfileCount; ++latitude) {
                const double signal = seasonSignalAt(geometry, wholeDegrees[latitude].sinLatitude,
                                                     wholeDegrees[latitude].cosLatitude, 0.0, halfWidth);
                include(orbit.latitudeSeasonProfile[latitude], signal, sample == 0);
                ++build.signalEvaluations;
            }
        }
    } else if (2.0 * solarDaysPerOrbit == std::floor(2.0 * solarDaysPerOrbit)) {
        // Day and year repeat together every year (a whole solar rate) or every two (a half), and
        // each longitude has its own cycle.
        build.kind = SeasonProfileKind::Resonant;
        const double repeatOrbits = solarDaysPerOrbit == std::floor(solarDaysPerOrbit) ? 1.0 : 2.0;
        orbit.placeSeasonProfile.resize(static_cast<size_t>(kPlaceProfileLatitudeCount * kPlaceProfileLongitudeCount));
        std::array<LatitudeAngles, kPlaceProfileLatitudeCount> rows{};
        for (int latitude = 0; latitude < kPlaceProfileLatitudeCount; ++latitude) {
            rows[latitude] = latitudeAngles(-90.0 + kPlaceProfileStepDegrees * latitude);
        }
        for (int sample = 0; sample < kResonantTimeSamples; ++sample) {
            const SunGeometry geometry = sunGeometryAt(orbit, repeatOrbits * sample / kResonantTimeSamples);
            for (int longitude = 0; longitude < kPlaceProfileLongitudeCount; ++longitude) {
                const double hourAngle = wrap(kPlaceProfileStepDegrees * longitude * kRadiansPerDegree - geometry.noonLongitude);
                for (int latitude = 0; latitude < kPlaceProfileLatitudeCount; ++latitude) {
                    const double signal = seasonSignalAt(geometry, rows[latitude].sinLatitude, rows[latitude].cosLatitude,
                                                         hourAngle, halfWidth);
                    include(orbit.placeSeasonProfile[static_cast<size_t>(latitude * kPlaceProfileLongitudeCount + longitude)],
                            signal, sample == 0);
                    ++build.signalEvaluations;
                }
            }
        }
    } else {
        // Day and year never repeat together, so over time every longitude meets every hour angle at
        // every point of the orbit.
        build.kind = SeasonProfileKind::Slow;
        for (int sample = 0; sample < kSlowGridSamples; ++sample) {
            const SunGeometry geometry = sunGeometryAt(orbit, static_cast<double>(sample) / kSlowGridSamples);
            for (int hourStep = 0; hourStep < kSlowGridSamples; ++hourStep) {
                const double centre = wrap(kTwoPi * hourStep / kSlowGridSamples);
                for (int latitude = 0; latitude < kLatitudeProfileCount; ++latitude) {
                    const double signal = seasonSignalAt(geometry, wholeDegrees[latitude].sinLatitude,
                                                         wholeDegrees[latitude].cosLatitude, centre, halfWidth);
                    include(orbit.latitudeSeasonProfile[latitude], signal, sample == 0 && hourStep == 0);
                    ++build.signalEvaluations;
                }
            }
        }
    }

    const double annualMean = planetAnnualMeanInsolation(orbit);
    const auto swings = [annualMean](const SeasonRange& range) {
        return (range.greatestSunlight - range.leastSunlight) / annualMean >= kSeasonSwingThreshold;
    };
    orbit.hasSeasons = orbit.placeSeasonProfile.empty()
                         ? std::any_of(orbit.latitudeSeasonProfile.begin(), orbit.latitudeSeasonProfile.end(), swings)
                         : std::any_of(orbit.placeSeasonProfile.begin(), orbit.placeSeasonProfile.end(), swings);
    return build;
}

} // namespace worldgen
