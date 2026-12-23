#pragma once

#include "SetDownSpotCallback.h"

#include <world/coordinates/WorldPoint.h>

namespace ecs {

	struct Inventory;
	class World;

	/// Puts the packaged thing `inventory`'s holder has in his arms (if any) down in the world as the packaged thing it
	/// is, by where he stands at `at`: at the spot `spot` answers, or `at` with none. His hands are free after, and a
	/// placement it still has is offered again from there. It only writes to components that exist, so it is safe inside
	/// a system's view loop.
	void setDownPackage(World& world, Inventory& inventory, world::WorldPoint at, const SetDownSpotCallback& spot);

} // namespace ecs
