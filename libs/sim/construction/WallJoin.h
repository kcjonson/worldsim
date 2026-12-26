#pragma once

// WallJoin
//
// The one rule for where two walls meet (building-construction architecture, "How walls join"). Walls are
// centre lines between integer-millimetre vertices, and a point a player places on a wall's line is rounded to
// the millimetre, so it is almost never exactly on the integer segment between that wall's rounded ends. A wall
// end that rests on another wall's line to within the join tolerance meets it there as a T-junction, and a wall
// whose line passes that close to another wall's end meets it at that end. The meeting point is always one of
// the four ends, a point that already exists; the wall it lands on is split there by the commit.
//
// A stored wall is measured against the line it was drawn as (WallSegment::lineStart, lineEnd), not against
// the piece between its current vertices, so walls joining it one after another never walk its vertices off
// that line.
//
// The validator, the commit, and the tools' pre-checks all read this file; nothing else decides it.

#include "ConstructionWorld.h"
#include "StructureFrame.h"

#include <core/Vec2d.h>
#include <core/Vec2i64.h>
#include <world/coordinates/Frame.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace construction {

	// The join tolerance, squared: a wall end joins a wall whose centre line is at most sqrt(2) mm from it. Each
	// rounding to the millimetre moves a point up to sqrt(2)/2 mm, and a junction carries two: the arriving end,
	// and the ends of the wall it arrives on (or, for a flush wall drawn later, the partition end and the flush
	// wall's own rounded corners, each up to sqrt(2)/2 mm off the one flush line).
	inline constexpr std::int64_t kWallJoinToleranceSquaredMillimeters = 2;
	// The least whole distance whose square is at least `squared`.
	constexpr std::int64_t wholeDistanceCovering(std::int64_t squared) {
		std::int64_t distance = 0;
		while (distance * distance < squared) {
			++distance;
		}
		return distance;
	}
	// The same tolerance as a whole distance, rounded up.
	inline constexpr std::int64_t kWallJoinToleranceMm = wholeDistanceCovering(kWallJoinToleranceSquaredMillimeters);

	// How far rounding to the millimetre can turn the angle between two walls, in degrees, when neither is shorter
	// than `shortestWallMillimeters`. Each end lands up to sqrt(2)/2 mm from where it was drawn, so one end moves
	// at most sqrt(2) mm relative to the other and a wall drawn L long turns by at most asin(sqrt(2) / L), with L
	// at least the shortest wall less sqrt(2); an angle between two walls carries two such turns. A wall's corner
	// or junction is refused only when it measures tighter than the junction angle by more than this, so one drawn
	// at the junction angle is never refused for its rounding. At the default shortest wall, 0.5 m, it is 0.33
	// degrees. It follows the configured shortest wall rather than being a fixed number, so it stays a bound if that
	// setting changes.
	double wallAngleRoundingDegrees(std::int64_t shortestWallMillimeters);

	enum class WallMeeting {
		Apart,		 // no meeting point: bands and clearances decide
		Joined,		 // one meeting point: a shared vertex, or a T-junction to split there
		Crossing,	 // the centre lines cross each other's interiors by more than the tolerance
		Overlapping, // they run along each other: collinear, or meeting within the tolerance at more than one point
	};

	struct WallContact {
		SegmentId		  wall = kInvalidSegment;
		WallMeeting		  meeting = WallMeeting::Apart;
		geometry::Vec2i64 meetingPoint{}; // when Joined: an end of one of the two walls
	};

	// Whether `point` rests on the interior of the wall from `start` to `end`: its foot falls strictly between the
	// ends, it is within the join tolerance of the line, and it is farther than the tolerance from either end. A
	// point that near an end without being on it is a near miss and rests on nothing, since a junction there
	// would leave a piece of wall no longer than the rounding.
	bool restsOnWallInterior(const geometry::Vec2i64& point, const geometry::Vec2i64& start, const geometry::Vec2i64& end);

	// The same for a stored wall, measured against the line it was drawn as. `point` is millimetres in `frame`; a
	// wall the frame does not reach rests under nothing in it.
	bool restsOnWallInterior(const geometry::Vec2i64& point, const ConstructionWorld& world, const world::Frame& frame, const WallSegment& wall);

	// The wall in `world` that a wall ending at `end` lands on the interior of, or kInvalidSegment: none when `end`
	// is a vertex (it joins there), the wall whose drawn line it is exactly on, else the one wall it rests on. An
	// end resting on two walls is near their meeting and joins neither, so the walls' bands decide.
	SegmentId wallUnderEnd(const ConstructionWorld& world, const world::Frame& frame, const geometry::Vec2i64& end);

	// A wall end whose square cap comes to another wall's face, short of it or into it by no more than
	// kSeamSlackMm, is meant to join it: the snapping carries the end on to `offsetMillimeters` from the start of that
	// wall's drawn line. A free end left nearer a wall than the clearance, touching it or not, is refused
	// (ConstructionValidator::checkWallClearance), so none is drawn touching and not joined.
	struct FaceMeeting {
		SegmentId		wall = kInvalidSegment;
		geometry::Vec2d offsetMillimeters;
	};

	// Whether the cap at `end` of a wall from `from`, `halfThicknessMm` to each side, comes to the face of the wall
	// `other`, itself `otherHalfThicknessMm`: where the wall carried on meets that wall's drawn line, as millimetres from
	// `other.lineStart`, or the wall's own end where the cap only half covers it. Nothing where the cap clears the wall, or
	// the two would meet more sharply than walls may join. `from` equal to `end` is a wall not begun, taken as square to the
	// other.
	std::optional<geometry::Vec2d> meetsFace(
		const geometry::Vec2i64& from, const geometry::Vec2i64& end, std::int64_t halfThicknessMm, const WallInFrame& other,
		std::int64_t otherHalfThicknessMm
	);

	// The nearest such wall on `host`; none when `end` joins a wall as it is.
	std::optional<FaceMeeting> faceUnderEnd(
		const ConstructionWorld& world, const world::Frame& frame, const geometry::Vec2i64& from, const geometry::Vec2i64& end,
		std::int64_t halfThicknessMm, FoundationId host
	);

	// How the wall from `start` to `end` meets the wall from `otherStart` to `otherEnd`, the two alone.
	WallContact
	meetWall(const geometry::Vec2i64& start, const geometry::Vec2i64& end, const geometry::Vec2i64& otherStart, const geometry::Vec2i64& otherEnd);

	// How a wall from `start` to `end`, not yet committed, meets each wall in `world`, in segments() order (so the
	// contact with the wall at segments()[i] is at index i). An end joins only the wall wallUnderEnd names, or a
	// wall it is an end of. Ends and meeting points are millimetres in `frame`; a wall it does not reach is Apart.
	std::vector<WallContact>
	meetWalls(const ConstructionWorld& world, const world::Frame& frame, const geometry::Vec2i64& start, const geometry::Vec2i64& end);

} // namespace construction
