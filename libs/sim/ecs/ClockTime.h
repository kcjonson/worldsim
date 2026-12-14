#pragma once

namespace ecs {

/// A moment on the planet's clock, to the minute: the day since landing and the minutes since that day's midnight,
/// which run past 1440 on a day longer than 24 hours.
struct ClockTime {
	int day = 1;
	int minuteOfDay = 0;

	bool operator==(const ClockTime& other) const = default;
};

} // namespace ecs
