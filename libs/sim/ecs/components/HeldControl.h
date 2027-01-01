#pragma once

#include "../World.h"
#include "PlayerControlled.h"

namespace ecs {

	/// The player has taken control of him, or let him go, and the order waits for the game to run again. It says what the
	/// screen shows until then. Left out of the checksum: nothing in the simulation reads it, and it is gone before the
	/// next update.
	struct HeldControl {
		bool controlled = false;
	};

	/// What the player is shown: what he has ordered, though it still waits, else whether he drives the colonist.
	[[nodiscard]] inline bool shownAsControlled(const World& world, EntityID colonist) {
		const auto* held = world.getComponent<HeldControl>(colonist);
		return held != nullptr ? held->controlled : world.hasComponent<PlayerControlled>(colonist);
	}

} // namespace ecs
