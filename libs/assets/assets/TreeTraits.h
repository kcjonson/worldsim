#pragma once

// Per-tree traits (docs/technical/asset-system/tree-variety.md, R1): which age class a
// placed tree is and which mesh variant it draws, as a pure function of its def, world
// position, and the world seed. Placement, harvest, selection, and dev spawn all have
// a def and a position, so they agree without saving anything or drawing from the
// chunk's placement RNG.

#include <glm/vec2.hpp>

#include <cstdint>

namespace assets {

	struct AssetDefinition;

	struct TreeTraits {
		uint8_t	 ageClass = 0; // index into AssetDefinition::ageClasses (0 when it has none)
		uint16_t variant = 0;  // mesh variant within the age class

		bool operator==(const TreeTraits&) const = default;
	};

	/// The cell a tree's traits are drawn from: its 0.1 m cell, truncated toward zero from the float
	/// position, so the cells either side of an axis share cell 0. Generation's own, apart from the
	/// place keys that also cut 0.1 m cells; it keeps this cut until the game moves to the planet's
	/// sheet (docs/technical/world-coordinates.md section 13, step 17).
	struct TraitCell {
		int32_t x = 0;
		int32_t y = 0;

		bool operator==(const TraitCell&) const = default;
	};

	[[nodiscard]] TraitCell traitCell(glm::vec2 worldPosition);

	/// Feature size of the age field: old stands and young regrowth form patches about this wide.
	inline constexpr float kAgeFeatureMeters = 30.0F;

	/// The traits of an instance of `def` at `worldPosition`. The position is first
	/// quantised to its trait cell (traitCell), so callers holding slightly different
	/// floats for one tree agree.
	[[nodiscard]] TreeTraits computeTreeTraits(const AssetDefinition& def, glm::vec2 worldPosition, uint64_t worldSeed);

} // namespace assets
