#pragma once

// How long the simulation's updates are, for what is counted in updates.

#include <cstdint>

namespace ticks {

	/// Taken as such by whatever counts updates. An update lasts as long as the frame it belongs to, so at another frame rate
	/// a count takes that much longer or shorter.
	inline constexpr double kUpdatesPerSecond = 60.0;

	/// The updates in so many seconds, to the nearest.
	constexpr std::uint32_t updatesFor(double seconds) {
		return static_cast<std::uint32_t>(seconds * kUpdatesPerSecond + 0.5);
	}

} // namespace ticks
