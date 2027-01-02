#pragma once

// A frame as the game scene has it: the world's update, which a pause has none of, the record of where it left the movers, and the frame's
// records of the entities.

#include "DrawnMovers.h"
#include "DynamicEntityRenderSystem.h"

#include <ecs/EntityPosition.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Packaged.h>
#include <ecs/systems/TimeSystem.h>

namespace worldview::test {

	/// Records where the movers are, so many seconds of play after the last, and shows it.
	inline void showNow(ecs::World& world, DrawnMovers& movers, double seconds = 1.0) {
		movers.record(world, seconds);
		movers.showAt(movers.latest());
	}

	inline void drawFrame(ecs::World& world, DrawnMovers& movers, DynamicEntityRenderSystem& render, float seconds) {
		const ecs::TimeSystem& time = world.getSystem<ecs::TimeSystem>();
		const double		   played = static_cast<double>(seconds) * ecs::timesNormal(time.speed());
		if (!time.isPaused()) {
			world.update(static_cast<float>(played));
		}
		showNow(world, movers, played);
		render.collect(world, movers);
	}

	/// Someone with arms to carry in and nothing drawn of him.
	inline ecs::EntityID addCarrier(ecs::World& world, world::WorldPoint at) {
		const ecs::EntityID carrier = world.createEntity();
		ecs::setPosition(world, carrier, at);
		world.addComponent<ecs::AgentRadius>(carrier, ecs::AgentRadius{});
		world.addComponent<ecs::Inventory>(carrier, ecs::Inventory{});
		return carrier;
	}

	/// `carrier` takes the packaged `crate` up, as ActionSystem::liftPackaged leaves the two.
	inline void lift(ecs::World& world, ecs::EntityID carrier, ecs::EntityID crate) {
		world.getComponent<ecs::Packaged>(crate)->beingCarried = true;
		world.getComponent<ecs::Inventory>(carrier)->carryingPackagedEntity = crate;
	}

} // namespace worldview::test
