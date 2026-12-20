#pragma once

// SyntheticWorldSampler - a flat map built from a few parameters, for tests and the headless sim.
// One biome on level ground everywhere, and optionally one pond blob. The pond's shore is the blob's
// rim exactly (no biome blending across chunk corners), so a colonist can stand a known distance from
// the water. What grows on the map is placement's business, not the sampler's.

#include "world/Biome.h"
#include "world/chunk/IWorldSampler.h"

#include <worldgen/sampling/PondNetwork2D.h>

#include <cstdint>
#include <optional>

namespace world {

	struct SyntheticMap {
		Biome biome = Biome::TemperateGrassland;
		/// No pond: no water anywhere. Its centre is in metres from the sheet's zero; a chunk gathers it in its
		/// own frame, the short way round the sheet.
		std::optional<worldgen::PondNetwork2D::Pond> pond;
	};

	class SyntheticWorldSampler : public IWorldSampler {
	  public:
		/// Laid on the test's active grid.
		SyntheticWorldSampler(uint64_t worldSeed, SyntheticMap syntheticMap);

		[[nodiscard]] ChunkSampleResult sampleChunk(ChunkCoordinate coord) const override;
		[[nodiscard]] uint64_t			getWorldSeed() const override { return seed; }

	  private:
		uint64_t	 seed;
		SyntheticMap map;
		/// How far from the pond's center a chunk gathers it: kRiverGatherMarginM plus the rim's widest
		/// reach, as GeneratedWorldSampler gathers ponds.
		double pondReachM = 0.0;
	};

} // namespace world
