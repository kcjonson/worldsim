#pragma once

// The words for why work waits, shared by the work table and the Tasks panel.

#include <ecs/WorkRowStats.h>

#include <string>
#include <vector>

namespace world_sim::adapters {

	/// Why open work isn't moving; empty for none, and for what somebody allowed it has yet to look at. `someoneIdle` says
	/// whether any colonist allowed it is out of work.
	[[nodiscard]] std::string stallText(const ecs::WorkStallReason& reason, bool someoneIdle);

	/// The names of what is missing, each once, in alphabetical order.
	[[nodiscard]] std::string missingNames(const std::vector<ecs::MissingForWork>& missing);

} // namespace world_sim::adapters
