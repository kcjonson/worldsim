#pragma once

// A frame as the game scene has it: the world's update, the record of where it left the movers, and the frame's
// records of the entities.

#include "DrawnMovers.h"
#include "DynamicEntityRenderSystem.h"

#include <ecs/World.h>
#include <ecs/systems/TimeSystem.h>

namespace worldview::test {

	inline void drawFrame(ecs::World& world, DrawnMovers& movers, DynamicEntityRenderSystem& render, float seconds) {
		world.update(seconds);
		movers.record(world, static_cast<double>(seconds) * world.getSystem<ecs::TimeSystem>().speedScale());
		movers.showAt(movers.latest());
		render.collect(world, movers);
	}

} // namespace worldview::test
