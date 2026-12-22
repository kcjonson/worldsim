#pragma once

// The place key: what remembered places, claims, loose piles, and route verdicts name a thing at a place by
// (docs/technical/world-coordinates.md section 5). It is the point's 0.1 m cell on its sheet and the thing's
// definition themselves, so two keys are equal exactly when the cell and the definition are.

#include <world/ChangeLog.h>
#include <world/coordinates/Sheet.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace ecs {

	struct PlaceKey {
		std::int64_t  column = 0;
		std::int64_t  row = 0;
		std::uint32_t defNameId = 0;
		world::Sheet  sheet = world::Sheet::Main;

		bool				 operator==(const PlaceKey&) const = default;
		std::strong_ordering operator<=>(const PlaceKey&) const = default;
	};

	inline constexpr world::CellSize kPlaceKeyCellSize = *world::CellSize::fromMillimeters(100);

	[[nodiscard]] inline PlaceKey placeKey(world::WorldPoint point, std::uint32_t defNameId) {
		const world::WorldCell cell = world::WorldGrid::active().cell(point, kPlaceKeyCellSize);
		return {.column = cell.column, .row = cell.row, .defNameId = defNameId, .sheet = cell.sheet};
	}

	/// Half a place key cell's diagonal, rounded up: how far the thing a key names stands from placeKeyCentre at most.
	inline constexpr float kPlaceKeyCentreReachMeters = 0.08F;
	static_assert(
		[] {
			constexpr double kCellMeters = static_cast<double>(kPlaceKeyCellSize.nanometers()) * 1e-9;
			constexpr double kReach = static_cast<double>(kPlaceKeyCentreReachMeters);
			return 4.0 * kReach * kReach >= 2.0 * kCellMeters * kCellMeters;
		}(),
		"the reach is at least half the cell's diagonal"
	);

	/// The middle of the key's cell.
	[[nodiscard]] inline world::WorldPoint placeKeyCentre(const PlaceKey& key) {
		constexpr std::int64_t kCellMillimeters = kPlaceKeyCellSize.nanometers() / 1'000'000;
		return world::WorldPoint::fromMillimeters(
			key.sheet, {key.column * kCellMillimeters + kCellMillimeters / 2, key.row * kCellMillimeters + kCellMillimeters / 2}
		);
	}

	/// The changes to a set of place keys, the last 1024 named once kept: a colonist's memory and route verdicts.
	using PlaceKeyChangeLog = world::ChangeLog<PlaceKey, 1024>;

} // namespace ecs

template <>
struct std::hash<ecs::PlaceKey> {
	[[nodiscard]] std::size_t operator()(const ecs::PlaceKey& key) const noexcept {
		const auto mix = [](std::uint64_t value) {
			value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
			value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
			return value ^ (value >> 31);
		};
		std::uint64_t hash = mix(static_cast<std::uint64_t>(key.column) + 0x9e3779b97f4a7c15ULL);
		hash = mix(hash ^ static_cast<std::uint64_t>(key.row));
		hash = mix(hash ^ ((static_cast<std::uint64_t>(key.defNameId) << 8) | static_cast<std::uint64_t>(key.sheet)));
		return static_cast<std::size_t>(hash);
	}
};
