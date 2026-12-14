#pragma once

// TimeAdapter - the planet clock and the sun as the HUD shows them, read from the ECS TimeSystem.
//
// This adapter isolates ECS knowledge from the UI layer.

#include <ecs/DayPhase.h>
#include <ecs/World.h>
#include <ecs/systems/TimeSystem.h>
#include <world/chunk/ChunkCoordinate.h>

namespace world_sim::adapters {

/// `hourAngleRadians` turned so that it is negative before local noon on any planet.
[[nodiscard]] double morningSideNegative(double hourAngleRadians, const worldgen::PlanetOrbit& orbit);

/// The clock and the sun at the centre of the view.
struct TimeData {
	int			   day = 1;		 // Day 1 is the landing day
	int			   hour = 0;	 // since midnight in the landing's time zone; past 23 on a day longer than 24 hours
	int			   minute = 0;
	ecs::DayPhase  phase = ecs::DayPhase::Day;
	float		   sunElevationRadians = 0.0F;
	float		   sunHourAngleRadians = 0.0F;  // 0 at local noon, negative before it whichever way the planet spins
	ecs::GameSpeed speed = ecs::GameSpeed::Normal;
	bool		   isPaused = false;
};

/// The day and time are the planet's one clock; the sun is the one over `viewCentre`.
[[nodiscard]] TimeData getTimeData(const ecs::World& world, world::WorldPosition viewCentre);

}  // namespace world_sim::adapters
