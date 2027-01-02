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

	/// A clock in whole updates, from the play each update brings. In the game that is one (the float
	/// length is a hair over 0.05, which adds an update in months of play); a test's longer or shorter update counts for
	/// what it is.
	class Clock {
	  public:
		void advance(double seconds) {
			play += seconds;
			const std::uint64_t before = updates;
			updates = static_cast<std::uint64_t>(play * kUpdatesPerSecond + 0.5);
			lastPassed = static_cast<std::uint32_t>(updates - before);
		}

		[[nodiscard]] std::uint64_t now() const { return updates; }
		/// The updates the last advance() brought.
		[[nodiscard]] std::uint32_t passed() const { return lastPassed; }

	  private:
		double		  play = 0.0;
		std::uint64_t updates = 0;
		std::uint32_t lastPassed = 0;
	};

} // namespace ticks
