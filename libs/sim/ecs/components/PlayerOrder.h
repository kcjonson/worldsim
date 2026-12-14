#pragma once

// The order a player gave a colonist, held on him from the moment it is given until its chain ends: offered at each
// decision meanwhile, on the player_order rung until its work is under way and on own_unfinished_work from then, and
// dropped when its chain finishes, is refused, cannot be done, or anything but a need takes him from it. A need puts it
// down instead, and he takes it up again after. See /docs/technical/queries-and-chains.md (Idle and player orders).

#include "ChainProgress.h"
#include "Needs.h"

#include <assets/Entries.h>

#include <cstdint>

namespace ecs {

	enum class OrderStage : uint8_t {
		/// Given, and his task has not yet run its chain.
		Given,
		/// His task runs its chain; from then on the order is held only while his task still runs it.
		Running,
		/// A need took him off its chain: it waits for him to take it up again.
		PutDown,
	};

	struct PlayerOrder {
		assets::EntryHandle<assets::OrderEntry> order;
		/// What the player gave it: a place for an order on the ground.
		ChainTarget target;
		OrderStage	stage = OrderStage::Given;
		/// An interruptable action of its chain has begun: the work can be put down, and the order is his own unfinished
		/// work from then, below an urgent need, as other long work is.
		bool underWay = false;
		/// The needs already urgent when its work went under way, less those since met: he took the job on with them, so
		/// they wait for it, where a need turning urgent during it does not.
		NeedMask urgentAtWork = 0;
	};

} // namespace ecs
