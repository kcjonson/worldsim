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
#include <vector>

namespace construction {

	// How far one structure may stretch on each axis, its every point from every other: a frame's reach less a chunk
	// (world-coordinates.md section 5). The frame at any point of a structure, anchored at that point's chunk up to a
	// chunk away, then reaches all of it.
	[[nodiscard]] std::int64_t structureSpanMillimeters();

	// Pieces this close belong to one structure: farther than any join, seam, snap, or clearance between two pieces
	// reaches, so work on a structure never needs a piece of another.
	inline constexpr std::int64_t kStructureJoinMillimeters = 64'000;

	// Whether `ring` stretches no farther than a structure's span on either axis.
	[[nodiscard]] bool withinStructureSpan(const world::PointRing& ring);

	// The store's pieces gathered into structures (ConstructionWorld::structures()), in the order of their first pieces.
	[[nodiscard]] std::vector<StructureGroup> groupStructures(const ConstructionWorld& world);

	// Every piece `frame` reaches whole, as one group read in `frame`: what a tool or a check working in a frame at its
	// subject reads (a validator, a snap, a drawn wall's outline). A piece the frame does not reach whole is left out, so a
	// check at one end of a structure near its full span can miss a piece at the other.
	[[nodiscard]] StructureGroup piecesInReach(const ConstructionWorld& world, const world::Frame& frame);

	// Whether a piece through `points` keeps the structure it joins within a structure's span, foundations `ignoreA`
	// and `ignoreB` taken out first (ConstructionWorld's commit gate).
	[[nodiscard]] bool pieceFitsAStructure(
		const ConstructionWorld& world, const world::PointRing& points, FoundationId ignoreA, FoundationId ignoreB
	);

	// The frame a stored ring is read in: the one at its first vertex. The ring must not be empty.
	[[nodiscard]] world::Frame ringFrame(const world::PointRing& ring);

	// A stored point or ring in `frame`'s millimetres; nullopt where the frame does not reach all of it.
	[[nodiscard]] std::optional<geometry::Vec2i64> inFrame(const world::Frame& frame, const world::WorldPoint& point);
	[[nodiscard]] std::optional<geometry::Ring>	   inFrame(const world::Frame& frame, const world::PointRing& ring);

	// `to` less `from` in millimetres, the short way round on a sheet that wraps: exact for lattice points up to
	// 9,000 km apart, and the same whichever frame would read them.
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
