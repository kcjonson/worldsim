// The game's grid for the whole run, as the game installs it for a world: entities placed by the tests here hold the
// same play-frame positions they would in the game (docs/technical/world-coordinates.md 13, step 2).

#include <world/coordinates/WorldGrid.h>

namespace {

	const world::WorldGrid::Scope kLandingLaidGrid{world::WorldGrid::landingLaid()};

} // namespace
