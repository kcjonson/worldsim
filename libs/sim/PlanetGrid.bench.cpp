// The game's grid for the whole run, as the game installs it for a world: the main sheet of an Earth-sized planet, so
// entities placed by the tests here hold the positions they would in the game (docs/technical/world-coordinates.md).

#include <world/coordinates/WorldGrid.h>
#include <worldgen/data/PhysicalConstants.h>

namespace {

	const world::WorldGrid::Scope kPlanetGrid{world::WorldGrid::planet(worldgen::kEarthRadiusMeters).value()};

} // namespace
