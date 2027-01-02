#include "WeatherSystem.h"

#include "TimeSystem.h"

#include "../World.h"

#include <utility>

namespace ecs {

	WeatherSystem::WeatherSystem(std::shared_ptr<const worldgen::GeneratedWorld> planet)
		: air(std::move(planet)) {}

	double WeatherSystem::dailyMeanTemperature(world::WorldPoint point) const {
		return dailyMeanTemperature(point, world->getSystem<TimeSystem>().planetTime());
	}

	double WeatherSystem::dailyMeanTemperature(world::WorldPoint point, worldgen::PlanetTime time) const {
		return air.dailyMean(point.place(), time);
	}

} // namespace ecs
