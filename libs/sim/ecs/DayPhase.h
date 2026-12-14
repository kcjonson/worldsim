#pragma once

// Where a place is in its day, from the sun there: what is_night and the HUD's day dial read.

#include <worldgen/orbit/SunPosition.h>

#include <numbers>

namespace ecs {

	enum class DayPhase {
		Night,
		Dawn,
		Day,
		Dusk,
		PolarDay,	// the sun doesn't set today
		PolarNight	// the sun doesn't rise today
	};

	/// Civil twilight: the sun's centre down to 6 degrees under the horizon still lights the ground to work by.
	inline constexpr double kCivilTwilightElevationRadians = -6.0 * std::numbers::pi / 180.0;

	/// Day with the sun's centre up, Dawn and Dusk from there down to `twilightElevationRadians` (before and after
	/// local noon), Night below. A place whose sun doesn't set today is in PolarDay; one whose sun doesn't rise is in
	/// twilight while the sun is above `twilightElevationRadians`, and in PolarNight below it.
	[[nodiscard]] inline DayPhase dayPhaseOf(const worldgen::SunState& sun, double twilightElevationRadians) {
		if (sun.sunriseHourAngleRadians >= std::numbers::pi) {
			return DayPhase::PolarDay;
		}
		const bool risesToday = sun.sunriseHourAngleRadians > 0.0;
		if (risesToday && sun.elevationRadians >= 0.0) {
			return DayPhase::Day;
		}
		if (sun.elevationRadians >= twilightElevationRadians) {
			// The mean time, not the hour angle's sign: the hour angle runs backwards on a planet spinning against its
			// orbit faster than it goes round.
			return sun.localMeanTimeFraction < 0.5 ? DayPhase::Dawn : DayPhase::Dusk;
		}
		return risesToday ? DayPhase::Night : DayPhase::PolarNight;
	}

	/// Night for a colonist: the sun below twilight.
	[[nodiscard]] inline bool isNight(DayPhase phase) { return phase == DayPhase::Night || phase == DayPhase::PolarNight; }

	[[nodiscard]] inline const char* dayPhaseName(DayPhase phase) {
		switch (phase) {
			case DayPhase::Night:
				return "night";
			case DayPhase::Dawn:
				return "dawn";
			case DayPhase::Day:
				return "day";
			case DayPhase::Dusk:
				return "dusk";
			case DayPhase::PolarDay:
				return "polarDay";
			case DayPhase::PolarNight:
				return "polarNight";
		}
		return "night";
	}

} // namespace ecs
