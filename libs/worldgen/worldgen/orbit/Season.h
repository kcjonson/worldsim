#pragma once

// A place's season, read from its own cycle of sunlight (docs/technical/planet-orbit-and-rotation.md#9-seasons).
// Data only: a phase, a swing, and whether the swing counts. Seasons have no names.

#include "worldgen/data/LatLon.h"
#include "worldgen/orbit/PlanetOrbit.h"
#include "worldgen/orbit/SunPosition.h"

#include <cstdint>

namespace worldgen {

inline constexpr double kSeasonSwingThreshold = 0.2;
inline constexpr double kSeasonFlatFraction = 1e-9;

struct SeasonState {
    double phaseRadians{};               // [0, 2 pi): pi/2 = this place's sunlight peak, 3 pi/2 its low
    double swingFraction{};              // (greatest - least) / planet annual mean
    bool hasSeasonalSwing{};             // swingFraction reaches kSeasonSwingThreshold
};

SeasonState seasonAt(const PlanetOrbit& orbit, PlanetTime time, LatLon place);

// The season signal: the place's sunlight averaged over a window centred on the instant, in closed
// form over the hour angles the window sweeps. W/m^2.
double seasonSignal(const PlanetOrbit& orbit, PlanetTime time, LatLon place);

// The planet's whole-year annual mean sunlight, the measure a swing is taken against.
double planetAnnualMeanInsolation(const PlanetOrbit& orbit);

enum class SeasonProfileKind { FullDay, Resonant, Slow };

struct SeasonProfileBuild {
    SeasonProfileKind kind{};
    int64_t signalEvaluations{};
};

// Fills the orbit's season profile the way its solar rate calls for, and hasSeasons. applyActualSpin
// calls it; the count it returns is the fixed cost section 9 gives each way.
SeasonProfileBuild buildSeasonProfiles(PlanetOrbit& orbit);

} // namespace worldgen
