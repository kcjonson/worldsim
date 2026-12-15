#pragma once

// The single place the navmesh pipeline crosses the meters<->millimeters boundary.
// Game data (entity positions, tile sizes) is float meters; committed geometry and
// the navmesh are integer millimeters (geometry::Vec2i64). Every conversion in the
// nav extractors routes through these inlines so the rounding rule lives in one
// spot and is trivially auditable. tile == meter in this game (kTileSize = 1.0), so
// a tile coordinate is a meter coordinate is a *1000 mm coordinate.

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

	inline geometry::Vec2i64 toMm(glm::vec2 meters) {
		return {
			std::llround(static_cast<double>(meters.x) * static_cast<double>(geometry::kMillimetersPerMeter)),
			std::llround(static_cast<double>(meters.y) * static_cast<double>(geometry::kMillimetersPerMeter)),
		};
	}

	inline glm::vec2 toMeters(geometry::Vec2i64 mm) {
		return {
			static_cast<float>(static_cast<double>(mm.x) / static_cast<double>(geometry::kMillimetersPerMeter)),
			static_cast<float>(static_cast<double>(mm.y) / static_cast<double>(geometry::kMillimetersPerMeter)),
		};
	}

	// Chunk origin (its bottom-left tile corner) in mm. A chunk is kChunkSize tiles
	// on a side at kTileSize meters per tile; both are exact integers here, so the
	// origin is exact (no float intermediate). int64 multiply guards the large
	// products at far chunk coordinates.
	inline geometry::Vec2i64 chunkOriginMm(world::ChunkCoordinate coord) {
		const std::int64_t tilesPerChunk = static_cast<std::int64_t>(world::kChunkSize);
		return {
			static_cast<std::int64_t>(coord.x) * tilesPerChunk * geometry::kMillimetersPerMeter,
			static_cast<std::int64_t>(coord.y) * tilesPerChunk * geometry::kMillimetersPerMeter,
		};
	}

	// The period the mesh of a sheet takes: its width in millimetres on a sheet that wraps, else 0.
	inline std::int64_t sheetPeriodMillimeters(world::Sheet sheet) {
		const world::SheetExtent extent = world::WorldGrid::active().extent(sheet);
		return extent.wraps ? extent.highX / world::nanometers::kPerMillimeter : 0;
	}

	// A world point in the mesh's millimetres: the one way a point reaches the mesh
	// (nav-mesh-variable-resolution.md 4.13). Until world coordinates step 17 the game's mesh has
	// no period and lies in the play frame, so this is the point's sheet millimetres taken the
	// short way round from the sheet's origin, which on the landing-laid sheet are the point's own.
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
