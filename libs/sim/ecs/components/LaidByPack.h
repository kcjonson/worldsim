#pragma once

// LaidByPack Component
//
// What is in a pack its wearer has taken off to sleep, on the pack's own item entity. It goes back in their Inventory
// as soon as they wear the pack again, and onto the ground beside the pack if it is theirs no longer
// (ActionSystem::settleLaidByPacks). Not an Inventory: nothing is stored in or fetched from a pack by a bed.
//
// Related docs:
// - /docs/design/game-systems/colonists/clothing/dressing.md (Bed)
// - /docs/technical/physical-stack-inventory.md (Worn)

#include "../EntityID.h"
#include "Inventory.h"

#include <vector>

namespace ecs {

	struct LaidByPack {
		EntityID			   colonist = kInvalidEntity; ///< who took it off, whose pack it was
		std::vector<ItemStack> items;
	};

} // namespace ecs
