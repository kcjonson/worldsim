#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace ecs {

	/// Why a mover decides (AIDecisionSystem::shouldReEvaluate). A decision with more than one is counted under the
	/// first of these that holds.
	enum class DecisionCause : uint8_t {
		// Asked for (requestDecision)
		Order,		   // the player ordered him
		Bump,		   // he and another walked into each other
		Episode,	   // a low-mood episode began
		GoodsLifted,   // a leg of a gathering ended
		GoodsSetDown,  // his last decision set goods down, and he decides again on what he holds now
		ClothesChange, // he changes what he wears, or was asked to
		LeftColony,

		// Something came up
		NeedCritical,
		NeedUrgent,
		RouteFailed,
		NowhereToStand,
		NoTask, // his last ended

		// The clock
		ActionRunning, // every update while his action runs
		Arrived,	   // every update he stands at his target with no action
		Timer,		   // the interval, with a task
		HoldTimer,	   // the interval, with none to do
		Wandering,	   // every update of a colonist's walk to a drawn place
	};
	inline constexpr std::size_t kDecisionCauses = static_cast<std::size_t>(DecisionCause::Wandering) + 1;

	/// As /api/state?what=decisions names them.
	inline constexpr std::array<const char*, kDecisionCauses> kDecisionCauseNames = {
		"order",		"bump",		   "episode",	  "goodsLifted",	"goodsSetDown", "clothesChange", "leftColony", "needCritical", "needUrgent",
		"routeFailed", "nowhereToStand", "noTask",	  "actionRunning", "arrived",		"timer",		 "holdTimer",  "wandering",
	};

} // namespace ecs
