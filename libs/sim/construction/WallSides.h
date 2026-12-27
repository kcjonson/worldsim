#pragma once

#include "ConstructionWorld.h"
#include "RoomDetection.h"
#include "SeamClosure.h"
#include "WallStand.h"

#include <glm/vec2.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

// Which sides of a wall segment its builders may stand on, and whom completing it would shut in
// (building-construction: Walls / Lifecycle). Geometry over the topology store and the construction
// config: no ECS, no nav.

namespace construction {

	// The band's ends in `frame`'s metres; nullopt when a vertex is missing, the segment's thickness preset is unknown or
	// has no thickness, or the frame does not reach the wall and the line it was drawn as.
	[[nodiscard]] std::optional<WallBand> wallBand(const ConstructionWorld& world, const world::Frame& frame, const WallSegment& segment);

	// A point just off the centreline on each side of an opening's wall, beside the opening, in `frame`'s millimetres: where
	// the regions it opens onto are read. Past a neighbour's wall back to back with it by one of `closures`. nullopt when its
	// wall is missing, or out of the frame's reach.
	[[nodiscard]] std::optional<std::array<geometry::Vec2i64, 2>> pointsBesideOpening(
		const ConstructionWorld& world, const world::Frame& frame, const Opening& opening, std::span<const SeamClosure> closures = {}
	);

	// What completing a segment closes. Nothing, unless it closes a loop: its two ends, or the wall ends closing a
	// seam against its side, already joined through built walls and seam closures (SeamClosure.h); then each side is
	// judged by the region it opens onto once the segment is built (past a neighbour's wall back to back with it):
	// open ground, or a room
	// joined to open ground through built doors that are not locked, room to room, is a way out; a room whose
	// only openings are windows, door blueprints, or locked doors is not.
	class WallClosure {
	  public:
		WallClosure(const ConstructionWorld& world, SegmentId segment);
		// With the built walls' seam closures worked out once for many walls of the segment's structure.
		WallClosure(const ConstructionWorld& world, SegmentId segment, const BuiltSeamClosures& builtClosures);

		// The sides a builder may stand on: the sides with a way out, or both when both or neither have one
		// (the builder takes the nearer). Left (+90 degrees of v0 to v1) comes first. Empty for an unknown
		// segment.
		[[nodiscard]] const std::vector<WallStand>& stands() const { return sides; }
		// Whether `position` lies in the region completing the segment would shut in: the side with no way out,
		// when the other side has one. Another sealed room elsewhere is not this wall's.
		[[nodiscard]] bool shutsIn(const world::WorldPoint& point) const;

	  private:
		std::vector<WallStand>	 sides;
		world::Frame			 frame; // the frame rooms are in
		bool					 oneSideOut = false;
		std::size_t				 shutRoot = 0; // the region root of the side with no way out, when oneSideOut
		std::vector<RoomFace>	 rooms;
		std::vector<std::size_t> regionRoots; // per room, then open ground last: the region it joins through doors
	};

	// WallClosure(world, segment).stands(); with `builtClosures`, for one wall of many.
	[[nodiscard]] std::vector<WallStand> wallStands(const ConstructionWorld& world, SegmentId segment);
	[[nodiscard]] std::vector<WallStand>
	wallStands(const ConstructionWorld& world, SegmentId segment, const BuiltSeamClosures& builtClosures);

} // namespace construction
