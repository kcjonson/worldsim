#pragma once

#include <world/coordinates/WorldPoint.h>

#include <string>

namespace world_sim {

	/// A colonist about to join the world: where they stand and what they are called.
	struct Arrival {
		world::WorldPoint point;
		std::string		  name;
	};

} // namespace world_sim
