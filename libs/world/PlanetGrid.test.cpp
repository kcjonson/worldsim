// The planet the tests stand on for the whole run, installed as the game installs a world's.

#include <world/coordinates/WorldGrid.h>
#include <worldgen/data/PhysicalConstants.h>

namespace {

	const world::WorldGrid::Scope kPlanetGrid{world::WorldGrid::planet(worldgen::kEarthRadiusMeters).value()};

} // namespace
