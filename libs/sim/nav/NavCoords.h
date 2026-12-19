#pragma once

// Where world points and the navmesh's integer millimetres (geometry::Vec2i64) meet: a point
// reaches the mesh through sheetMillimeters and comes back through sheetPoint, and a span between
// two mesh points is read in metres through offsetMeters.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/Nanometers.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"

#include <core/Period.h>
#include <core/Vec2i64.h>

#include <glm/vec2.hpp>

#include <cmath>
#include <cstdint>

namespace nav {

	// A span in mesh millimetres (a box's size, or the gap between two mesh points), in metres.
	inline glm::vec2 offsetMeters(geometry::Vec2i64 spanMm) {
		return {
			static_cast<float>(static_cast<double>(spanMm.x) / static_cast<double>(geometry::kMillimetersPerMeter)),
			static_cast<float>(static_cast<double>(spanMm.y) / static_cast<double>(geometry::kMillimetersPerMeter)),
		};
	}

	// The period the mesh of a sheet takes: its width in millimetres on a sheet that wraps, else 0.
	inline std::int64_t sheetPeriodMillimeters(world::Sheet sheet) {
		const world::SheetExtent extent = world::WorldGrid::active().extent(sheet);
		return extent.wraps ? extent.highX / world::nanometers::kPerMillimeter : 0;
	}

	// A world point in the mesh's millimetres: the one way a point reaches the mesh
	// (nav-mesh-variable-resolution.md 4.13). The point's sheet millimetres taken the short way round from
	// the sheet's origin, which on the landing-laid sheet are the point's own. The mesh takes the sheet's
	// period and reads any copy; sight still compares these without lifting, so they stay unreduced until
	// sight takes the period too.
	inline geometry::Vec2i64 sheetMillimeters(world::WorldPoint point) {
		return geometry::relative(point.millimeters(), {0, 0}, sheetPeriodMillimeters(point.sheet()));
	}

	inline world::WorldPoint sheetPoint(world::Sheet sheet, geometry::Vec2i64 sheetMillimeters) {
		return world::WorldPoint::fromMillimeters(sheet, sheetMillimeters);
	}

	// A box on a sheet: its low corner in sheet millimetres, reduced, and its size.
	struct SheetBox {
		geometry::Vec2i64 low;
		geometry::Vec2i64 size;

		static SheetBox between(geometry::Vec2i64 lower, geometry::Vec2i64 upper, std::int64_t periodMm) {
			return {geometry::reduce(lower, periodMm), upper - lower};
		}
		geometry::Vec2i64 high() const { return low + size; }
		// Whether the point lies in the box, the point read from the box's low corner.
		bool holds(geometry::Vec2i64 pointMm, std::int64_t periodMm) const {
			const geometry::Vec2i64 p = geometry::lift(pointMm, low, periodMm);
			return p.x >= low.x && p.x <= low.x + size.x && p.y >= low.y && p.y <= low.y + size.y;
		}
	};

} // namespace nav
