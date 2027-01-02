#pragma once

// A game with no window on a planet that is forest all over, for tests that need the whole simulation running.

#include "HeadlessGame.h"

#include <construction/ConstructionPoints.test.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/GroundTestWorld.h>
#include <worldgen/data/Biome.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/data/WorldData.h>
#include <worldgen/globe/PlaceLatLon.h>
#include <worldgen/orbit/PlanetClock.h>

#include <algorithm>
#include <cstdint>
#include <memory>

namespace world_sim::testing {

	/// Its mean temperature in tenths of a degree, the same all year.
	inline std::shared_ptr<const worldgen::GeneratedWorld> forest(std::int16_t meanTemperature = 0) {
		using worldgen::WorldField;
		const auto planet =
			world::globe::test_support::makeUniform(world::WorldGrid::active().planet(), worldgen::Biome::TemperateDeciduousForest);
		std::ranges::fill(planet->data.temperatureMean, meanTemperature);
		planet->validFields |= static_cast<std::uint32_t>(WorldField::FlowAccum) | static_cast<std::uint32_t>(WorldField::Downhill) |
							   static_cast<std::uint32_t>(WorldField::Precipitation) |
							   static_cast<std::uint32_t>(WorldField::TemperatureMean) |
							   static_cast<std::uint32_t>(WorldField::TemperatureRange);
		return planet;
	}

	/// Ann lands there alone.
	inline RecordedStart startOn(const worldgen::GeneratedWorld& planet) {
		const world::WorldPoint drop = world::test::origin(construction::test::buildableAt(world::test::testPlace()).chunk());
		const worldgen::LatLon	origin = worldgen::globe::latLonOf(drop.place());
		return {
			.sessionSeed = 7,
			.worldSeed = planet.params.seed,
			.drop = drop,
			.clockStart = worldgen::startClock(planet.orbit, worldgen::landingOrbitFraction(planet.orbit, origin), origin),
			.party = {{.name = "Ann", .skills = {}}}
		};
	}

	inline HeadlessGame::Args forestGame(const GameData& data) {
		const auto planet = forest();
		return {.data = data, .planet = planet, .game = {.start = startOn(*planet), .orders = {}}, .workers = Workers::WaitedFor};
	}

} // namespace world_sim::testing
