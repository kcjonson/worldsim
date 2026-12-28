#pragma once

// What holds a chunk (docs/technical/world-coordinates.md section 9): the kinds of holder, and a mover's two ranges.

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace world {

	/// Who holds a chunk. The nav mesh grows only under a Mover's hold and the Landing's; View is the camera's.
	enum class HoldKind : uint8_t { Mover, Building, Furniture, Crate, Site, Field, Landing, View };

	inline constexpr std::size_t kHoldKindCount = 8;
	static_assert(kHoldKindCount == static_cast<std::size_t>(HoldKind::View) + 1, "one count per kind, View last");

	/// A mover takes a chunk inside its near range and gives it back outside its far range, so a mover pacing a border
	/// regenerates nothing. The floors keep the placement data read for remembered targets: no mover holds less.
	inline constexpr float kMoverNearFloorMeters = 128.0F;
	inline constexpr float kMoverFarFloorMeters = 256.0F;

	/// The metres a mover of range R takes (the larger of the floor and R) and keeps (the larger of the floor and 2R), so
	/// far is never below near.
	[[nodiscard]] inline float moverNearRange(float rangeMeters) {
		return std::max(kMoverNearFloorMeters, rangeMeters);
	}
	[[nodiscard]] inline float moverFarRange(float rangeMeters) {
		return std::max(kMoverFarFloorMeters, 2.0F * rangeMeters);
	}

} // namespace world
