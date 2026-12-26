#pragma once

#include "PlacedNothing.test.h"

#include <ecs/LandingPoints.test.h>
#include <world/globe/MadeUpGround.h>

namespace ecs::testing {

	inline constexpr double kLaidMeters = 1400.0;

	/// Ground made up within `meters` of the landing, all of it placed.
	struct LaidGround {
		world::globe::test_support::MadeUpGround made;

		explicit LaidGround(worldgen::Biome biome = worldgen::Biome::TemperateGrassland, double meters = kLaidMeters)
			: made(world::WorldGrid::active().planet(), biome) {
			made.stand(ecs::test::kLanding.place(), meters);
			placeEveryChunk(made.keeper());
		}
	};

	/// Open land round the landing for a NavigationSystem to mesh. Made once per process and shared by every test that
	/// wires it: a NavigationSystem writes nothing in it.
	inline world::globe::GroundKeeper* openLand() {
		static LaidGround land;
		return &land.made.keeper();
	}

} // namespace ecs::testing
