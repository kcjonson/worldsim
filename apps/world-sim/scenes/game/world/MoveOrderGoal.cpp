#include "MoveOrderGoal.h"

#include <ecs/EntityPosition.h>
#include <ecs/World.h>
#include <ecs/components/Location.h>
#include <ecs/systems/PlayerVisibilitySystem.h>

namespace world_sim {

	std::optional<glm::vec2> moveOrderGoal(ecs::World& world, ecs::EntityID colonist, glm::vec2 clicked) {
		const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
		const world::WorldPoint			   clickedPoint = ecs::playFramePoint(clicked);
		if (visibility == nullptr || visibility->isSeen(clickedPoint)) {
			return clicked;
		}
		const auto* location = world.getComponent<ecs::Location>(colonist);
		if (location == nullptr) {
			return std::nullopt;
		}
		const auto edge = visibility->lastSeenToward(location->point, clickedPoint);
		if (!edge.has_value()) {
			return std::nullopt;
		}
		return ecs::playFrameMeters(*edge);
	}

} // namespace world_sim
