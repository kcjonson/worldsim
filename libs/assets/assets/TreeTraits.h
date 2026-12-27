#pragma once

// Per-tree traits (docs/technical/asset-system/tree-variety.md, R1): which age class a
// placed tree is and which mesh variant it draws (placement/globe/PlantTraits.h works them out).

#include <cstdint>

namespace assets {

	struct AssetDefinition;

	struct TreeTraits {
		uint8_t	 ageClass = 0; // index into AssetDefinition::ageClasses (0 when it has none)
		uint16_t variant = 0;  // mesh variant within the age class

		bool operator==(const TreeTraits&) const = default;
	};

	/// What an age is worked out from, each 0 to 1.
	struct AgeReads {
		float field = 0.0F; // Groves::ageAt
		float stand = 0.0F; // Groves::standAt
		float own = 0.0F;	// the tree's own draw, uniform
	};
	/// Which of `def`'s age classes, of which it has some.
	[[nodiscard]] uint8_t ageClassOf(const AssetDefinition& def, const AgeReads& reads);

} // namespace assets
