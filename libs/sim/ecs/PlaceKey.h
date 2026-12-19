#pragma once

// The place key: what remembered places, claims, loose piles, and route verdicts name a thing at a place by
// (docs/technical/world-coordinates.md section 5): the point's 0.1 m cell on its sheet, and the thing's definition.

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>

namespace ecs {

	using PlaceKey = std::uint64_t;

	inline constexpr world::CellSize kPlaceKeyCellSize = *world::CellSize::fromMillimeters(100);

	/// The cell's column and row keep their low 32 bits: 0.1 m cells repeat only 429,000 km apart, past any sheet.
	[[nodiscard]] inline PlaceKey placeKey(world::WorldPoint point, std::uint32_t defNameId) {
		const world::WorldCell cell = world::WorldGrid::active().cell(point, kPlaceKeyCellSize);
		const PlaceKey packed = (static_cast<PlaceKey>(static_cast<std::uint32_t>(cell.column)) << 32) | static_cast<std::uint32_t>(cell.row);
		return packed ^ (static_cast<PlaceKey>(defNameId) * 0x9e3779b97f4a7c15ULL) ^ (static_cast<PlaceKey>(cell.sheet) * 0xc2b2ae3d27d4eb4fULL);
	}

} // namespace ecs
