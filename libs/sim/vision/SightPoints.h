#pragma once

// Where sight's millimetres come from (world-coordinates.md 13.1). Sight, the seen record, and the occluders it reads
// all compute in integer millimetres; a world point reaches them through these two calls and nothing else, so the
// frame they measure in is decided here once.
//
// They are the sheet millimetres nav's mesh holds (nav::sheetMillimeters), the form the placed occluders already come
// in, reduced by the sheet's period. On the landing-laid sheet those are millimetres from the landing. The seen record is
// one mesh in them, never cut by chunk (world-coordinates.md decision 32), and takes the sheet's period with nav's mesh.
// Every read that compares a point with a stored shape (an occluder, a body, a cell) takes the copy of one nearest the
// other (nearestCopy, geometry::liftShift), and what sight builds round an eye is in the eye's copy.

#include "nav/NavCoords.h"

#include <world/coordinates/WorldPoint.h>

#include <core/IntegerDivision.h>
#include <core/Period.h>
#include <core/Vec2i64.h>
#include <visibility/Visibility.h>

#include <cstdint>

namespace vision {

	[[nodiscard]] inline geometry::Vec2i64 millimetersOf(world::WorldPoint point) { return nav::sheetMillimeters(point); }

	[[nodiscard]] inline world::WorldPoint pointOf(geometry::Vec2i64 millimeters) {
		return nav::sheetPoint(world::Sheet::Main, millimeters);
	}

	// The millimetre at or below `point` on each axis, and at or above it.
	[[nodiscard]] inline geometry::Vec2i64 millimetersBelow(world::WorldPoint point) {
		const geometry::Vec2i64 nearest = millimetersOf(point);
		const glm::dvec2		past	= world::offsetExact(pointOf(nearest), point);
		return {nearest.x - (past.x < 0.0 ? 1 : 0), nearest.y - (past.y < 0.0 ? 1 : 0)};
	}

	[[nodiscard]] inline geometry::Vec2i64 millimetersAbove(world::WorldPoint point) {
		const geometry::Vec2i64 nearest = millimetersOf(point);
		const glm::dvec2		past	= world::offsetExact(pointOf(nearest), point);
		return {nearest.x + (past.x > 0.0 ? 1 : 0), nearest.y + (past.y > 0.0 ? 1 : 0)};
	}

	// The period sight's millimetres wrap at: the main sheet's width on a sheet that wraps, else 0.
	[[nodiscard]] inline std::int64_t periodMillimeters() { return nav::sheetPeriodMillimeters(world::Sheet::Main); }

	// The mean of `count` corners summing to `sum`, rounded down: moving every corner by the same whole millimetres moves
	// it by exactly that, wherever they lie. Division alone rounds toward zero, which moves it a millimetre differently
	// either side of the sheet's zero.
	[[nodiscard]] inline geometry::Vec2i64 meanOf(const geometry::Vec2i64& sum, std::int64_t count) {
		return {geometry::floorDiv(sum.x, count), geometry::floorDiv(sum.y, count)};
	}

	// `millimeters` as read from `reference`: the copy of it nearest the reference on a sheet that wraps.
	[[nodiscard]] inline geometry::Vec2i64 nearestCopy(const geometry::Vec2i64& millimeters, const geometry::Vec2i64& reference) {
		return geometry::lift(millimeters, reference, periodMillimeters());
	}

	// The segment moved east by `shiftMm`, the whole periods geometry::liftShift gives to take a stored shape to the
	// copy nearest a reader.
	[[nodiscard]] inline geometry::OccluderSegment shiftedEast(const geometry::OccluderSegment& segment, std::int64_t shiftMm) {
		return {{segment.a.x + shiftMm, segment.a.y}, {segment.b.x + shiftMm, segment.b.y}};
	}

} // namespace vision
