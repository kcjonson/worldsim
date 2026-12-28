#include "GameTicks.h"

#include "GameSimulation.h"
#include "construction/DrawingSystem.h"
#include "recording/OrderRecorder.h"

#include <ecs/World.h>
#include <ecs/systems/TimeSystem.h>

#include <utility>

namespace world_sim {

	GameTicks::GameTicks(Args args)
		: with(std::move(args)) {}

	bool GameTicks::frame(float seconds) {
		if (!with.simulation.entities().getSystem<ecs::TimeSystem>().isPaused()) {
			update(seconds);
			return true;
		}
		// Each paused frame too, or a pause's orders would be written by kind and not as they were given.
		if (with.recorder != nullptr) {
			with.recorder->beforeUpdate();
			with.recorder->afterUpdate(0.0);
		}
		return false;
	}

	void GameTicks::update(float seconds) {
		ecs::World& entities = with.simulation.entities();
		with.placeHerds();
		with.giveHeldOrders();
		if (with.recorder != nullptr) {
			with.recorder->beforeUpdate();
		}
		entities.update(seconds);
		with.letGoOfLanding(); // the crew took holds of their own in that update
		// Before the recorder looks again: a floor merged into another would read as a plan the player canceled.
		with.drawing.mergeTouchingFloors();
		if (with.recorder != nullptr) {
			with.recorder->afterUpdate(static_cast<double>(seconds));
		}
		// After it, so that where a colonist is sent now is written down as a move order.
		with.followWalks();
		with.recordMovers(static_cast<double>(seconds) * entities.getSystem<ecs::TimeSystem>().speedScale());
	}

} // namespace world_sim
