#pragma once

// The one place that decides the hint line on the drawing tools' status strip: what to do next, or
// why the cursor's placement is refused. The strip draws it and `what=drawing` reports it.

#include "scenes/game/world/construction/DrawingSystem.h"

#include <string>

namespace world_sim {

	enum class StatusHintTone { Ok, Warn, Crit };

	struct StatusHint {
		std::string	   text;
		StatusHintTone tone = StatusHintTone::Ok;
	};

	[[nodiscard]] StatusHint statusHint(const DrawingStatus& status);

	/// What an accepted cut `result` cancels, in plain words for the strip before the click:
	/// "Cancels 2 wall blueprints, 1 door", the openings counted by their type in `world`.
	/// Empty for an addition and for a cut that takes nothing.
	[[nodiscard]] std::string
	cutTakesText(const construction::FoundationModifyResult& result, const construction::ConstructionWorld& world);

} // namespace world_sim
