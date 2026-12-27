#pragma once

// Opening footprint geometry shared by the interim opening render (DrawingSystem),
// opening selection (SelectionSystem), and the navmesh input builder (NavInputBuilder).
// They all need the same oriented rectangle an opening occupies on its host wall, so
// the math lives here once: the band over the opening's centerline sub-span
// [t - halfW/L, t + halfW/L], offset by the wall's half-thickness. Integer
// millimeters throughout (the topology's space). The placement range, where an
// opening may sit on its wall, is here too, so the opening tool's snap, the
// validator, and the dev verb share one rule, and so is the span each opening leaves
// open along its wall (openingGapsBySegment), which the wall render, nav, and sight all cut at.

#include "construction/ConstructionWorld.h"
#include "construction/WallJoin.h"

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <offset/WallOffset.h>
#include <polygon/Polygon.h>

#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace assets {
	struct OpeningTypeDef;
	struct OpeningThickness;
}

namespace construction {

	/// Half the segment's thickness preset in mm, or 0 when the preset is unknown.
	[[nodiscard]] std::int64_t halfThicknessMm(const WallSegment& wall);

	/// Whether a door or window of `thickness` may sit in `wall`: it is no thicker than the wall's
	/// preset. The validator's rule and the one the door and window tools offer presets by. A wall
	/// whose preset is unknown has no band, so nothing is thicker than it.
	[[nodiscard]] bool openingFitsWall(const assets::OpeningThickness& thickness, const WallSegment& wall);

	/// Where along a wall segment an opening of one width may have its centre: every
	/// part of it at least the margin clear of each end of the segment's drawn band,
	/// which a corner or junction cuts back from the vertex (far at an acute corner,
	/// not at all at a free end or a straight join). t is from v0 toward v1.
	struct OpeningRange {
		double lengthMeters = 0.0;
		double trimAtV0Meters = 0.0;
		double trimAtV1Meters = 0.0;
		float  minT = 0.0F;
		float  maxT = 0.0F;

		/// False when the trimmed band is too short to hold the opening and both margins.
		[[nodiscard]] bool fits() const { return minT <= maxT; }
	};

	/// The range for an opening `widthMeters` wide on `segment`, the band trims coming
	/// from geometry::resolveWallBands over the segment's connected wall graph twice: as it
	/// is drawn, blueprint and built walls alike (a near-straight join the offsetter redraws
	/// as a step trims far less than its miter would), and as nav sees it, the built walls
	/// alone, each end taking the larger trim. Whether a step is taken depends on the whole
	/// graph, so a blueprint can shrink a built wall's drawn trim below nav's. An unbuilt
	/// segment counts as built in nav's graph, the graph nav will cut its doors from once
	/// it is. When every other wall in the graph is built the two are one graph, resolved
	/// once. A segment with no thickness preset has no band and no trims, and one shorter
	/// than its corners fits nothing. Empty when the segment or one of its vertices is
	/// missing, or it has zero length.
	[[nodiscard]] std::optional<OpeningRange>
	openingRange(const ConstructionWorld& world, SegmentId segment, double widthMeters, double marginMeters);

	/// Whether a new wall leaves room for the joins it makes, and if not, what ran out.
	enum class JoinRoom {
		Enough,
		WallTooShort,	 // a whole wall, as drawn: the new one or one joined to it
		JoinsTooClose,	 // a piece of a longer wall, between two joins
		WallEndTooClose, // a piece of a longer wall, between the new join and a free end
	};

	/// Whether the offsetter resolves every wall joined to a new one once it is committed, worked without committing it:
	/// `newPieces` is the new wall, split where it joins others on its way, and `contacts` its meetings with every wall
	/// of `world` (meetWalls, in `frame`), each joined wall split where the commit would split it. A wall or a corner
	/// that already had no room as the walls stand is not the new wall's doing, and is passed over; one that had is not.
	[[nodiscard]] JoinRoom roomForJoins(
		const ConstructionWorld&				  world,
		const world::Frame&						  frame,
		const std::vector<geometry::WallSegment>& newPieces,
		const std::vector<WallContact>&			  contacts
	);

	/// Whether people walk through the opening: its type is pathable. False for a type the registry does not hold.
	[[nodiscard]] bool isDoor(const Opening& opening);

	/// The middle of the opening on its wall's centreline; nowhere when its wall is not in `world`.
	[[nodiscard]] world::WorldPoint openingMiddle(const ConstructionWorld& world, const Opening& opening);

	/// The oriented footprint of an opening in `frame`'s millimetres (CCW, 4 verts; empty where the frame does not reach its wall):
	/// the wall-thickness rectangle centered on the opening, sized to its clear
	/// width along the wall. Empty when geometry is missing or degenerate (unknown
	/// segment/type, zero-length segment, zero half-thickness).
	[[nodiscard]] geometry::Ring openingFootprint(const ConstructionWorld& world, const world::Frame& frame, const Opening& opening);

	/// The point `distanceMm` along the line from `from` toward `to`, to the nearest millimetre: where the ends of
	/// an opening's clear width lie on its wall's centreline, for its footprints and its notch alike.
	[[nodiscard]] geometry::Vec2i64 pointAlong(geometry::Vec2i64 from, geometry::Vec2i64 to, std::int64_t distanceMm);

	/// Half the opening's thickness preset in mm, or 0 when the preset is unknown.
	[[nodiscard]] std::int64_t openingHalfThicknessMm(const Opening& opening);

	/// The leaf's or glass's own footprint: openingFootprint's clear width at the opening's own thickness,
	/// centred in the wall. Empty where openingFootprint is, and for an unknown thickness preset.
	[[nodiscard]] geometry::Ring openingLeafFootprint(const ConstructionWorld& world, const world::Frame& frame, const Opening& opening);

	/// Which openings openingGapsBySegment reads.
	struct OpeningGapFilter {
		bool doorsOnly = false; // pathable openings only, else windows too
		bool builtOnly = false; // Built openings only, else blueprints too
	};

	/// The centerline spans a segment's openings leave open, in whole mm from its v0 end,
	/// and in step with them the opening each belongs to and its type, in the world's opening order. An
	/// opening at t with clear width w on a segment of length L spans t*L -/+ w/2, rounded;
	/// geometry::wallSpans and wallPiecesAndOutline clamp and merge them.
	struct OpeningGaps {
		std::vector<geometry::WallGap>				gaps;
		std::vector<OpeningId>						openings;
		std::vector<const assets::OpeningTypeDef*> types; // never null; the registry's, valid until it reloads
	};

	/// The gaps of every segment, one walk over the openings, by segment id. A
	/// segment the filter leaves no opening on may be missing or hold none.
	[[nodiscard]] std::unordered_map<SegmentId, OpeningGaps> openingGapsBySegment(const ConstructionWorld& world, OpeningGapFilter filter);

	/// The bands of one connected set of walls as they are drawn, walked round, looked past, and kept clear of by items:
	/// `ids` names each of `walls` (kInvalidSegment for one not in the world), and `openings` is openingGapsBySegment
	/// with no filter. Openings not built yet count, so none is ever placed with a corner in it at any stage of building.
	/// openingRange and roomForJoins leave the openings out instead, asking what the corners take on their own.
	[[nodiscard]] geometry::WallBands wallBandsClearOfOpenings(
		const std::vector<geometry::WallSegment>&		   walls,
		std::span<const SegmentId>						   ids,
		const std::unordered_map<SegmentId, OpeningGaps>& openings
	);

} // namespace construction
