#pragma once

// A wall graph's plan shape as the wall views draw it (docs/technical/rendering/walls-with-height.md, section 4):
// its segments, bands, uncut footprint, tapers, and the openings on its built walls, in integer millimetres, with
// no renderer and no ECS read.

#include "construction/ConstructionWorld.h"

#include <core/Vec2i64.h>
#include <offset/WallOffset.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace construction {

	/// An opening on a built wall, drawn over its wall: where its clear width runs on the centreline, how far its
	/// leaf or glass stands from that line on each side, and where it starts and ends up the wall.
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

	struct WallGraphShape {
		std::vector<SegmentId>				 segments; // ascending
		std::vector<geometry::WallSegment>	 geometrySegments; // as resolveWallBands took them, in step with segments
		geometry::WallBands					 bands;
		std::vector<geometry::OutlineEdge>	 footprint; // uncut outline loops; empty when the bands are rejected
		std::vector<std::int64_t>			 taperMm;	// per segment, taperFraction * thickness
		std::vector<WallNotchSpec>			 notches;	// openings on built segments, in the world's opening order
		std::vector<std::uint8_t>			 built;		// per segment
		geometry::Vec2i64					 origin;	// the footprint's lexicographically smallest vertex
		std::uint64_t						 footprintHash = 0;
		std::uint64_t						 shapeHash = 0; // footprint, tapers, notches, states

		/// False for a graph resolveWallBands rejects: it has no footprint and keeps the rejected-graph drawing.
		[[nodiscard]] bool accepted() const { return geometry::bandsAccepted(bands); }
	};

	/// Every connected wall graph of the world, in a stable order (by smallest segment id), rejected ones included.
	/// A segment with a missing vertex or an unknown thickness preset is left out.
	[[nodiscard]] std::vector<WallGraphShape> wallGraphShapes(const ConstructionWorld& world, double taperFraction);

	/// Segments of one graph at one drawn height, connected through shared vertices.
	struct WallRegion {
		std::vector<std::size_t> members; // indices into the shape's segments, ascending
		std::uint16_t			 heightSteps = 0;
	};

	/// The shape's regions, by each segment's height in steps, ordered by their lowest member.
	[[nodiscard]] std::vector<WallRegion> wallRegions(const WallGraphShape& shape, std::span<const std::uint16_t> heightSteps);

} // namespace construction
