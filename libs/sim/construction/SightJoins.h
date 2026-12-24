#pragma once

// Walls of one structure can come together without sharing a corner: at a seam (SeamClosure.h), or a wall end against
// another's side. In the eye's frame each corner is rounded again, so two such can part by a millimetre, and sight would
// slip through. Small opaque pieces bridge them, worked out when wanted and never stored
// (docs/technical/world-coordinates.md section 5). Nav has the seam closures for it.

#include "ConstructionWorld.h"

#include <polygon/Polygon.h>

#include <vector>

namespace construction {

	struct SightJoin {
		// The walls it joins; at a junction, the lowest wall there.
		SegmentId firstWall = kInvalidSegment;
		SegmentId secondWall = kInvalidSegment;
		// Convex and counter-clockwise, overlapping both walls, in the structure's frame's millimetres. Sight sees through a
		// small body, and never through one of these.
		geometry::Ring ring;
	};

	// The pieces between the built wall graphs of `structure` that come together. A window or a doorway is open to sight.
	[[nodiscard]] std::vector<SightJoin> sightJoins(const ConstructionWorld& world, const StructureGroup& structure);

} // namespace construction
