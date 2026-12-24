#pragma once

// UniqueItem Component
//
// One thing whose definition stacks to 1 (assets::AssetDefinition::isUniqueItem): an axe, a coat. Its entity only holds
// data and never has a Location or an Appearance; the place that has the thing holds its id (ItemStack, ResourceStack,
// Goods). Made by makeGoods, ended by spend or with its holder (UniqueItems.h).
//
// Related docs:
// - /docs/technical/physical-stack-inventory.md (Items that are their own thing)

#include <outfits/PutOnFor.h>

#include <string>

namespace ecs {

	struct UniqueItem {
		std::string defName;
		std::string material; ///< the item it was made of (WovenCloth), empty for a thing made of several
		outfits::PutOnFor putOnFor; ///< for a garment that is on; empty while it is off
	};

} // namespace ecs
