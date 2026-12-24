#pragma once

// The tree of garment types a player picks clothes from (docs/design/game-systems/colonists/clothing/slots.md): All
// outerwear > Coats > Long Coat. No file lists the branches. Each garment writes the ones it is under
// (GarmentDef::type), so one from a mod is in the tree by being loaded.

#include "assets/figure/FigureDef.h"

#include <string>
#include <vector>

namespace assets {

	class AssetRegistry;

	/// A branch of the tree, or a garment, which is always at the end of one.
	struct GarmentType {
		std::string				 name;	   ///< as the player reads it: a branch's, or the garment's label
		std::string				 garment;  ///< the garment def's name; empty for a branch
		std::vector<GarmentType> children; ///< the branches by name, then the garments by name
	};

	/// Every garment worn in `slot`, under the branch that is all of them. A garment worn in several is in the tree of
	/// each. With none loaded the branch has no children. Built when asked: keep it until the definitions load again.
	[[nodiscard]] GarmentType garmentTypes(const AssetRegistry& registry, ClothingSlot slot);

} // namespace assets
