#pragma once

// What the simulation costs, why it decides, and what it comes to: the cost, decisions, and checksum views
// (docs/technical/simulation-threading.md, Cost).

#include <ecs/DecisionCounts.h>
#include <ecs/SightCounts.h>
#include <ecs/SimulationChecksum.h>
#include <ecs/SystemCosts.h>

#include <cstddef>
#include <string>
#include <vector>

namespace world_sim {

	struct MoversNow {
		std::size_t colonists = 0;
		std::size_t animals = 0;
	};

	/// `costs` since the last reset. A system whose loop times its movers has `colonists` and `animals`, each with how many
	/// it came to and the microseconds each took; `timesMovers` says whether that is on.
	/// `sight` is there once a pass was counted, in microseconds and looks a pass.
	[[nodiscard]] std::string
	costJson(const std::vector<ecs::SystemCost>& costs, const ecs::SightCounts& sight, const MoversNow& movers, bool timesMovers);

	/// Decisions since the last reset, by who decided and why, those that changed what he does apart. A cause nobody decided
	/// for is left out.
	[[nodiscard]] std::string decisionsJson(const ecs::DecisionCounts& counts);

	/// Each part's sum in hexadecimal, since JSON's numbers can't hold it.
	[[nodiscard]] std::string checksumJson(const ecs::SimulationChecksum& sum);

} // namespace world_sim
