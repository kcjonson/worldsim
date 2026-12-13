#pragma once

// /api/dev/work (walls-with-height 10.3): done=<share> sets how much of a wall's work is in it, and down=1 orders a
// blueprint taken down again, as its info panel does. The verb's parameters are read here; the handler finds the
// wall and gives the order.

#include <string>

namespace world_sim {

	struct WorkAnswer {
		/// The share of its work the wall is set to, from 0 to under 1.
		float done = 0.0F;
		/// Whether a blueprint is ordered taken down again.
		bool down = false;
		/// The 400's message when a parameter is malformed; empty when the request is taken.
		std::string refusal;
	};

	/// The work verb's answer to its `done` and `down` parameters. `down` left out is 0.
	[[nodiscard]] WorkAnswer parseWorkCommand(const std::string& done, const std::string& down);

} // namespace world_sim
