#pragma once

// The noise that bends a biome's edge and the shore of its water. The globe's ground (world/globe) reads it.

#include "world/Biome.h"
#include "world/generation/NoiseFieldSeed.h"

#include <array>
#include <cstdint>

namespace world {

	struct BiomeEdgeOctave {
		int32_t wavelengthM = 0;
		float	amplitude = 0.0F; ///< in biome weight
	};

	/// Across a planet blend band (500 m each side of a cell edge) a biome's weight changes 0.001 a
	/// meter, so a weight difference changes 0.002 and a unit of noise difference moves the boundary
	/// about amplitude / 0.002 m: tens of meters at 200 m, a few at 12 m.
	inline constexpr std::array<BiomeEdgeOctave, 2> kBiomeEdgeCoarseOctaves = {{{200, 0.23F}, {50, 0.06F}}};
	inline constexpr BiomeEdgeOctave				kBiomeEdgeFineOctave = {12, 0.02F};
	/// The ecotone: the octave that decides a land pair whose edge scores lie within its amplitude, so
	/// islands and bays of 3 to 10 m stand off the edge. Each biome has its own wave of it
	/// (BiomeContest.cpp). A finer octave adds no islands, only fragments of a metre or two.
	inline constexpr BiomeEdgeOctave kEcotoneOctave = {8, 0.08F};

	/// Each biome has its own field for each octave, numbered from the coarsest.
	inline constexpr int32_t biomeEdgeField(Biome biome, int32_t octave) {
		return static_cast<int32_t>(biome) * 8 + octave;
	}
	inline uint32_t biomeEdgeSeed(uint64_t worldSeed, int32_t field) {
		return noiseFieldSeed(0xB10E0001U, worldSeed, field);
	}

	/// The shore of biome water wanders by a fine bank term plus a low-frequency shore term, two single
	/// waves added to its one distance, each scaled here.
	inline constexpr int64_t kBankNoiseAmpMm = 250;
	inline constexpr double	 kBankNoiseWavelengthM = 6.0;
	inline constexpr int64_t kShoreLowAmpMm = 1200;
	inline constexpr double	 kShoreLowWavelengthM = 26.0;

} // namespace world
