#pragma once

#include <construction/ConstructionWorld.h>
#include <construction/OpeningGeometry.h>

#include <core/Vec2i64.h>
#include <globe/Frame.h>
#include <polygon/Polygon.h>

#include <span>
#include <unordered_map>
#include <vector>

namespace vision::globe {

	// What stands in one structure's way of sight, in whole millimetres of the structure's own frame.
	struct StructureOutline {
		// The solid on the left by the flat tests.
		struct Edge {
			geometry::Vec2i64		from;
			geometry::Vec2i64		to;
			construction::SegmentId wall = construction::kInvalidSegment;

			bool operator==(const Edge&) const = default;
		};

		// A built door or window. It is seen where either face of its wall across it is, so each face's stretch is kept, a hair
		// outside the face.
		struct Opening {
			struct Face {
				geometry::Vec2i64 start;
				geometry::Vec2i64 end;

				bool operator==(const Face&) const = default;
			};

			construction::OpeningId id = construction::kInvalidOpening;
			Face					left;
			Face					right;

			bool operator==(const Opening&) const = default;
		};

		std::vector<std::vector<Edge>> graphs; // one for each set of walls that meet, its closed loops
		std::vector<geometry::Ring>	   joins;  // the pieces that bridge walls of two graphs
		std::vector<Opening>		   openings;

		bool operator==(const StructureOutline&) const = default;
	};

	struct BuiltWall {
		construction::SegmentId id = construction::kInvalidSegment;
		geometry::Vec2i64		start;
		geometry::Vec2i64		end;
	};

	// The outline of a structure's built walls, given where they run in its frame, by the rules of the drawn ones: what a
	// transparent opening leaves open is a gap in it. `builtOpenings` and `allOpenings` are construction::openingGapsBySegment
	// with builtOnly and with no filter, once for the whole world. Two graphs that touch share no corner, and in an eye's frame
	// each is rounded by itself, so a line can slip between them by a millimetre: the joins shut that.
	using OpeningGapsByWall = std::unordered_map<construction::SegmentId, construction::OpeningGaps>;
	StructureOutline structureOutline(
		const geometry::globe::Planet&		   planet,
		const geometry::globe::Frame&		   frame,
		const construction::ConstructionWorld& world,
		std::span<const BuiltWall>			   builtWalls,
		const OpeningGapsByWall&			   builtOpenings,
		const OpeningGapsByWall&			   allOpenings
	);

} // namespace vision::globe
