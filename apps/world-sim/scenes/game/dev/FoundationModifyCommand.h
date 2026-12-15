#pragma once

// /api/dev/foundation-modify?id=<foundation>&pts=x0,y0;x1,y1;...&subtract=0|1: a finished Modify chain,
// both ends on the foundation's outline, run through the Modify tool's own validate and apply path
// (DrawingSystem::applyModify). subtract=1 cuts; left out, or 0, adds.

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/world/construction/DrawingSystem.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	struct FoundationModifyCommand {
		construction::FoundationId	  target = construction::kInvalidFoundation;
		std::vector<cedar::Vec2> chain;
		bool						  subtract = false;
	};

	/// The verb's parameters; nullopt, with the 400's message in error, when id is not a foundation id, pts
	/// holds fewer than two points or one that is no coordinate (DevCoordinate.h, the chain in play-frame metres), or subtract isn't 0 or 1.
	std::optional<FoundationModifyCommand>
	parseFoundationModifyCommand(const std::map<std::string, std::string>& params, const EntityPlace& entityPlace, std::string& error);

	/// The answer: status ok or rejected, the reason, the target, the extension (0 unless an addition to a
	/// built foundation), the removal (0 unless a cut on a built foundation), the entity carrying the work, and
	/// the outline's area.
	std::string foundationModifyJson(const DrawingSystem::FoundationModifyOutcome& outcome, bool subtract);

} // namespace world_sim
