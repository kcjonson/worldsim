#pragma once

#include "components/Memory.h"

#include <construction/ConstructionWorld.h>

#include <algorithm>
#include <span>

namespace ecs {

	/// Whoever sees or touches walls learns them and the openings built in them now, seen or not: one who knew a wall without
	/// its door would take the room behind it for sealed. True when any of it was new to him.
	inline bool rememberWalls(Memory& memory, const construction::ConstructionWorld& construction, std::span<const construction::SegmentId> walls) {
		bool learned = false;
		for (const construction::SegmentId wall : walls) {
			learned = memory.rememberSegment(wall) || learned;
		}
		for (const construction::Opening& opening : construction.openings()) {
			if (opening.state == construction::FoundationState::Built && !memory.knowsOpening(opening.id) && std::ranges::find(walls, opening.segment) != walls.end()) {
				learned = memory.rememberOpening(opening.id) || learned;
			}
		}
		return learned;
	}

} // namespace ecs
