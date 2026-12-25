#pragma once

// The planet every test of the sim and the game runs on, installed before anything that names a point on it.

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

namespace ecs::test {

	struct InstalledPlanet {
		world::WorldGrid		grid = world::test::earth();
		world::WorldGrid::Scope scope{grid};
	};
	inline const InstalledPlanet kInstalledPlanet;

} // namespace ecs::test
