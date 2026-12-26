#pragma once

#include "components/Memory.h"

#include <construction/ConstructionWorld.h>

namespace ecs {

	/// Whoever learns a wall learns the openings built in it, seen or not: one who knew the wall alone would take the room
	/// behind it for sealed. An opening built later into a wall he knows is learned when he sees it. True the first time.
	inline bool rememberWall(Memory& memory, const construction::ConstructionWorld& construction, construction::SegmentId wall) {
		if (!memory.rememberSegment(wall)) {
			return false;
		}
		for (const construction::Opening& opening : construction.openings()) {
			if (opening.segment == wall && opening.state == construction::FoundationState::Built) {
				memory.rememberOpening(opening.id);
			}
		}
		return true;
	}

} // namespace ecs
