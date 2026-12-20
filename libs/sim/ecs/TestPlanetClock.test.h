#pragma once

// The planet clock tests run on: the default planet with a solar day of exactly 24 hours, landed on the equator at
// latitude 0, longitude 0, at 06:00 on Day 1, an equinox. The sun rises there at about 06:00 and sets at about 18:00.

#include "systems/TimeSystem.h"

#include <world/coordinates/WorldGrid.h>
#include <world/planet/PlanetLocator.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/data/PlanetParams.h>
#include <worldgen/orbit/PlanetClock.h>
#include <worldgen/orbit/PlanetOrbit.h>
#include <worldgen/sampling/SheetMapping.h>

#include <memory>
#include <utility>

namespace ecs {

	inline constexpr double kTestPlanetRadiusMeters = 6.371e6;

	/// Where a point is on the test planet: the active grid's main sheet, whose zero is latitude 0, longitude 0.
	[[nodiscard]] inline world::PlanetLocator testPlanetLocator() {
		return world::PlanetLocator(world::WorldGrid::active().sheetMapping(kTestPlanetRadiusMeters));
	}

	/// A planet's orbit with its spin set so the solar day is `solarDaySeconds`, noon at longitude 90 east at planet
	/// time 0 (06:00 at longitude 0) and the year starting at an equinox. Built once per day length asked for.
	[[nodiscard]] inline std::shared_ptr<const worldgen::PlanetOrbit> testPlanetOrbit(double solarDaySeconds) {
		const worldgen::PlanetParams params;
		worldgen::PlanetOrbit		 orbit = worldgen::derivePlanetOrbit(
			   params,
			   worldgen::derive(params),
			   {.seasonAngleAtPerihelionDegrees = 0.0, .noonLongitudeAtPerihelionDegrees = 90.0}
		   );
		worldgen::applyActualSpin(orbit, (orbit.orbitalPeriodSeconds / solarDaySeconds) + 1.0, orbit.axialTiltDegrees);
		return std::make_shared<const worldgen::PlanetOrbit>(std::move(orbit));
	}

	/// TimeSystem's Args on `orbit`, landed at 0, 0 a quarter of the way through its day (06:00 on the 24-hour
	/// planet), where the sun stands, or at 06:00 on a planet whose sun stands still.
	[[nodiscard]] inline TimeSystem::Args testPlanetClockOn(std::shared_ptr<const worldgen::PlanetOrbit> orbit) {
		const double clockSecondsAtStart =
			orbit->solarDaysPerOrbit == 0.0 ? worldgen::kMorningClockSeconds : 0.25 * orbit->solarDaySeconds;
		return {
			.orbit = std::move(orbit),
			.clockStart = {.planetTimeOrigin = {}, .clockSecondsAtStart = clockSecondsAtStart, .timeZoneLongitudeDegrees = 0.0},
			.locator = testPlanetLocator(),
		};
	}

	/// TimeSystem's Args on the 24-hour planet, its orbit built once for every test.
	[[nodiscard]] inline TimeSystem::Args testPlanetClock() {
		static const std::shared_ptr<const worldgen::PlanetOrbit> earthDay = testPlanetOrbit(kSimulationSecondsPerGameDay);
		return testPlanetClockOn(earthDay);
	}

} // namespace ecs
