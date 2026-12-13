#pragma once

#include "worldgen/data/Biome.h"
#include "worldgen/data/PlanetParams.h"
#include "worldgen/data/WorldData.h"
#include "worldgen/grid/SphereGrid.h"
#include "worldgen/orbit/PlanetOrbit.h"

#include <random/SplitMix64.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace worldgen::tectonics {
struct TectonicHistory;
}

namespace worldgen {

// Per-plate metadata built by CrustStage from TectonicHistory.
struct PlateInfo {
    Vec3d  eulerPole{};       // unit vector (rotation pole)
    float  angularSpeed{};    // radians per million years
    bool   isContinental{};
};

// Where the orbit's perihelion falls in the planet's seasons and its day, drawn
// from the seed (docs/technical/planet-orbit-and-rotation.md#where-the-orbital-alignment-lives).
// Generated data, stored in the planet file, so a later change to the draw never
// moves an existing planet's seasons.
struct OrbitalAlignment {
    double seasonAngleAtPerihelionDegrees{};   // [0, 360)
    double noonLongitudeAtPerihelionDegrees{}; // [0, 360), at the reference perihelion (orbitCycles 0)
};

inline constexpr uint64_t kOrbitalAlignmentStream = 0x4F52424954ULL; // "ORBIT", far above every stage index

// The top 53 bits of each stream make the double exact, so the draw is the same
// bits on every platform; the two values come from independent streams.
inline OrbitalAlignment drawOrbitalAlignment(uint64_t planetSeed) {
    constexpr double kTwoToMinus53 = 0x1.0p-53;
    const auto turnFraction = [planetSeed](uint64_t stream) {
        return static_cast<double>(foundation::deriveSeed(planetSeed, stream) >> 11) * kTwoToMinus53;
    };
    OrbitalAlignment alignment;
    alignment.seasonAngleAtPerihelionDegrees   = turnFraction(kOrbitalAlignmentStream) * 360.0;
    alignment.noonLongitudeAtPerihelionDegrees = turnFraction(kOrbitalAlignmentStream + 1) * 360.0;
    return alignment;
}

// High-level statistics computed after all stages complete.
struct WorldSummary {
    float landFraction{};
    std::array<uint32_t, static_cast<size_t>(Biome::Count)> biomeHistogram{};
    float meanTemperatureC{};
    uint32_t riverTileCount{};
    float habitability{}; // heuristic 0..1
};

// The complete output of a generation run.
//
// Snapshot immutability contract:
//   validFields is the sole authority for which arrays a snapshot reader may
//   read. Once a field is marked valid its array MUST NOT be rewritten while
//   that bit is set; stages only write the arrays for fields they introduce.
//
//   Exception — the optional ice->climate feedback re-runs the temperature-
//   dependent tail a second time to rewrite those climate-tail arrays in place.
//   The tail is the contiguous stage range Atmosphere, Precipitation, Ocean,
//   Biome, Snow, Glacier, so the rewritten fields include the ocean fields
//   (WaterDepth, the ocean flag): OceanStage runs inside the tail, and waterDepth
//   is co-owned with PrecipitationStage's lakes, which do shift under the colder
//   feedback climate. To stay within the contract the pipeline first CLEARS those
//   fields' validFields bits (and publishes a snapshot) so readers skip the arrays
//   while they are mid-rewrite; each pass-2 stage re-sets its bit as it finishes,
//   so no valid array is ever observed being overwritten. Only the pre-tail fields
//   (tectonics, crust, terrain, erosion, sea-level selection) are written exactly
//   once and stay valid and immutable across both passes.
struct GeneratedWorld {
    PlanetParams         params;
    DerivedPlanetValues  derived;
    OrbitalAlignment     orbitalAlignment; // drawn from the seed before any stage runs; stored
    PlanetOrbit          orbit;            // built beside derived at generation and on load; not stored
    // Shared so snapshots share the immutable grid object.
    std::shared_ptr<const SphereGrid> grid;
    WorldData            data;
    float                seaLevelMeters{};
    std::vector<PlateInfo> plates;
    WorldSummary         summary;
    uint32_t             validFields{};  // WorldField bits
    uint64_t             worldHash{};

    // Coarse tectonic-history product. Set by TectonicHistoryStage, consumed by
    // CrustStage. Non-serialized: PlanetIO does not persist it; the pipeline
    // regenerates it on each run.
    std::shared_ptr<const tectonics::TectonicHistory> tectonicHistory;
};

// The one place a world's derived values and orbit are built from its params and
// orbital alignment, so every world, generated, loaded or hand-built in a test, has
// its orbit before any stage reads it (the climate stages read its spin).
inline void setPlanet(GeneratedWorld& world, const PlanetParams& params, const OrbitalAlignment& alignment) {
    world.params           = params;
    world.derived          = derive(params);
    world.orbitalAlignment = alignment;
    world.orbit            = derivePlanetOrbit(params, world.derived, alignment);
}

// A new planet, its alignment drawn from its seed.
inline void setPlanet(GeneratedWorld& world, const PlanetParams& params) {
    setPlanet(world, params, drawOrbitalAlignment(params.seed));
}

} // namespace worldgen
