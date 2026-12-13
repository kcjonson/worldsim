#pragma once

// TimeSystem - Manages game time advancement with speed control.
//
// This system runs first (priority 10) and provides:
// - Day/season/time tracking
// - Game speed control (pause, 1x, 3x, 10x)
// - The two multipliers other systems scale the frame's real deltaTime by: speedScale() for walking and what
//   follows a walk, gameTimeScale() for everything on game time (docs/design/features/game-clock.md)

#include "../ClockTime.h"
#include "../ISystem.h"

namespace ecs {

/// Game speed settings
enum class GameSpeed {
	Paused = 0,
	Normal = 1,	  // 1x
	Fast = 2,	  // 3x
	VeryFast = 3  // 10x
};

/// Season enumeration
enum class Season {
	Spring = 0,
	Summer = 1,
	Fall = 2,
	Winter = 3
};

/// Returns display name for a season
[[nodiscard]] const char* seasonName(Season season);

/// Game seconds per real second at 1x: one real second is one game minute, on every planet.
inline constexpr float kClockRate = 60.0F;

/// TimeSystem::simulationSeconds() counts game seconds.
inline constexpr double kSimulationSecondsPerGameMinute = 60.0;
inline constexpr double kSimulationSecondsPerGameHour = 60.0 * kSimulationSecondsPerGameMinute;
/// A 24-hour duration day, the unit long durations (thoughts, memory, low-mood windows) are counted in, whatever
/// the planet's solar day is.
inline constexpr double kSimulationSecondsPerGameDay = 24.0 * kSimulationSecondsPerGameHour;

/// Game time state snapshot (for UI/serialization)
struct GameTimeSnapshot {
	int day;			// Days since colony founding (1-indexed)
	Season season;		// Current season
	float timeOfDay;	// Hours (0.0 - 24.0)
	GameSpeed speed;	// Current speed setting
	bool isPaused;		// Convenience: speed == Paused
};

/// Manages game time advancement with speed control.
/// Priority: 10 (runs first, before all other systems)
class TimeSystem : public ISystem {
  public:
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

	// --- Time Queries ---
	[[nodiscard]] int day() const { return dayCount; }
	[[nodiscard]] Season season() const { return currentSeason; }
	/// The seasons since the colony's founding, its first season 0: tells one year's Spring from the next.
	[[nodiscard]] int seasonNumber() const { return (dayCount - 1) / daysPerSeason; }
	[[nodiscard]] float timeOfDay() const { return currentTimeOfDay; }
	[[nodiscard]] GameTimeSnapshot snapshot() const;
	/// Now on the day clock. setTimeOfDay moves the day clock without moving simulationSeconds(), so an
	/// earlier moment's clock time can't be worked back from its simulation seconds: stamp it when it happens.
	[[nodiscard]] ClockTime clockTime() const;

	/// Game seconds since the colony started: every frame's deltaTime * gameTimeScale(), the time actions,
	/// needs and timers run on, plus any skipTime. Stops while paused, never goes back (setTimeOfDay leaves it
	/// alone). Timers that outlive a frame (regrowth) stamp against it.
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

	// --- Configuration ---

	/// Days per season (default: 15)
	void setDaysPerSeason(int days) { daysPerSeason = days; }

	// --- DEV/TEST time control ---
	/// Jump the clock to a time of day (hours, wrapped into [0,24)); day unchanged.
	void setTimeOfDay(float hours);
	/// Advance the clock by gameSeconds, rolling day/season the normal way. No-op for <= 0.
	void skipTime(double gameSeconds);

  private:
	// Time state
	int dayCount = 1;						   // Day 1 is the first day
	Season currentSeason = Season::Spring;
	float currentTimeOfDay = 6.0F;			   // Start at 6:00 AM
	double elapsedSimulationSeconds = 0.0;

	// Speed state
	GameSpeed currentSpeed = GameSpeed::Normal;
	GameSpeed previousSpeed = GameSpeed::Normal;  // For pause/resume

	// Configuration
	int daysPerSeason = 15;

	// Speed multipliers
	static constexpr float kSpeedMultipliers[] = {0.0F, 1.0F, 3.0F, 10.0F};

	void advanceTime(double gameSeconds);
};

class World;

/// The world's TimeSystem::simulationSeconds(). A world without a TimeSystem has no answer: development
/// builds abort, since a regrowth stamped or read against no clock would silently never end.
[[nodiscard]] double simulationSeconds(World& world);

}  // namespace ecs
