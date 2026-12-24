#pragma once

// The frames construction computes in (docs/technical/world-coordinates.md sections 4 and 5). A structure's pieces are
// stored in its own frame's millimetres. Read in that frame they are the stored numbers; read in any other, each corner
// is its place, rounded once.

#include "ConstructionWorld.h"

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace construction {

	// A new piece this close to a structure is built as part of it: farther than any join, seam, snap, or clearance
	// between two pieces reaches, so only structures begun apart can meet.
	inline constexpr std::int64_t kStructureJoinMillimeters = 64'000;

	// Whether every point, in a structure's own millimetres, is within a structure's reach of its frame's origin
	// (geometry::globe::kStructureReachMeters).
	[[nodiscard]] bool withinStructureReach(const geometry::Ring& points);

	// The structures with a piece within kStructureJoinMillimeters of `points` (millimetres in `frame`) on both axes, the
	// nearest first, and of two as near, the one whose frame is `frame`, then the one begun first.
	[[nodiscard]] std::vector<StructureId> structuresNear(const ConstructionWorld& world, const world::Frame& frame, const geometry::Ring& points);

	// How far apart the boxes of two rings of one frame are along the axis they are farther apart on; 0 where they meet.
	[[nodiscard]] std::int64_t gapBetweenBoxes(const geometry::Ring& ring, const geometry::Ring& other);

	// `points` of `from` in `to`'s millimetres: the same numbers where the frames are one, else each through its place;
	// nullopt where `to` does not reach them all.
	[[nodiscard]] std::optional<geometry::Ring> movedToFrame(const world::Frame& from, const world::Frame& to, const geometry::Ring& points);

	// Whether two floors stand on the same ground, both in one frame. A foundation of another structure was rounded in
	// other numbers, so an edge the two share can cross by a millimetre or two; its corners are put on the outline they
	// touch first.
	[[nodiscard]] bool sharesGround(const geometry::Ring& ring, const geometry::Ring& other, bool oneStructure);

	// How far one frame's axes are turned from another's, in radians: none on the flat map.
	[[nodiscard]] double turnBetween(const world::Frame& first, const world::Frame& second);

	// Every piece `frame` reaches whole, as one group read in `frame`: what a tool or a check working in a frame at its
	// subject reads (a validator, a snap, a drawn wall's outline).
	[[nodiscard]] StructureGroup piecesInReach(const ConstructionWorld& world, const world::Frame& frame);

	// The frame at the first point of a ring of places, for work on the ring alone. The ring must not be empty.
	[[nodiscard]] world::Frame ringFrame(const world::PointRing& ring);

	// A place or a ring of them in `frame`'s millimetres; nullopt where the frame does not reach all of it.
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

	// A stored removal in a frame's millimetres.
	struct RemovalInFrame {
		geometry::Ring piece;
		geometry::Ring outline;
	};

	// A piece of `world` in `frame`; nullopt where the frame does not reach it all, or a wall's vertex is missing.
	[[nodiscard]] std::optional<geometry::Ring> inFrame(const world::Frame& frame, const ConstructionWorld& world, const Foundation& foundation);
	[[nodiscard]] std::optional<RemovalInFrame> inFrame(const world::Frame& frame, const ConstructionWorld& world, const FloorRemoval& removal);
	[[nodiscard]] std::optional<geometry::Vec2i64> inFrame(const world::Frame& frame, const ConstructionWorld& world, const Vertex& vertex);
	[[nodiscard]] std::optional<WallInFrame>	   inFrame(const world::Frame& frame, const ConstructionWorld& world, const WallSegment& wall);

	// Vertex `id` of `world` in `frame`; nullopt where it is missing or out of the frame's reach.
	[[nodiscard]] std::optional<geometry::Vec2i64> vertexInFrame(const world::Frame& frame, const ConstructionWorld& world, VertexId id);

} // namespace construction
