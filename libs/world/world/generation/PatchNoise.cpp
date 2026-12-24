#include "world/generation/PatchNoise.h"

namespace world::generation {

	PatchNoise::PatchNoise(const WorldGrid& sheetGrid, ChunkCoordinate chunk, uint64_t seed)
		: grid(sheetGrid),
		  coord(chunk),
		  worldSeed(seed) {}

	PatchNoise::Octaves PatchNoise::build(PatchField field) const {
		const int32_t  wavelength = kPatchWavelengthsM[static_cast<size_t>(field)];
		const uint32_t seed = patchSeed(worldSeed, static_cast<int32_t>(field));
		// The second octave's lattice is shifted a quarter of the first's spacing, so the two
		// octaves' zeros don't coincide.
		const int32_t shift = wavelength / 4;
		return {
			.first = NoiseOctaveGrid({
				.lattice = grid.lattice(wavelength),
				.chunk = coord,
				.side = kChunkSize,
				.seed = seed,
			}),
			.second = NoiseOctaveGrid({
				.lattice = grid.lattice(wavelength / 2),
				.chunk = coord,
				.offsetX = shift,
				.offsetY = shift,
				.side = kChunkSize,
				.seed = seed + 1U,
			}),
		};
	}

} // namespace world::generation
