#pragma once

#include "worldgen/data/GeneratedWorld.h"
#include "worldgen/orbit/PlanetOrbit.h"
#include "worldgen/orbit/SunPosition.h"

#include <globe/Place.h>

#include <array>
#include <memory>

// How warm the air is at a place and time (docs/technical/air-temperature.md).

namespace worldgen::globe {

	// For any thread.
	class AirTemperature {
	  public:
		// Throws std::invalid_argument for a planet without its elevation, temperature mean, and temperature range.
		explicit AirTemperature(std::shared_ptr<const GeneratedWorld> world);

		// The mean of the day round `time`, in degrees C.
		double dailyMean(const geometry::globe::Place& place, PlanetTime time) const;

	  private:
		// The part of a latitude's sunlight that comes and goes once a year, scaled to at most 1.
		struct YearWave {
			double cosine;
			double sine;
		};

		// From -1 to 1, and 0 over a year.
		double yearShape(double latitudeDegrees, PlanetTime time) const;

		std::shared_ptr<const GeneratedWorld>		planet;
		std::array<YearWave, kLatitudeProfileCount> waves{}; // whole degrees, -90 to 90
		double										lagYears = 0.0;
	};

} // namespace worldgen::globe
