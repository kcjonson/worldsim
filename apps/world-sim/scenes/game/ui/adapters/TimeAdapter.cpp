#include "TimeAdapter.h"

namespace world_sim::adapters {

double morningSideNegative(double hourAngleRadians, const worldgen::PlanetOrbit& orbit) {
	// The hour angle is positive in the afternoon only while the sun crosses the sky the usual way.
	return orbit.solarDaysPerOrbit < 0.0 ? -hourAngleRadians : hourAngleRadians;
}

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
		.sunHourAngleRadians = static_cast<float>(morningSideNegative(sun.hourAngleRadians, timeSystem.planetOrbit())),
		.speed = timeSystem.speed(),
		.isPaused = timeSystem.isPaused()
	};
}

}  // namespace world_sim::adapters
