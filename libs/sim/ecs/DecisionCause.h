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
		WorkLost,		  // something came to take from him what he acts at, or strolls for (WorkLoss)
		WorkTableChanged, // the player forbade or allowed him something while he acts or strolls
		NoTask,			  // his last ended
		Arrived,		  // he stands at a step that acts, its action not begun
		ActionStarted,	  // the first decision of each action

		// The clock
		Look,	   // half a second of play since he last decided, while he acts or strolls
		Timer,	   // the interval, with a task; in a pause while he acts or strolls too
		HoldTimer, // the interval, with none to do
	};
	inline constexpr std::size_t kDecisionCauses = static_cast<std::size_t>(DecisionCause::HoldTimer) + 1;

	/// As /api/state?what=decisions names them.
	inline constexpr std::array<const char*, kDecisionCauses> kDecisionCauseNames = {
		"order",		"bump",		   "episode",	  "goodsLifted",	"goodsSetDown", "clothesChange", "leftColony", "needCritical", "needUrgent",
		"routeFailed", "nowhereToStand", "workLost", "workTableChanged", "noTask", "arrived", "actionStarted", "look", "timer", "holdTimer",
	};

} // namespace ecs
