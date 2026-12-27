#pragma once

// The fields a biome's patches of ground come from, and their rules. The globe's ground (world/globe) reads them.

#include "world/generation/NoiseFieldSeed.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace world::generation {

	/// The fields the ground's patches are read from, one seed each.
	enum class PatchField : uint8_t {
		Moisture,	  ///< grass variants (grassland, forest)
		Outcrop,	  ///< rock outcrops, forest dirt and mountain snow
		Dirt,		  ///< grassland's exposed soil
		Fertility,	  ///< grassland meadows
		MarshIslands, ///< wetland grass
		Count
	};

	inline constexpr size_t kPatchFieldCount = static_cast<size_t>(PatchField::Count);

	/// The length of each field's wave, in metres. A field is one wave alone: finer ones over it gave its patches points.
	inline constexpr std::array<int32_t, kPatchFieldCount> kPatchWavelengthsM = {22, 12, 10, 16, 14};

	/// A field may be numbered past PatchField's.
	inline uint32_t patchSeed(uint64_t worldSeed, int32_t field) {
		return noiseFieldSeed(0x9A7C0001U, worldSeed, field);
	}

} // namespace world::generation
