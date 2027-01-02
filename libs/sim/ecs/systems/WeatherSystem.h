#pragma once

// WeatherSystem - how warm the air is at a place, for whatever in the simulation asks (docs/technical/air-temperature.md).
// It is a system only so others can find it through the world: it keeps no state and its update does nothing.

#include "../ISystem.h"

#include <world/coordinates/WorldPoint.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/globe/AirTemperature.h>
#include <worldgen/orbit/SunPosition.h>

#include <memory>

namespace ecs {

	class WeatherSystem : public ISystem {
	  public:
		/// Throws std::invalid_argument for a planet without its climate, as AirTemperature does.
		explicit WeatherSystem(std::shared_ptr<const worldgen::GeneratedWorld> planet);

		void update(float /*deltaTime*/) override {}

		[[nodiscard]] int		  priority() const override { return 13; }
		[[nodiscard]] const char* name() const override { return "Weather"; }

		/// The mean of the day round now, in degrees C. The world needs its TimeSystem.
		[[nodiscard]] double dailyMeanTemperature(world::WorldPoint point) const;
		/// The same of the day round `time`.
		[[nodiscard]] double dailyMeanTemperature(world::WorldPoint point, worldgen::PlanetTime time) const;

	  private:
		worldgen::globe::AirTemperature air;
	};

} // namespace ecs
