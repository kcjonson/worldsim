#pragma once

// The order a player gave a colonist, held on him from the moment it is given until its chain ends: offered on the
// player_order rung at each decision meanwhile, and dropped when its chain finishes, is refused, cannot be done, or
// another option takes him from it. See /docs/technical/queries-and-chains.md (Idle and player orders).

#include "ChainProgress.h"

#include <assets/Entries.h>

namespace ecs {

	struct PlayerOrder {
		assets::EntryHandle<assets::OrderEntry> order;
		/// What the player gave it: a place for an order on the ground.
		ChainTarget target;
		/// His task has run its chain; from then on the order is held only while his task still runs it.
		bool started = false;
	};

} // namespace ecs
