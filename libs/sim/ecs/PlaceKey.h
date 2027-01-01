#pragma once

// The place key: what remembered places, claims, loose piles, and route verdicts name a thing at a place by
// (docs/technical/world-coordinates.md section 3). It is the point's 0.1 m cell and the thing's
// definition themselves, so two keys are equal exactly when the cell and the definition are.

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace ecs {

	struct PlaceKey : world::WorldCell {
		std::uint32_t defNameId = 0;

		bool				 operator==(const PlaceKey&) const = default;
		std::strong_ordering operator<=>(const PlaceKey&) const = default;
	};

	inline constexpr world::CellSize kPlaceKeyCellSize = *world::CellSize::fromMillimeters(100);

	[[nodiscard]] inline PlaceKey placeKey(world::WorldPoint point, std::uint32_t defNameId) {
		return {world::WorldGrid::active().cell(point, kPlaceKeyCellSize), defNameId};
	}

	/// How far the thing a key names stands from placeKeyCentre at most, rounded up.
	inline constexpr float kPlaceKeyCentreReachMeters = 0.09F;
	static_assert(static_cast<double>(kPlaceKeyCentreReachMeters) >= world::WorldGrid::metersFromCellCenter(kPlaceKeyCellSize));

	/// The middle of the key's cell, brought onto the ground: where that is the next cell over, its own key is another one.
	[[nodiscard]] inline world::WorldPoint placeKeyCentre(const PlaceKey& key) {
		return world::WorldGrid::active().cellCenter(key, kPlaceKeyCellSize);
	}

} // namespace ecs

template <>
struct std::hash<ecs::PlaceKey> {
	[[nodiscard]] std::size_t operator()(const ecs::PlaceKey& key) const noexcept {
		std::uint64_t hash = std::hash<world::WorldCell>{}(key) ^ (key.defNameId + 0x9e3779b97f4a7c15ULL);
		hash = (hash ^ (hash >> 30)) * 0xbf58476d1ce4e5b9ULL;
		hash = (hash ^ (hash >> 27)) * 0x94d049bb133111ebULL;
		return static_cast<std::size_t>(hash ^ (hash >> 31));
	}
};
