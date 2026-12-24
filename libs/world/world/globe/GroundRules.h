#pragma once

#include "world/Biome.h"
#include "world/chunk/Chunk.h"
#include "world/generation/PatchNoise.h"

#include <array>
#include <cstddef>
#include <span>

namespace world::globe {

	// What grows where in a biome, as today's generators have it (world/generation), but as a list that can be read as
	// distances: the first patch whose field is past its threshold is the ground, and `otherwise` where none is. The
	// generators keep their thresholds inside functions of a tile, so they are written again here, and a test holds the two
	// together.
	struct GroundPatchRule {
		generation::PatchField field = generation::PatchField::Moisture;
		float				   threshold = 0.0F;
		bool				   above = true;
		Surface				   surface = Surface::Grass;
	};

	struct GroundRules {
		std::array<GroundPatchRule, 4> list{};
		std::size_t					   count = 0;
		Surface						   otherwise = Surface::Grass;

		std::span<const GroundPatchRule> patches() const { return {list.data(), count}; }
	};

	// One object for all biomes with the same rules. Water has sand under it, a wetland's islands tall grass.
	const GroundRules& groundRulesOf(Biome biome);

	inline constexpr std::size_t kPatchFields = static_cast<std::size_t>(generation::PatchField::Count);

	// The longer of a field's two waves; the other is half as long and half as strong.
	inline constexpr std::array<double, kPatchFields> kPatchWavelengthsMeters = {22.0, 12.0, 10.0, 16.0, 14.0};

} // namespace world::globe
