#pragma once

// A frame as the game scene has it: the world's update, which a pause has none of, the record of where it left the movers, and the frame's
// records of the entities.

#include "DrawnMovers.h"
#include "DynamicEntityRenderSystem.h"

#include <ecs/World.h>
#include <ecs/systems/TimeSystem.h>

namespace worldview::test {

	/// Records where the movers are, so many seconds of play after the last, and shows it.
	inline void showNow(ecs::World& world, DrawnMovers& movers, double seconds = 1.0) {
		movers.record(world, seconds);
		movers.showAt(movers.latest());
	}

	inline void drawFrame(ecs::World& world, DrawnMovers& movers, DynamicEntityRenderSystem& render, float seconds) {
		const ecs::TimeSystem& time = world.getSystem<ecs::TimeSystem>();
		if (!time.isPaused()) {
			world.update(seconds);
		}
		showNow(world, movers, static_cast<double>(seconds) * time.speedScale());
		render.collect(world, movers);
	}

} // namespace worldview::test
