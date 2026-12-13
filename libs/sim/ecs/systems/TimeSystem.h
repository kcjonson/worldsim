#pragma once

// TimeSystem - the planet's clock and the game's speed.
//
// It runs first (priority 10) and keeps the one planet time, game seconds since the first landing, from which the
// day, the time in the landing's time zone and the sun at any place follow through the orbit library
// (docs/design/features/game-clock.md, docs/technical/planet-orbit-and-rotation.md section 10). It also holds the
// player's speed and gives other systems the two multipliers they scale a frame's real deltaTime by: speedScale()
// for walking and what follows a walk, gameTimeScale() for everything on game time.

#include "../ClockTime.h"
#include "../ISystem.h"

#include <world/chunk/ChunkCoordinate.h>
#include <world/planet/PlanetLocator.h>
#include <worldgen/data/LatLon.h>
#include <worldgen/orbit/PlanetClock.h>
#include <worldgen/orbit/PlanetOrbit.h>
#include <worldgen/orbit/SunPosition.h>

#include <memory>

namespace ecs {

/// Game speed settings
enum class GameSpeed {
	Paused = 0,
	Normal = 1,	  // 1x
	Fast = 2,	  // 3x
	VeryFast = 3  // 10x
};

/// Game seconds per real second at 1x: one real second is one game minute, on every planet.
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
		/// Where world positions are on the planet.
		world::PlanetLocator locator;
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
	/// The day since landing and the game seconds since its midnight in the landing's time zone.
	[[nodiscard]] worldgen::ClockReading clockReading() const;
	/// clockReading() to the minute.
	[[nodiscard]] ClockTime clockTime() const;
	/// Game seconds from one midnight to the next; +infinity on a planet whose sun stands still.
	[[nodiscard]] double solarDaySeconds() const { return orbit->solarDaySeconds; }
	[[nodiscard]] double yearSeconds() const { return orbit->orbitalPeriodSeconds; }
	/// The planet time now, for the orbit library's functions of place and time.
	[[nodiscard]] worldgen::PlanetTime planetTime() const;
	[[nodiscard]] const worldgen::PlanetOrbit& planetOrbit() const { return *orbit; }

	// --- The sun at a place ---
	[[nodiscard]] worldgen::LatLon latLonAt(world::WorldPosition position) const { return locator.latLonAt(position); }
	[[nodiscard]] worldgen::SunState sunAt(world::WorldPosition position) const;
	/// Hours since the local mean midnight at `position`, past 24 on a day longer than 24 hours. On a planet whose
	/// sun stands still there is no local midnight, and it is the clock's hours since landing day's 00:00.
	[[nodiscard]] double localHoursAt(world::WorldPosition position) const;

	/// Game seconds since the colony started: every frame's deltaTime * gameTimeScale(), the time actions,
	/// needs and timers run on, plus any skipTime or advanceToClock. Stops while paused and never goes back. It
	/// is the planet time since landing, so the clock and the sun follow it.
	[[nodiscard]] double simulationSeconds() const { return elapsedSimulationSeconds; }
	/// simulationSeconds() without the clock rate: real seconds at the player's speed. What is timed against
	/// a walk rather than the clock (a forest ring's arrival in sight) reads it.
	[[nodiscard]] double walkingSeconds() const { return elapsedSimulationSeconds / static_cast<double>(kClockRate); }

	// --- Time Scale (for other systems) ---
	/// The player's speed: 0 paused, then 1, 3 or 10. Walking, the physics under it, and the vision that
	/// follows a walk scale the frame's real seconds by this alone, so a walk keeps its on-screen pace.
	[[nodiscard]] float speedScale() const;
	/// Game seconds per real second this frame, speedScale() * kClockRate. Everything on game time (actions,
	/// needs, the clock) scales the frame's real seconds by it.
	[[nodiscard]] float gameTimeScale() const { return speedScale() * kClockRate; }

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
	world::PlanetLocator						 locator;
	double										 elapsedSimulationSeconds = 0.0;

	GameSpeed currentSpeed = GameSpeed::Normal;
	GameSpeed previousSpeed = GameSpeed::Normal;  // For pause/resume

	static constexpr float kSpeedMultipliers[] = {0.0F, 1.0F, 3.0F, 10.0F};
};

class World;

/// The world's TimeSystem::simulationSeconds(). A world without a TimeSystem has no answer: development
/// builds abort, since a regrowth stamped or read against no clock would silently never end.
[[nodiscard]] double simulationSeconds(World& world);

}  // namespace ecs
