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

	/// What an accepted cut `result` takes, in plain words for the strip before the click: the built
	/// walls and openings it demolishes, then the ones not built yet it cancels, the openings counted
	/// by their type in `world` ("Demolishes 2 wall segments, 1 door; cancels 1 wall blueprint", or on
	/// a blueprint "Cancels 2 wall blueprints, 1 door"). Empty for an addition and for a cut that
	/// takes nothing.
	[[nodiscard]] std::string
	cutTakesText(const construction::FoundationModifyResult& result, const construction::ConstructionWorld& world);

	/// `walls` and the openings still on them, counted in the same words ("2 walls, 1 door"): what a
	/// pending removal waits on.
	[[nodiscard]] std::string
	wallsStandingText(const std::vector<construction::SegmentId>& walls, const construction::ConstructionWorld& world);

	/// The built openings on `walls`, counted by type in the same words ("1 door, 2 windows"); empty for none.
	/// A room's panel reads its openings by it.
	[[nodiscard]] std::string
	builtOpeningsText(const std::vector<construction::SegmentId>& walls, const construction::ConstructionWorld& world);

} // namespace world_sim
