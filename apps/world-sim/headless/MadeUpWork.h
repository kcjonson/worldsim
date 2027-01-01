#pragma once

// Work enough to keep a colony busy with everything it does: plants to cut, floors to build out of what they give, and
// somewhere to store the rest, in the open or in walled rooms. Deer too, for what one costs; the game itself has none.

#include "HeadlessGame.h"

#include <cstddef>
#include <string>

namespace world_sim {

	struct MadeUpWork {
		std::size_t colonists = 1; // those who landed among them
		std::size_t deer = 0;
		// Built, each with a door. With any, the storage containers stand in them, one in each, and none outside, so that
		// whoever hauls walks in and out.
		std::size_t rooms = 0;
	};
	/// Before the first step. Why it couldn't be done, or nothing.
	[[nodiscard]] std::string giveWork(HeadlessGame& game, const MadeUpWork& work);

} // namespace world_sim
