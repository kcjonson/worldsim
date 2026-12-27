#pragma once

// Work enough to keep a colony busy with everything it does: plants to cut, floors to build out of what they give, and
// somewhere to store the rest. Deer too, for what one costs; the game itself has none.

#include "HeadlessGame.h"

#include <cstddef>
#include <string>

namespace world_sim {

	struct MadeUpWork {
		std::size_t colonists = 1; // those who landed among them
		std::size_t deer = 0;
	};
	/// Before the first step. Why it couldn't be done, or nothing.
	[[nodiscard]] std::string giveWork(HeadlessGame& game, const MadeUpWork& work);

} // namespace world_sim
