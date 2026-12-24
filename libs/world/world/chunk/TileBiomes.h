#pragma once

// The biome of a world tile (terrain-polygons-architecture.md, "Biome edges"). A chunk samples the
// planet at its four corners, 512 m apart, so their weights interpolated alone draw every biome
// boundary as a near-straight line kinked at chunk borders. Each biome's interpolated weight is raised
// by its own world-space gradient fBm (200, 50 and 12 m) and the largest wins, which bends a boundary
// into bays and headlands. Where two land biomes still nearly tie, a finer noise picks between them,
// leaving islands of each in the other. A boundary with water keeps the coarse line, so the waterline
// (D5), which reads the same biome, and the tiles under it agree. The pick is a pure function of the
// owning chunk's corners, the tile and the world seed (D14): every chunk that computes a tile, as its
// own or in its apron, computes the same biome.

#include "world/Biome.h"
#include "world/BiomeWeights.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/NoiseLattice.h"
#include "world/coordinates/WorldGrid.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace world {

	// The noise that bends a biome's edge, which the globe's ground (world/globe) reads too.

	struct BiomeEdgeOctave {
		int32_t wavelengthM = 0;
		int32_t shiftM = 0;		  ///< moves the octave's lattice off its neighbors', whose zeros would otherwise coincide
		float	amplitude = 0.0F; ///< in biome weight
	};

	/// Across a planet blend band (500 m each side of a cell edge) a biome's weight changes 0.001 a
	/// meter, so a weight difference changes 0.002 and a unit of noise difference moves the boundary
	/// about amplitude / 0.002 m: tens of meters at 200 m, a few at 12 m.
	inline constexpr std::array<BiomeEdgeOctave, 2> kBiomeEdgeCoarseOctaves = {{{200, 0, 0.23F}, {50, 23, 0.06F}}};
	inline constexpr BiomeEdgeOctave				kBiomeEdgeFineOctave = {12, 7, 0.02F};
	/// The ecotone: one octave shared by every pair, deciding a land pair whose edge scores lie within
	/// its amplitude, so islands and bays of 3 to 10 m stand off the edge. A finer octave adds no
	/// islands, only fragments of a tile or two.
	inline constexpr BiomeEdgeOctave kEcotoneOctave = {8, 0, 0.08F};

	/// Each biome has its own field for each octave, numbered from the coarsest.
	inline constexpr int32_t biomeEdgeField(Biome biome, int32_t octave) {
		return static_cast<int32_t>(biome) * 8 + octave;
	}
	inline uint32_t biomeEdgeSeed(uint64_t worldSeed, int32_t field) {
		return noiseFieldSeed(0xB10E0001U, worldSeed, field);
	}

	/// TileData's biome bytes.
	struct TileBiome {
		Biome	primary = Biome::TemperateGrassland;
		Biome	secondary = Biome::TemperateGrassland; ///< the runner-up, or primary where the chunk holds one biome
		uint8_t blend = 255;						   ///< primary's interpolated weight, 0..255
	};

	/// The biome of every tile of one chunk, from the chunk's corner samples.
	class ChunkBiomes {
	  public:
		/// `corners` NW, NE, SW, SE, as ChunkSampleResult::cornerBiomes holds them.
		ChunkBiomes(const WorldGrid& grid, ChunkCoordinate coord, const std::array<BiomeWeights, 4>& corners, uint64_t worldSeed);

		[[nodiscard]] TileBiome at(uint16_t localX, uint16_t localY) const;

		/// Whether any tile can be biome water (D5): some corner weighs a water biome.
		[[nodiscard]] bool anyWater() const { return hasWater; }

	  private:
		/// A biome some corner weighs, with its weight at each corner.
		struct Candidate {
			Biome				 biome = Biome::TemperateGrassland;
			bool				 water = false;
			std::array<float, 4> corner{}; ///< NW, NE, SW, SE
		};

		static constexpr size_t kMaxCandidates = BiomeWeights::kMaxEntries * 4;

		std::array<Candidate, kMaxCandidates> candidates{};
		size_t								  count = 0;
		bool								  hasWater = false;
		std::vector<float> coarseNoise; ///< per candidate, its coarse octaves summed at every 8th tile; empty for a one-biome chunk
		std::vector<NoiseOctaveGrid>   fineNoise;	 ///< per candidate, its 12 m octave
		std::optional<NoiseOctaveGrid> ecotoneNoise; ///< where two land biomes can meet
	};

} // namespace world
