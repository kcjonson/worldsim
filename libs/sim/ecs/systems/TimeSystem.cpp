#include "TimeSystem.h"

#include "../World.h"

#include <cedar/utils/Log.h>

#include <array>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace ecs {

namespace {
	constexpr std::array kTimesNormal{0.0, 1.0, 3.0, 10.0}; // by GameSpeed
}  // namespace

TimeSystem::TimeSystem(Args args)
	: orbit(std::move(args.orbit)),
	  clockStart(args.clockStart) {
	assert(orbit != nullptr && "TimeSystem needs the planet's orbit");
}

void TimeSystem::update(float deltaTime) {
	// The product as a float, which for a tick's 0.05F is three seconds to the last bit.
	elapsedSimulationSeconds += static_cast<double>(deltaTime * kClockRate);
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

double TimeSystem::secondsSinceMidnight() const {
	return clockReading().secondsSinceMidnight + worldgen::kClockRoundingSeconds;
}

ClockTime TimeSystem::clockTime() const {
	return {
		.day = static_cast<int>(clockReading().dayNumber),
		.minuteOfDay = static_cast<int>(std::floor(secondsSinceMidnight() / kSimulationSecondsPerGameMinute))
	};
}

worldgen::PlanetTime TimeSystem::planetTime() const {
	return {
		.startOrbitFraction = clockStart.planetTimeOrigin.startOrbitFraction,
		.secondsSinceStart = clockStart.planetTimeOrigin.secondsSinceStart + elapsedSimulationSeconds
	};
}

worldgen::SunState TimeSystem::sunAt(world::WorldPoint point) const {
	return worldgen::sunAt(*orbit, planetTime(), latLonAt(point));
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

double timesNormal(GameSpeed speed) {
	return kTimesNormal.at(static_cast<std::size_t>(speed));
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
