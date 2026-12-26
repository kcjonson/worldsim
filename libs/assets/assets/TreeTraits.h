#pragma once

// Per-tree traits (docs/technical/asset-system/tree-variety.md, R1): which age class a
// placed tree is and which mesh variant it draws, as a pure function of its def, world
// position, and the world seed. Placement, harvest, selection, and dev spawn all have
// a def and a position, so they agree without saving anything or drawing from the
// chunk's placement RNG.

#include "world/coordinates/WorldCell.h"
#include "world/coordinates/WorldPoint.h"

#include <cstdint>

namespace assets {

	struct AssetDefinition;

	struct TreeTraits {
		uint8_t	 ageClass = 0; // index into AssetDefinition::ageClasses (0 when it has none)
		uint16_t variant = 0;  // mesh variant within the age class

		bool operator==(const TreeTraits&) const = default;
	};

	/// The size of the cells a tree's traits are drawn from (docs/technical/world-coordinates.md section 8).
	inline constexpr world::CellSize kTraitCellSize = *world::CellSize::fromMillimeters(100);

	/// The traits of an instance of `def` at a spot: from its trait cell, so callers holding slightly different
	/// places for one tree agree, with the age and grove fields read once for the cell.
	[[nodiscard]] TreeTraits computeTreeTraits(const AssetDefinition& def, world::WorldPoint point, uint64_t worldSeed);

	/// What an age is worked out from, each 0 to 1.
	struct AgeReads {
		float field = 0.0F; // Groves::ageAt
		float stand = 0.0F; // Groves::standAt
		float own = 0.0F;	// the tree's own draw, uniform
	};
	/// Which of `def`'s age classes, of which it has some.
	[[nodiscard]] uint8_t ageClassOf(const AssetDefinition& def, const AgeReads& reads);

} // namespace assets
