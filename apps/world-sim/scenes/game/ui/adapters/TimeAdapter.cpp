#include "TimeAdapter.h"

namespace world_sim::adapters {

TimeData getTimeData(const ecs::World& world, world::WorldPosition viewCentre) {
	const auto&					timeSystem = world.getSystem<ecs::TimeSystem>();
	const ecs::ClockTime		clock = timeSystem.clockTime();
	const worldgen::SunState	sun = timeSystem.sunAt(viewCentre);
	constexpr int				kMinutesPerHour = 60;

	return TimeData{
		.day = clock.day,
		.hour = clock.minuteOfDay / kMinutesPerHour,
		.minute = clock.minuteOfDay % kMinutesPerHour,
		.phase = ecs::dayPhaseOf(sun, ecs::kCivilTwilightElevationRadians),
		.sunElevationRadians = static_cast<float>(sun.elevationRadians),
		.sunHourAngleRadians = static_cast<float>(sun.hourAngleRadians),
		.speed = timeSystem.speed(),
		.isPaused = timeSystem.isPaused()
	};
}

}  // namespace world_sim::adapters
