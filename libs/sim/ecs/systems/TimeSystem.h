#pragma once

// TimeSystem - the planet's clock and the game's speed.
//
// It runs first (priority 10) and keeps the one planet time, game seconds since the first landing, from which the
// day, the time of day and the sun at any place follow through the orbit library
// (docs/design/features/game-clock.md, docs/technical/planet-orbit-and-rotation.md section 10). It also holds the
// player's speed for whoever decides how many updates run (world_sim::GameTicks). No system may read it: an update is
// the same at every speed.

#include "../ClockTime.h"
#include "../ISystem.h"

#include <world/coordinates/WorldPoint.h>
#include <worldgen/data/LatLon.h>
#include <worldgen/globe/PlaceLatLon.h>
#include <worldgen/orbit/PlanetClock.h>
#include <worldgen/orbit/PlanetOrbit.h>
#include <worldgen/orbit/SunPosition.h>

#include <cstdint>
#include <memory>

namespace ecs {

/// Game speed settings
enum class GameSpeed {
	Paused = 0,
	Normal = 1,	  // 1x
	Fast = 2,	  // 3x
	VeryFast = 3  // 10x
};

/// The seconds of play in a real second at `speed`: none when paused.
[[nodiscard]] double timesNormal(GameSpeed speed);

/// Game seconds in a second of play: a second of play is one game minute, on every planet. What walks goes by the seconds of
/// play alone; actions, needs, and the clock go by this.
inline constexpr float kClockRate = 60.0F;

/// TimeSystem::simulationSeconds() counts game seconds.
inline constexpr double kSimulationSecondsPerGameMinute = 60.0;
inline constexpr double kSimulationSecondsPerGameHour = 60.0 * kSimulationSecondsPerGameMinute;
/// A 24-hour duration day, the unit long durations (thoughts, memory, low-mood windows) are counted in, whatever
/// the planet's solar day is.
inline constexpr double kSimulationSecondsPerGameDay = 24.0 * kSimulationSecondsPerGameHour;

class TimeSystem : public ISystem {
  public:
	struct Args {
		/// The planet's orbit, shared with the planet it was derived from.
		std::shared_ptr<const worldgen::PlanetOrbit> orbit;
		/// Where planet time 0 is in the orbit, and the clock then (startClock at the first landing).
		worldgen::ClockStart clockStart;
	};

	explicit TimeSystem(Args args);

	void update(float deltaTime) override;

	[[nodiscard]] int priority() const override { return 10; }
	[[nodiscard]] const char* name() const override { return "Time"; }

	// --- Speed Control ---
	void setSpeed(GameSpeed speed);
	void pause();
	void resume();	// Returns to previous non-paused speed
	void togglePause();
	[[nodiscard]] GameSpeed speed() const { return currentSpeed; }
	[[nodiscard]] bool isPaused() const { return currentSpeed == GameSpeed::Paused; }

	// --- The clock ---
	/// The day since landing and the game seconds since its midnight, the same everywhere on the planet.
	[[nodiscard]] worldgen::ClockReading clockReading() const;
	/// The clock's game seconds since midnight, put past a boundary it is within rounding of. The shown minute and the
	/// `hour` condition both read it, so they turn over together.
	[[nodiscard]] double secondsSinceMidnight() const;
	/// The day, and secondsSinceMidnight() to the minute.
	[[nodiscard]] ClockTime clockTime() const;
	/// Game seconds from one midnight to the next; +infinity on a planet whose sun stands still.
	[[nodiscard]] double solarDaySeconds() const { return orbit->solarDaySeconds; }
	[[nodiscard]] double yearSeconds() const { return orbit->orbitalPeriodSeconds; }
	/// The planet time now, for the orbit library's functions of place and time.
	[[nodiscard]] worldgen::PlanetTime planetTime() const { return planetTimeAt(elapsedSimulationSeconds); }
	/// The planet time at a moment given by simulationSeconds(), which may be past, to come, or before the landing.
	[[nodiscard]] worldgen::PlanetTime planetTimeAt(double simulationSeconds) const;
	[[nodiscard]] const worldgen::PlanetOrbit& planetOrbit() const { return *orbit; }

	// --- Game days, which what happens once a day goes by ---
	/// The clock's day, and where the sun stands still, whose clock has no second day, one of 24 hours.
	[[nodiscard]] double gameDaySeconds() const;
	/// Which of them it is, 1 on the landing day.
	[[nodiscard]] std::int64_t gameDay() const;
	/// The planet time halfway through that one.
	[[nodiscard]] worldgen::PlanetTime middayOf(std::int64_t gameDay) const;

	// --- The sun at a place ---
	[[nodiscard]] worldgen::LatLon latLonAt(world::WorldPoint point) const { return worldgen::globe::latLonOf(point.place()); }
	[[nodiscard]] worldgen::SunState sunAt(world::WorldPoint point) const;

	/// Game seconds since the colony started: every update's deltaTime * kClockRate, the time actions,
	/// needs and timers run on, plus any skipTime or advanceToClock. Stops while paused and never goes back. It
	/// is the planet time since landing, so the clock and the sun follow it.
	[[nodiscard]] double simulationSeconds() const { return elapsedSimulationSeconds; }
	/// simulationSeconds() without the clock rate: seconds of play. What is timed against
	/// a walk rather than the clock (a forest ring's arrival in sight) reads it.
	[[nodiscard]] double walkingSeconds() const { return elapsedSimulationSeconds / static_cast<double>(kClockRate); }

	// --- DEV/TEST time control ---
	/// Advance planet time by gameSeconds. No-op for <= 0.
	void skipTime(double gameSeconds);
	/// Advance planet time to the next moment the clock reads `secondsSinceMidnight`, today when it is still
	/// ahead, else tomorrow. Refused (false, nothing moved) for a time outside the solar day and on a planet
	/// whose sun stands still, which has no next midnight.
	[[nodiscard]] bool advanceToClock(double secondsSinceMidnight);

  private:
	std::shared_ptr<const worldgen::PlanetOrbit> orbit;
	worldgen::ClockStart						 clockStart;
	double										 elapsedSimulationSeconds = 0.0;

	GameSpeed currentSpeed = GameSpeed::Normal;
	GameSpeed previousSpeed = GameSpeed::Normal;  // For pause/resume
};

class World;

/// The world's TimeSystem::simulationSeconds(). A world without a TimeSystem has no answer: development
/// builds abort, since a regrowth stamped or read against no clock would silently never end.
[[nodiscard]] double simulationSeconds(World& world);

}  // namespace ecs
