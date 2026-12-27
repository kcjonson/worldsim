#include "AirTemperature.h"

#include "CellBlend.h"
#include "PlaceLatLon.h"

#include "worldgen/data/PhysicalConstants.h"
#include "worldgen/data/WorldData.h"
#include "worldgen/orbit/OrbitGeometry.h"
#include "worldgen/orbit/Season.h"

#include <math/DeterministicMath.h>

#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace worldgen::globe {

	namespace det_math = foundation::det_math;

	namespace {

		// How long the air over land takes to follow the sun. It trails Earth's year by 29 days.
		constexpr double kYearResponseDays = 31.7;

		// Of a land cell's. It keeps the sea's climate off the shore, and still leaves the open sea its own.
		constexpr double kSeaCellWeight = 0.01;

		constexpr int kYearSamples = 360;

		constexpr double kDegreesPerStep = 0.1; // of the planet's stored temperatures

		struct Climate {
			double mean = 0.0;
			double halfRange = 0.0;
		};

		Climate climateToward(const GeneratedWorld& planet, const glm::dvec3& direction) {
			Climate sum;
			double	total = 0.0;
			for (const CellShare& around : cellsAround(*planet.grid, direction)) {
				const bool	 isSea = planet.data.elevation[around.cell] < planet.seaLevelMeters;
				const double weight = isSea ? around.share * kSeaCellWeight : around.share;
				sum.mean += weight * planet.data.temperatureMean[around.cell];
				sum.halfRange += weight * planet.data.temperatureRange[around.cell];
				total += weight;
			}
			return {.mean = sum.mean / total * kDegreesPerStep, .halfRange = sum.halfRange / total * kDegreesPerStep};
		}

	} // namespace

	AirTemperature::AirTemperature(std::shared_ptr<const GeneratedWorld> world)
		: planet(std::move(world)) {
		constexpr auto kNeeded = static_cast<std::uint32_t>(WorldField::Elevation) |
								 static_cast<std::uint32_t>(WorldField::TemperatureMean) |
								 static_cast<std::uint32_t>(WorldField::TemperatureRange);
		if (planet == nullptr || planet->grid == nullptr || (planet->validFields & kNeeded) != kNeeded) {
			throw std::invalid_argument("AirTemperature: the planet has no climate yet");
		}
		const PlanetOrbit& orbit = planet->orbit;

		struct Latitude {
			double sine;
			double cosine;
		};
		std::array<Latitude, kLatitudeProfileCount> latitudes{};
		for (std::size_t i = 0; i < latitudes.size(); ++i) {
			const double latitude = (static_cast<double>(i) - 90.0) * orbit_geometry::kRadiansPerDegree;
			latitudes[i] = {.sine = det_math::sin(latitude), .cosine = det_math::cos(latitude)};
		}

		for (int sample = 0; sample < kYearSamples; ++sample) {
			const double					  orbitFraction = static_cast<double>(sample) / kYearSamples;
			const orbit_geometry::SunGeometry sun = orbit_geometry::sunGeometryAt(orbit, orbitFraction);
			const double					  cosine = det_math::cos(orbit_geometry::kTwoPi * orbitFraction);
			const double					  sine = det_math::sin(orbit_geometry::kTwoPi * orbitFraction);
			for (std::size_t i = 0; i < waves.size(); ++i) {
				// All the way round the circle of latitude, whatever the length of the day.
				const double sunlight =
					orbit_geometry::seasonSignalAt(sun, latitudes[i].sine, latitudes[i].cosine, 0.0, orbit_geometry::kPi);
				waves[i].cosine += sunlight * cosine;
				waves[i].sine += sunlight * sine;
			}
		}

		// Half of the swing, which is from peak to trough.
		const double leastAmplitude = kSeasonSwingThreshold * planetAnnualMeanInsolation(orbit) / 2.0;
		for (YearWave& wave : waves) {
			const double cosine = wave.cosine * 2.0 / kYearSamples;
			const double sine = wave.sine * 2.0 / kYearSamples;
			const double scale = std::max(det_math::sqrt(cosine * cosine + sine * sine), leastAmplitude);
			wave = {.cosine = cosine / scale, .sine = sine / scale};
		}

		const double yearDays = orbit.orbitalPeriodSeconds / kSecondsPerEarthDay;
		lagYears = det_math::atan2(orbit_geometry::kTwoPi * kYearResponseDays / yearDays, 1.0) / orbit_geometry::kTwoPi;
	}

	double AirTemperature::dailyMean(const geometry::globe::Place& place, PlanetTime time) const {
		const glm::dvec3 way(geometry::globe::directionOf(place));
		const double	 length = det_math::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
		const Climate	 climate = climateToward(*planet, {way.x / length, way.y / length, way.z / length});
		return climate.mean + climate.halfRange * yearShape(latLonOf(place).latDeg, time);
	}

	double AirTemperature::yearShape(double latitudeDegrees, PlanetTime time) const {
		const double	  index = std::clamp(latitudeDegrees + 90.0, 0.0, static_cast<double>(kLatitudeProfileCount - 1));
		const std::size_t below = std::min(static_cast<std::size_t>(index), waves.size() - 2);
		const double	  weight = index - static_cast<double>(below);
		const YearWave&	  low = waves[below];
		const YearWave&	  high = waves[below + 1];
		const double	  cosine = low.cosine + (high.cosine - low.cosine) * weight;
		const double	  sine = low.sine + (high.sine - low.sine) * weight;

		const double orbitFraction = orbit_geometry::frac(orbit_geometry::orbitCyclesAt(planet->orbit, time));
		const double angle = orbit_geometry::kTwoPi * (orbitFraction - lagYears);
		return cosine * det_math::cos(angle) + sine * det_math::sin(angle);
	}

} // namespace worldgen::globe
