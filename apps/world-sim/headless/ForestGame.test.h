#pragma once

// A game with no window on a planet that is forest all over, for tests that need the whole simulation running.

#include "HeadlessGame.h"

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/GroundTestWorld.h>
#include <worldgen/data/Biome.h>
#include <worldgen/data/WorldData.h>
#include <worldgen/globe/PlaceLatLon.h>
#include <worldgen/orbit/PlanetClock.h>

#include <cstdint>
#include <memory>

namespace world_sim::testing {

	/// Ann lands there alone.
	inline HeadlessGame::Args forestGame(const GameData& data) {
		using worldgen::WorldField;
		const auto planet =
			world::globe::test_support::makeUniform(world::WorldGrid::active().planet(), worldgen::Biome::TemperateDeciduousForest);
		planet->validFields |= static_cast<std::uint32_t>(WorldField::FlowAccum) | static_cast<std::uint32_t>(WorldField::Downhill) |
							   static_cast<std::uint32_t>(WorldField::Precipitation);
		const world::WorldPoint drop = world::test::origin();
		const worldgen::LatLon	origin = worldgen::globe::latLonOf(drop.place());
		return {
			.data = data,
			.planet = planet,
			.game =
				{.start =
					 {.sessionSeed = 7,
					  .worldSeed = planet->params.seed,
					  .drop = drop,
					  .clockStart = worldgen::startClock(planet->orbit, worldgen::landingOrbitFraction(planet->orbit, origin), origin),
					  .party = {{.name = "Ann", .skills = {}}}},
				 .orders = {}},
			.workers = Workers::WaitedFor
		};
	}

} // namespace world_sim::testing
