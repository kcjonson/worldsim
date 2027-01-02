#include "GameTicks.h"

#include "GameSimulation.h"
#include "construction/DrawingSystem.h"
#include "recording/OrderRecorder.h"

#include <ecs/SystemCosts.h>
#include <ecs/World.h>
#include <ecs/systems/TimeSystem.h>
#include <ticks/Tick.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace world_sim {

	namespace {
		constexpr double kTickSeconds = 1.0 / ticks::kUpdatesPerSecond;
		// Three frames of a 60th add up to a hair less than an update.
		constexpr double kRoundingSeconds = 1e-9;
		constexpr double kMeasuredSeconds = 1.0;
	} // namespace

	GameTicks::GameTicks(Args args)
		: with(std::move(args)) {}

	double GameTicks::timesNormal() const {
		return ecs::timesNormal(with.simulation.entities().getSystem<ecs::TimeSystem>().speed());
	}

	int GameTicks::frame(double realSeconds) {
		with.simulation.entities().clearSystemTimings();
		const auto start = std::chrono::steady_clock::now();
		owedSeconds += realSeconds * timesNormal();
		int updates = 0;
		while (timesNormal() > 0.0 && owedSeconds + kRoundingSeconds >= kTickSeconds) {
			if (updates > 0 && ecs::millisecondsSince(start) >= with.mostMilliseconds) {
				owedSeconds = std::fmod(owedSeconds, kTickSeconds);
				break;
			}
			owedSeconds = std::max(0.0, owedSeconds - kTickSeconds);
			update();
			++updates;
		}
		// Each frame, or the orders of several, a pause's above all, would be written by kind and not as they were given.
		if (updates == 0) {
			lookAtOrders();
		}
		measure(realSeconds, updates);
		return updates;
	}

	void GameTicks::tick() {
		if (timesNormal() > 0.0) {
			update();
		} else {
			lookAtOrders();
		}
	}

	void GameTicks::lookAtOrders() {
		if (with.recorder != nullptr) {
			with.recorder->beforeUpdate();
			with.recorder->afterUpdate();
		}
	}

	void GameTicks::update() {
		with.placeHerds();
		with.giveHeldOrders();
		if (with.recorder != nullptr) {
			with.recorder->beforeUpdate();
		}
		with.simulation.entities().update(ticks::kSeconds);
		with.letGoOfLanding(); // the crew took holds of their own in that update
		// Before the recorder looks again: a floor merged into another would read as a plan the player canceled.
		with.drawing.mergeTouchingFloors();
		if (with.recorder != nullptr) {
			with.recorder->afterUpdate();
		}
		// After it, so that where a colonist is sent now is written down as a move order.
		with.followWalks();
		with.recordMovers();
	}

	void GameTicks::measure(double realSeconds, int updates) {
		measuredReal += realSeconds;
		measuredPlay += updates * kTickSeconds;
		if (measuredReal >= kMeasuredSeconds) {
			reached = std::exchange(measuredPlay, 0.0) / std::exchange(measuredReal, 0.0);
		}
	}

} // namespace world_sim
