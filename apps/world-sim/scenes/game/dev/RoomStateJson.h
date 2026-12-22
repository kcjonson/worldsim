#pragma once

// The rooms view, /api/state?what=rooms: every closed room with its fill and the enclosed shade drawn over it last
// frame, which at 5% is too faint to judge by eye.

#include <ecs/systems/RoomDetectionSystem.h>
#include <world/rendering/RoomFillCache.h>
#include <world/rendering/RoomShadeRenderer.h>

#include <string>
#include <vector>

namespace world_sim {

	std::string roomStateJson(
		const std::vector<ecs::RoomDetectionSystem::RoomRecord>& rooms,
		const worldview::RoomFillCache&							 fills,
		const worldview::RoomShadeRenderer&						 shade
	);

} // namespace world_sim
