#include "MoveOrderGoal.h"

#include <ecs/World.h>
#include <ecs/components/Location.h>
#include <ecs/systems/PlayerVisibilitySystem.h>

namespace world_sim {

	std::optional<world::WorldPoint> moveOrderGoal(ecs::World& world, ecs::EntityID colonist, world::WorldPoint clicked) {
		const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
		if (visibility == nullptr || visibility->isSeen(clicked)) {
			return clicked;
		}
		const auto* location = world.getComponent<ecs::Location>(colonist);
		if (location == nullptr) {
			return std::nullopt;
		}
		return visibility->lastSeenToward(location->point, clicked);
	}

} // namespace world_sim
