#pragma once

// The frames construction computes in (docs/technical/world-coordinates.md sections 4 and 5). Construction stores world
// points on the millimetre lattice; a stored ring is read in the frame at its first vertex, and work on a piece runs
// in a frame at that piece.

#include "ConstructionWorld.h"

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <cstdint>
#include <optional>

namespace construction {

	// How far, on each axis, every point of one structure (a foundation's outline, a floor removal's piece, a wall) may
	// lie from its first point: a third of a frame's reach less a chunk. Two structures that share ground then lie
	// wholly in the frame at either one's first point, and a structure holding a point lies wholly in the frame at that
	// point, so a store walk in a frame at its subject passes over only what cannot meet it.
	[[nodiscard]] std::int64_t structureSpanMillimeters();

	// Whether every point of `ring` lies within a structure's span of its first.
	[[nodiscard]] bool withinStructureSpan(const world::PointRing& ring);

	// The frame a stored ring is read in: the one at its first vertex. The ring must not be empty.
	[[nodiscard]] world::Frame ringFrame(const world::PointRing& ring);

	// A stored point or ring in `frame`'s millimetres; nullopt where the frame does not reach all of it.
	[[nodiscard]] std::optional<geometry::Vec2i64> inFrame(const world::Frame& frame, const world::WorldPoint& point);
	[[nodiscard]] std::optional<geometry::Ring>	   inFrame(const world::Frame& frame, const world::PointRing& ring);

	// `to` less `from`, two lattice points within a structure's span of each other, in exact millimetres: the same
	// whichever frame reads them.
	[[nodiscard]] geometry::Vec2i64 millimetersBetween(const world::WorldPoint& from, const world::WorldPoint& to);

	// A stored wall in a frame's millimetres: its ends, and the ends of the line it was drawn as.
	struct WallInFrame {
		geometry::Vec2i64 start;
		geometry::Vec2i64 end;
		geometry::Vec2i64 lineStart;
		geometry::Vec2i64 lineEnd;
	};

	// Wall `wall` of `world` in `frame`; nullopt where a vertex is missing or the frame does not reach it all.
	[[nodiscard]] std::optional<WallInFrame> inFrame(const world::Frame& frame, const ConstructionWorld& world, const WallSegment& wall);

	// Vertex `id` of `world` in `frame`; nullopt where it is missing or out of the frame's reach.
	[[nodiscard]] std::optional<geometry::Vec2i64> vertexInFrame(const world::Frame& frame, const ConstructionWorld& world, VertexId id);

	// What to add to `frame`'s millimetres for the play frame's (world-coordinates.md 13): for the readers that have not
	// moved to points, placed items' outlines and the wall bands colonists collide with, until step 16 deletes the play
	// frame.
	[[nodiscard]] geometry::Vec2i64 playFrameOffsetMillimeters(const world::Frame& frame);

} // namespace construction
