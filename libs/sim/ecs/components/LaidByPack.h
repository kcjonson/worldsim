#pragma once

// LaidByPack Component
//
// What is in a pack its wearer has taken off to sleep, on the pack's own item entity. It goes back in their Inventory
// as soon as they wear the pack again, and onto the ground beside the pack if it is theirs no longer
// (ActionSystem::settleLaidByPacks). Meanwhile its owner takes things out of it as out of a storage container
// (listOwnPack), and nobody else but whoever the player gave a tool in it (listGivenTools). Not an Inventory of the
// pack's own: nothing is put in it, and the colony doesn't count it.
//
// Related docs:
// - /docs/design/game-systems/colonists/clothing/dressing.md (Bed)
// - /docs/technical/physical-stack-inventory.md (Worn)

#include "../EntityID.h"
#include "Inventory.h"

namespace ecs {

	struct LaidByPack {
		EntityID  colonist = kInvalidEntity; ///< who took it off, whose pack it was
		Inventory goods;					 ///< only its pack slots are used
	};

} // namespace ecs
