#pragma once

// Biome - re-exports worldgen::Biome as the engine's canonical biome type.
// worldgen::Biome is the single definition; this header is the engine's include seam.

#include <worldgen/data/Biome.h>

namespace world {

using Biome = ::worldgen::Biome;

// Re-export helpers so existing call sites don't need to change.
using ::worldgen::biomeToString;
using ::worldgen::isWater;

/// Biome water: ocean, lake, and both wetlands. A river or a pond is water in any biome, and not by this.
[[nodiscard]] inline bool isBiomeWater(Biome biome) {
    return isWater(biome) || biome == Biome::TemperateWetland || biome == Biome::TropicalWetland;
}

} // namespace world
