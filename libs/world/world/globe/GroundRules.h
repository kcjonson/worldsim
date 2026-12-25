#pragma once

#include "world/Biome.h"
#include "world/Surface.h"
#include "world/generation/PatchFields.h"

#include <array>
#include <cstddef>
#include <span>

namespace world::globe {

	// What grows where in a biome, as a list that can be read as distances: the first patch whose field is past its
	// threshold is the ground, and `otherwise` where none is.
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

} // namespace world::globe
