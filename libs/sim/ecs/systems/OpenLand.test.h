#pragma once

#include "PlacedNothing.test.h"

#include <ecs/LandingPoints.test.h>
#include <world/globe/MadeUpGround.h>

namespace ecs::testing {

	// Every process of the suite makes its own land, a second or so a chunk in Debug, so it reaches only as far as the tests look:
	// the farthest is ground nobody meshes at (1000, -900), in a chunk some 750 m off.
	inline constexpr double kLaidMeters = 800.0;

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
