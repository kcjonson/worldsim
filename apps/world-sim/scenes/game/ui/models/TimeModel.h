#pragma once

// TimeModel - the clock and the sun the TopBar shows, refreshed from the ECS world each frame.

#include "scenes/game/ui/adapters/TimeAdapter.h"

#include <ecs/World.h>
#include <world/chunk/ChunkCoordinate.h>

namespace world_sim {

class TimeModel {
  public:
	using TimeData = adapters::TimeData;

	/// Read the clock, and the sun over `viewCentre`.
	void refresh(const ecs::World& world, world::WorldPosition viewCentre) { timeData = adapters::getTimeData(world, viewCentre); }

	[[nodiscard]] const TimeData& data() const { return timeData; }

  private:
	TimeData timeData;
};

}  // namespace world_sim
