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
	/// noon), Night below. A place whose sun doesn't rise or set today is in PolarNight or PolarDay whatever its
	/// elevation.
	[[nodiscard]] inline DayPhase dayPhaseOf(const worldgen::SunState& sun, double twilightElevationRadians) {
		if (sun.sunriseHourAngleRadians >= std::numbers::pi) {
			return DayPhase::PolarDay;
		}
		if (sun.sunriseHourAngleRadians <= 0.0) {
			return DayPhase::PolarNight;
		}
		if (sun.elevationRadians >= 0.0) {
			return DayPhase::Day;
		}
		if (sun.elevationRadians >= twilightElevationRadians) {
			return sun.hourAngleRadians < 0.0 ? DayPhase::Dawn : DayPhase::Dusk;
		}
		return DayPhase::Night;
	}

	/// Night for a colonist: the sun well down, or not rising today.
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
