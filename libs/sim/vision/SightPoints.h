#pragma once

// Where sight's millimetres come from (world-coordinates.md 13.1). Sight, the seen record, and the occluders it reads
// all compute in integer millimetres; a world point reaches them through these two calls and nothing else, so the
// frame they measure in is decided here once.
//
// They are the sheet millimetres nav's mesh holds (nav::sheetMillimeters), the form the placed occluders already come
// in. On the landing-laid sheet those are the play frame's millimetres, so nothing sight decides changes there. The seen
// record is one mesh in them, never cut by chunk (world-coordinates.md decision 32), and takes the sheet's period at
// step 17 with nav's mesh; reads already lift by it (nearestCopy).

#include "nav/NavCoords.h"

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>

#include <core/IntegerDivision.h>
#include <core/Period.h>
#include <core/Vec2i64.h>

#include <cmath>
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

	inline constexpr std::int64_t kChunkMillimeters = static_cast<std::int64_t>(world::kChunkSize) * 1000;

	// The chunk `point` lies in as the chunk manager and placement's processed set number it: by sight's millimetres, so
	// west of a wrapping sheet's seam meridian the column counts down from -1 rather than wrapping, the play frame's
	// numbering until step 17. The grid's own chunk() wraps it, and names no chunk the manager holds there.
	[[nodiscard]] inline world::ChunkCoordinate chunkOf(world::WorldPoint point) {
		const geometry::Vec2i64 millimeters = millimetersOf(point);
		return {world::Sheet::Main,
				static_cast<std::int32_t>(geometry::floorDiv(millimeters.x, kChunkMillimeters)),
				static_cast<std::int32_t>(geometry::floorDiv(millimeters.y, kChunkMillimeters))};
	}

	// Calls visit(ChunkCoordinate) for each chunk the box of `radiusMeters` round `center` meets, numbered as chunkOf
	// does, row by row from the south and west to east in each.
	template <typename Visit> void forEachChunkNear(world::WorldPoint center, float radiusMeters, Visit&& visit) {
		const geometry::Vec2i64 middle = millimetersOf(center);
		const auto				reach = static_cast<std::int64_t>(std::ceil(static_cast<double>(radiusMeters) * 1000.0));
		const std::int64_t		west = geometry::floorDiv(middle.x - reach, kChunkMillimeters);
		const std::int64_t		east = geometry::floorDiv(middle.x + reach, kChunkMillimeters);
		const std::int64_t		south = geometry::floorDiv(middle.y - reach, kChunkMillimeters);
		const std::int64_t		north = geometry::floorDiv(middle.y + reach, kChunkMillimeters);
		for (std::int64_t row = south; row <= north; ++row) {
			for (std::int64_t column = west; column <= east; ++column) {
				visit(world::ChunkCoordinate{world::Sheet::Main, static_cast<std::int32_t>(column), static_cast<std::int32_t>(row)});
			}
		}
	}

	// `millimeters` as read from `reference`: the copy of it nearest the reference on a sheet that wraps.
	[[nodiscard]] inline geometry::Vec2i64 nearestCopy(const geometry::Vec2i64& millimeters, const geometry::Vec2i64& reference) {
		return geometry::lift(millimeters, reference, periodMillimeters());
	}

} // namespace vision
