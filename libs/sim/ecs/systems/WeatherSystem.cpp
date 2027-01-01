#include "WeatherSystem.h"

#include "TimeSystem.h"

#include "../World.h"

#include <utility>

namespace ecs {

	WeatherSystem::WeatherSystem(std::shared_ptr<const worldgen::GeneratedWorld> planet)
		: air(std::move(planet)) {}

	double WeatherSystem::dailyMeanTemperature(world::WorldPoint point) const {
		return air.dailyMean(point.place(), world->getSystem<TimeSystem>().planetTime());
	}

} // namespace ecs
