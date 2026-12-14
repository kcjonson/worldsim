#pragma once

// The order a player gave a colonist, held on him from the moment it is given until its chain ends: offered at each
// decision meanwhile, on the player_order rung until its work is under way and on own_unfinished_work from then, and
// dropped when its chain finishes, is refused, cannot be done, or anything but a need takes him from it. A need puts it
// down instead, and he takes it up again after. See /docs/technical/queries-and-chains.md (Idle and player orders).

#include "ChainProgress.h"

#include <assets/Entries.h>

namespace ecs {

	struct PlayerOrder {
		assets::EntryHandle<assets::OrderEntry> order;
		/// What the player gave it: a place for an order on the ground.
		ChainTarget target;
		/// His task runs its chain; from then on the order is held only while his task still runs it. A need that takes
		/// him off it puts it down, unstarted again.
		bool started = false;
		/// An interruptable action of its chain has begun: the work can be put down, and the order ranks on
		/// own_unfinished_work from then, below an urgent need, as other long work does.
		bool underWay = false;
	};

} // namespace ecs
