#pragma once

#include <construction/ConstructionWorld.h>
#include <construction/OpeningGeometry.h>

#include <core/Vec2i64.h>
#include <globe/Frame.h>
#include <polygon/Polygon.h>

#include <cstdint>
#include <map>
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
			// What stops sight there while it is shut, from jamb to jamb of `wall` by the wall's own corners, with the solid on its left. Empty for
			// one that sight passes even so, or that nobody goes through.
			geometry::Ring			leaf{};
			construction::SegmentId wall = construction::kInvalidSegment;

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

	// One set of walls that meet, as last worked out: its outline, and the rings that together are all of it, with the box round
	// them.
	struct WallGraphOutline {
		std::vector<StructureOutline::Edge> edges;
		std::vector<geometry::Ring>			solids;
		geometry::Vec2i64					low;
		geometry::Vec2i64					high;
	};
	// A structure's, each by the numbers it was worked out from: working one out takes long enough to show in a frame, and most
	// changes are to one of many.
	using WallGraphOutlines = std::map<std::vector<std::int64_t>, WallGraphOutline>;

	// The outline of a structure's built walls, given where they run in its frame, by the rules of the drawn ones: an opening
	// that sight or a colonist passes is a gap in it, a door too, open or shut. `builtOpenings` and `allOpenings` are
	// construction::openingGapsBySegment with builtOnly and with no filter, once for the whole world. Two graphs that touch
	// share no corner, and in an eye's frame each is rounded by itself, so a line can slip between them by a millimetre: the
	// joins shut that. `known` holds the graphs of the structure's last outline, and then this one's.
	using OpeningGapsByWall = std::unordered_map<construction::SegmentId, construction::OpeningGaps>;
	StructureOutline structureOutline(
		const geometry::globe::Planet&		   planet,
		const geometry::globe::Frame&		   frame,
		const construction::ConstructionWorld& world,
		std::span<const BuiltWall>			   builtWalls,
		const OpeningGapsByWall&			   builtOpenings,
		const OpeningGapsByWall&			   allOpenings,
		WallGraphOutlines&					   known
	);

} // namespace vision::globe
