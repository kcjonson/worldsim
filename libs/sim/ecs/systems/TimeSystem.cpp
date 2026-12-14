#include "TimeSystem.h"

#include "../World.h"

#include <cedar/utils/Log.h>

#include <cassert>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace ecs {

namespace {
	// Number of valid GameSpeed enum values
	constexpr int kSpeedMultiplierCount = 4;
}  // namespace

TimeSystem::TimeSystem(Args args)
	: orbit(std::move(args.orbit)),
	  clockStart(args.clockStart),
	  locator(std::move(args.locator)) {
	assert(orbit != nullptr && "TimeSystem needs the planet's orbit");
}

void TimeSystem::update(float deltaTime) {
	if (currentSpeed == GameSpeed::Paused) {
		return;
	}
	elapsedSimulationSeconds += static_cast<double>(deltaTime) * static_cast<double>(gameTimeScale());
}

void TimeSystem::setSpeed(GameSpeed speed) {
	if (speed != GameSpeed::Paused) {
		previousSpeed = speed;
	}
	currentSpeed = speed;
}

void TimeSystem::pause() {
	if (currentSpeed != GameSpeed::Paused) {
		previousSpeed = currentSpeed;
		currentSpeed = GameSpeed::Paused;
	}
}

void TimeSystem::resume() {
	if (currentSpeed == GameSpeed::Paused) {
		currentSpeed = previousSpeed;
	}
}

void TimeSystem::togglePause() {
	if (isPaused()) {
		resume();
	} else {
		pause();
	}
}

worldgen::ClockReading TimeSystem::clockReading() const {
	return worldgen::readClock(*orbit, clockStart, planetTime().secondsSinceStart);
}

ClockTime TimeSystem::clockTime() const {
	const worldgen::ClockReading reading = clockReading();
	return {
		.day = static_cast<int>(reading.dayNumber),
		.minuteOfDay = static_cast<int>(std::floor((reading.secondsSinceMidnight + worldgen::kClockRoundingSeconds) / kSimulationSecondsPerGameMinute))
	};
}

worldgen::PlanetTime TimeSystem::planetTime() const {
	return {
		.startOrbitFraction = clockStart.planetTimeOrigin.startOrbitFraction,
		.secondsSinceStart = clockStart.planetTimeOrigin.secondsSinceStart + elapsedSimulationSeconds
	};
}

worldgen::SunState TimeSystem::sunAt(world::WorldPosition position) const {
	return worldgen::sunAt(*orbit, planetTime(), locator.latLonAt(position));
}

double TimeSystem::localHoursAt(world::WorldPosition position) const {
	if (orbit->solarDaysPerOrbit == 0.0) {
		return clockReading().secondsSinceMidnight / kSimulationSecondsPerGameHour;
	}
	return sunAt(position).localMeanTimeFraction * orbit->solarDaySeconds / kSimulationSecondsPerGameHour;
}

void TimeSystem::skipTime(double gameSeconds) {
	if (gameSeconds > 0.0) {
		elapsedSimulationSeconds += gameSeconds;
	}
}

bool TimeSystem::advanceToClock(double secondsSinceMidnight) {
	const double solarDay = orbit->solarDaySeconds;
	if (orbit->solarDaysPerOrbit == 0.0 || secondsSinceMidnight < 0.0 || secondsSinceMidnight >= solarDay) {
		return false;
	}
	double ahead = secondsSinceMidnight - clockReading().secondsSinceMidnight;
	if (std::fabs(ahead) < worldgen::kClockRoundingSeconds) {
		return true;
	}
	if (ahead < 0.0) {
		ahead += solarDay;
	}
	elapsedSimulationSeconds += ahead;
	return true;
}

float TimeSystem::speedScale() const {
	int speedIndex = static_cast<int>(currentSpeed);
	assert(speedIndex >= 0 && speedIndex < kSpeedMultiplierCount && "Invalid GameSpeed enum value");
	return kSpeedMultipliers[speedIndex];
}

double simulationSeconds(World& world) {
	const auto* timeSystem = world.tryGetSystem<TimeSystem>();
	if (timeSystem == nullptr) {
		LOG_ERROR(Engine, "simulationSeconds: the world has no TimeSystem, so a regrowth would never end");
#ifdef DEVELOPMENT_BUILD
		std::abort();
#endif
		return 0.0;
	}
	return timeSystem->simulationSeconds();
}

}  // namespace ecs
