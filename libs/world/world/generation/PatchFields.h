#pragma once

// The fields a biome's patches of ground come from, and their rules. The generators read them on a sheet (PatchNoise.h), and
// the globe's ground (world/globe) on the globe.

#include "world/generation/NoiseFieldSeed.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace world::generation {

	/// The fields the generators read, one seed each.
	enum class PatchField : uint8_t {
		Moisture,	  ///< grass variants (grassland, forest)
		Outcrop,	  ///< rock outcrops, forest dirt and mountain snow
		Dirt,		  ///< grassland's exposed soil
		Fertility,	  ///< grassland meadows
		MarshIslands, ///< wetland grass
		Count
	};

	inline constexpr size_t kPatchFieldCount = static_cast<size_t>(PatchField::Count);

	/// The first octave's lattice spacing, meters, per field; the second's is half, so each is even.
	/// Gradient noise's patches run about 1.7 times smaller than those of the value noise this
	/// replaced at the same spacing, so these are 1.7 to 1.9 times its wavelengths: patch sizes stay,
	/// and the grass family's patch edges cover no more ground than before (tiles within 3 of another
	/// surface: 73% of grassland against 75%, 28% of forest against 31%), which is what the land
	/// field's cost follows.
	inline constexpr std::array<int32_t, kPatchFieldCount> kPatchWavelengthsM = {22, 12, 10, 16, 14};

	/// The second octave's height, the first's being 1. A field is their sum over the sum of the heights.
	inline constexpr float kPatchSecondOctave = 0.5F;
	inline constexpr float kPatchOctavesTotal = 1.0F + kPatchSecondOctave;

	/// The first octave's seed; the second's is one more. A field may be numbered past PatchField's.
	inline uint32_t patchSeed(uint64_t worldSeed, int32_t field) {
		return noiseFieldSeed(0x9A7C0001U, worldSeed, field);
	}

} // namespace world::generation
