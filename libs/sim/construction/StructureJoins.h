#pragma once

// Two structures begun apart that grow into each other stay two, each in its own frame, and what joins them is worked
// out from their walls whenever it is wanted: small solid pieces that bridge the gap from one wall to the other
// (docs/technical/world-coordinates.md section 5). Nothing about them is stored, and neither structure's numbers
// change. SeamClosure.h joins the walls across two foundations of one structure, and hands nav's pieces on with them.

#include "ConstructionWorld.h"
#include "SeamClosure.h"

#include <polygon/Polygon.h>

#include <vector>

namespace construction {

	struct StructureJoin {
		// The walls it joins, `firstWall` in the structure begun first. At a junction, the lowest wall there.
		SegmentId firstWall = kInvalidSegment;
		SegmentId secondWall = kInvalidSegment;
		// Convex and counter-clockwise, overlapping both walls. A wall drawn flush into its floor's corner ends half its
		// thickness short of the edge; where the other structure's wall is across from that end, the ring runs on to it.
		geometry::Ring ring;
		// Sight sees through a small body, and never through one of its own pieces.
		bool opaque = false;
	};

	// Nav's pieces between structures, each once: those whose first structure `structure` holds, in its frame's
	// millimetres. A window is solid to nav, so a piece can run across one, and a doorway is not.
	[[nodiscard]] std::vector<StructureJoin>
	navJoins(const ConstructionWorld& world, const StructureGroup& structure, SeamWalls walls, SegmentId takenAsBuilt = kInvalidSegment);

	// Sight's, among the built walls: a window or a doorway is open to it. Also between the wall graphs of `structure`
	// itself that come together without sharing a corner, which can part by a millimetre in the eye's frame.
	[[nodiscard]] std::vector<StructureJoin> sightJoins(const ConstructionWorld& world, const StructureGroup& structure);

	// The structures, those whose foundations come near enough for their walls to be joined gathered into one group, in the
	// frame of the one begun first: what a room or a loop of walls can go round. In the order of the first of each.
	[[nodiscard]] std::vector<StructureGroup> joinedStructures(const ConstructionWorld& world);
	// The one that holds `structure`.
	[[nodiscard]] StructureGroup joinedWith(const ConstructionWorld& world, const StructureGroup& structure);

} // namespace construction
