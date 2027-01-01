#include "WeatherSystem.h"

#include "TimeSystem.h"

#include "../TestPlanet.test.h"
#include "../World.h"

#include <globe/Place.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundTestWorld.h>
#include <worldgen/data/Biome.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/data/WorldData.h>
#include <worldgen/globe/AirTemperature.h>
#include <worldgen/orbit/SunPosition.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

namespace ecs {
	namespace {

		// Land all over, 12 C and 15 either way, its year starting at an equinox.
		std::shared_ptr<const worldgen::GeneratedWorld> planetWithClimate() {
			using worldgen::WorldField;
			auto made =
				world::globe::test_support::makeUniform(world::WorldGrid::active().planet(), worldgen::Biome::TemperateDeciduousForest);
			worldgen::setPlanet(*made, made->params, worldgen::OrbitalAlignment{});
			std::ranges::fill(made->data.temperatureMean, static_cast<std::int16_t>(120));
			std::ranges::fill(made->data.temperatureRange, static_cast<std::int16_t>(150));
			made->validFields |=
				static_cast<std::uint32_t>(WorldField::TemperatureMean) | static_cast<std::uint32_t>(WorldField::TemperatureRange);
			return made;
		}

		TEST(WeatherSystemTest, TheDaysMeanIsThePlanetsAtTheClocksTime) {
			const std::shared_ptr<const worldgen::GeneratedWorld> planet = planetWithClimate();
			const worldgen::globe::AirTemperature				  air(planet);
			constexpr worldgen::PlanetTime						  kLanding{.startOrbitFraction = 0.1, .secondsSinceStart = 0.0};
			constexpr double									  kSkipped = 60.0 * kSimulationSecondsPerGameDay;
			constexpr worldgen::PlanetTime						  kLater{.startOrbitFraction = 0.1, .secondsSinceStart = kSkipped};

			World entities;
			entities.registerSystem<TimeSystem>(TimeSystem::Args{
				.orbit = {planet, &planet->orbit},
				.clockStart = {.planetTimeOrigin = kLanding, .clockSecondsAtStart = 0.0},
			});
			const WeatherSystem& weather = entities.registerSystem<WeatherSystem>(planet);

			const geometry::globe::Planet& ground = world::WorldGrid::active().planet();
			const geometry::globe::Place   north = geometry::globe::placeAtLatitudeLongitude(ground, 45.0, 20.0);
			const geometry::globe::Place   south = geometry::globe::placeAtLatitudeLongitude(ground, -45.0, 20.0);
			const double				   northAtLanding = weather.dailyMeanTemperature(north);
			EXPECT_DOUBLE_EQ(northAtLanding, air.dailyMean(north, kLanding));
			EXPECT_DOUBLE_EQ(weather.dailyMeanTemperature(south), air.dailyMean(south, kLanding));

			entities.getSystem<TimeSystem>().skipTime(kSkipped);
			EXPECT_DOUBLE_EQ(weather.dailyMeanTemperature(north), air.dailyMean(north, kLater));
			EXPECT_DOUBLE_EQ(weather.dailyMeanTemperature(south), air.dailyMean(south, kLater));
			EXPECT_GT(std::abs(weather.dailyMeanTemperature(north) - northAtLanding), 5.0);
			EXPECT_GT(std::abs(weather.dailyMeanTemperature(north) - weather.dailyMeanTemperature(south)), 5.0);
		}

	} // namespace
} // namespace ecs
