#pragma once

// A wall graph's plan shape as the wall views draw it (docs/technical/rendering/walls-with-height.md, section 4):
// its segments, bands, uncut footprint, tapers, the openings on its walls, and the seam closures that join it to the
// walls of a foundation beside its own, in integer millimetres, with no renderer and no ECS read.

#include "construction/ConstructionWorld.h"

#include <core/Vec2i64.h>
#include <offset/WallOffset.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace construction {

	/// An opening on a wall, drawn over its wall: where its clear width runs on the centreline, how far its leaf or
	/// glass stands from that line on each side, and where it starts and ends up the wall.
	struct WallNotchSpec {
		OpeningId		  opening = kInvalidOpening;
		SegmentId		  segment = kInvalidSegment;
		geometry::Vec2i64 from;
		geometry::Vec2i64 to;
		std::int64_t	  wallHalfMm = 0;
		std::int64_t	  openingHalfMm = 0;
		std::int64_t	  sillMm = 0;
		std::int64_t	  headMm = 0;
		bool			  door = false;
		bool			  built = false;
	};

	/// A wall end that a seam closure closes (SeamClosure.h: end to end, or against the side of a wall): the fill
	/// that closes it, and how far the wall's centre line runs on past that end to the wall across the seam, to that
	/// wall's end or to its near face. A wall drawn as a line reads it (section 7.5).
	struct WallSeamEnd {
		std::size_t	 segment = 0; // index into the shape's segments
		bool		 atB = false; // which end of its geometry segment
		std::size_t	 fill = 0;	  // index into the shape's fills
		std::int64_t reachMm = 0;
	};

	struct WallGraphShape {
		std::vector<SegmentId>				 segments; // ascending
		std::vector<geometry::WallSegment>	 geometrySegments; // as resolveWallBands took them, in step with segments
		geometry::WallBands					 bands;
		/// The ground its seam closures make wall (section 5.7): each closure's fill less the bands and junctions it
		/// overlaps, a ring a piece, with the walls it joins as indices into `segments`. Part of the footprint.
		std::vector<geometry::WallFill> fills;
		std::vector<WallSeamEnd>		seamEnds;
		std::vector<geometry::OutlineEdge>	 footprint; // uncut outline loops; empty when the bands are rejected
		std::vector<std::int64_t>			 taperMm;	// per segment, taperFraction * thickness
		std::vector<WallNotchSpec>			 notches;	// its openings, by segment and then in the world's opening order
		std::vector<std::uint8_t>			 built;		// per segment
		geometry::Vec2i64					 origin;	// the footprint's lexicographically smallest vertex
		std::uint64_t						 footprintHash = 0;
		std::uint64_t						 shapeHash = 0; // footprint, tapers, notches, states

		/// False for a graph resolveWallBands rejects: it has no footprint and keeps the rejected-graph drawing.
		[[nodiscard]] bool accepted() const { return geometry::bandsAccepted(bands); }
	};

	/// Every wall graph of the world, in a stable order (by smallest segment id), rejected ones included: the walls
	/// connected through shared vertices, and through the seam closures between accepted graphs, among built walls
	/// (seamClosures with SeamWalls::Built) and then among every wall (SeamWalls::Every), so walls on two foundations
	/// that close a seam are one shape with the closure's ground in it. A segment with a missing vertex or an
	/// unknown thickness preset is left out.
	[[nodiscard]] std::vector<WallGraphShape> wallGraphShapes(const ConstructionWorld& world, double taperFraction);

	/// Segments of one graph at one drawn height, all built, all blueprints going up, or all blueprints being taken
	/// down, connected through shared vertices and the shape's fills.
	struct WallRegion {
		std::vector<std::size_t> members; // indices into the shape's segments, ascending
		std::uint16_t			 heightSteps = 0;
		bool					 blueprint = false; // its walls are not built
		/// Its walls are blueprints being taken down again: what stands of them runs down as a built wall's does,
		/// with no wireframe (section 7.8).
		bool takenDown = false;
	};

	/// The shape's regions, by each segment's height in steps, by whether it is built, and by whether it is a
	/// blueprint being taken down (`takenDown`, per segment and set for blueprints alone, or empty for none), ordered
	/// by their lowest member. A blueprint is never in a built wall's region, whatever its step, and one being taken
	/// down never in the region of one going up.
	[[nodiscard]] std::vector<WallRegion> wallRegions(
		const WallGraphShape& shape, std::span<const std::uint16_t> heightSteps, std::span<const std::uint8_t> takenDown = {}
	);

	/// The most steps a wall's height is drawn in: the view config's range of heightStepMeters and the
	/// constraints' of wallHeightMeters allow no more.
	inline constexpr std::uint16_t kMaxWallHeightSteps = 1000;

	/// A full wall's height in steps of `heightStepMeters` (section 5.6): their ratio rounded, from 1 to
	/// kMaxWallHeightSteps.
	[[nodiscard]] std::uint16_t wallFullHeightSteps(float wallHeightMeters, float heightStepMeters);

	/// The step a wall is drawn at with `progress` (0 to 1) of its work done: that share of `fullSteps`, rounded.
	/// Progress that is no number is none.
	[[nodiscard]] std::uint16_t wallHeightSteps(float progress, std::uint16_t fullSteps);

} // namespace construction
