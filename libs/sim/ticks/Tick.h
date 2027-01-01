#pragma once

// How long the simulation's updates are, for what is counted in updates.

#include <cstdint>

namespace ticks {

	/// The play in every update, whatever the game's speed or the frame rate: the speed decides how many updates run.
	inline constexpr float kSeconds = 0.05F;
	inline constexpr double kUpdatesPerSecond = 20.0;

	/// The updates in so many seconds of play, to the nearest.
	constexpr std::uint32_t updatesFor(double seconds) {
		return static_cast<std::uint32_t>(seconds * kUpdatesPerSecond + 0.5);
	}

} // namespace ticks
