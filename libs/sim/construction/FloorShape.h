#pragma once

// What the built floors are, for whatever draws them (walls-with-height 17.3, 17.4): which way a foundation's
// boards run, and the built foundations grouped where they touch, each group with its one floor, its seams, and
// the other floors close enough to cut its step's faces. Plan geometry in millimetres, no renderer.

#include "construction/ConstructionWorld.h"

#include <boolean/RingBoolean.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>
#include <polygon/Region.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace construction {

	/// The two numbers of the board direction rule, from `constraints.xml`.
	struct FloorDirectionRule {
		/// `floorDirectionToleranceMeters`: straight runs within this of the longest count as tied, and a bounding
		/// rectangle whose sides are within this of each other has no long side.
		std::int64_t toleranceMm = 0;
		/// `floorDirectionMinimumRunMeters`: a longest straight run under this does not set the direction; the
		/// outline's smallest enclosing rectangle does.
		std::int64_t minimumRunMm = 0;
	};

	/// The rule the running construction constraints give.
	[[nodiscard]] FloorDirectionRule floorDirectionRule();

	/// The rectangle of least area round a ring. It has a side along an edge of the ring's convex hull.
	struct MinimumAreaRectangle {
		/// The hull edge its `alongMm` side lies along, as the hull holds it (counter-clockwise).
		geometry::Vec2i64 direction;
		/// Its side along `direction`, and the side across it.
		double alongMm = 0.0;
		double acrossMm = 0.0;
	};

	/// The least-area rectangle over the edges of `geometry::convexHull` of the ring: of two of one area, the one on
	/// the earlier hull edge. Zero sides for a ring with no area.
	[[nodiscard]] MinimumAreaRectangle minimumAreaRectangle(const geometry::Ring& ring);

	/// Which way a foundation's boards run: a direction in millimetres, folded so that x > 0, or x == 0 and y > 0.
	///
	/// 1. Consecutive edges on one line (within 2 mm, `geometry::joinCollinearEdges`) are joined into runs.
	/// 2. If the longest run is at least `minimumRunMm`, the candidates are every run within `toleranceMm` of its
	///    length. If it is shorter, the direction comes from `minimumAreaRectangle`: exactly east to west, (1, 0),
	///    when its two sides are within `toleranceMm` of each other, else its long side, the one candidate.
	/// 3. Of the candidates, the one whose bearing, folded into [0, 180) degrees, is closest to 90 (east to west),
	///    compared exactly on the integer vectors; of two equally close, the smaller folded bearing, a run from
	///    south-west to north-east.
	[[nodiscard]] geometry::Vec2i64 floorDirectionOf(const geometry::Ring& ring, const FloorDirectionRule& rule);

	/// The boards' direction of a floor in frame `from`, as `to` has it.
	[[nodiscard]] geometry::Vec2i64
	floorDirectionIn(const world::Frame& from, const world::Frame& to, const geometry::Vec2i64& direction);

	/// A direction's bearing in degrees clockwise from north, folded into [0, 180): 90 runs east to west, 0 north to
	/// south.
	[[nodiscard]] double floorBearingDegrees(const geometry::Vec2i64& direction);

	struct FloorMember {
		FoundationId	  id = kInvalidFoundation;
		/// The foundation's outline and holes with the corners of every touching member that lie on its outline inserted, so a
		/// stretch two members share is shared corner for corner.
		geometry::Ring	  ring;
		std::vector<geometry::Ring> holes;
		std::string		  material;
		geometry::Vec2i64 floorDirection;
	};

	/// Built foundations that touch, drawn as one floor.
	struct FloorGroup {
		std::vector<FloorMember>					  members;	  // ascending id
		std::vector<geometry::RegionPolygon>		  floor;	  // the members' union
		std::vector<std::array<geometry::Vec2i64, 2>> seams;	  // the stretches two members share
		std::vector<geometry::RegionPolygon>		  neighbours; // other groups' built floors within the face reach of the floor
		geometry::Vec2i64							  origin;	  // the floor's lexicographically smallest vertex
		world::WorldPoint							  originPoint; // `origin` as a world point
		std::uint64_t								  shapeHash = 0; // members' ids, rings, materials, directions, and neighbours' rings
	};

	/// Every Built foundation of `structure`, grouped where two touch (`geometry::regionsTouch` at
	/// kFoundationTouchToleranceMm), in ascending order of each group's least id. `faceReachMm` is how far below a
	/// floor its step's face can reach, over every detail level: another group's floor within it is the group's
	/// neighbour. Geometry is in the structure's frame's millimetres.
	[[nodiscard]] std::vector<FloorGroup>
	floorGroups(const ConstructionWorld& world, const StructureGroup& structure, std::int64_t faceReachMm);

	/// A hash of everything floorGroups reads of the world: each Built foundation's id, rings, material, and board
	/// direction. A wall, an opening, or a blueprint foundation moves ConstructionWorld::version() and leaves this
	/// as it was, so a reader that keeps the groups asks for them again only when it moves.
	[[nodiscard]] std::uint64_t builtFloorsHash(const ConstructionWorld& world);

} // namespace construction
