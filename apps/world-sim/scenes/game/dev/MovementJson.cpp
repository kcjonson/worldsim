#include "scenes/game/dev/MovementJson.h"

#include "scenes/game/dev/DevCoordinate.h"

#include <ecs/World.h>
#include <ecs/components/Location.h>
#include <ecs/components/Movement.h>
#include <ecs/systems/MovementSystem.h>

#include <format>

namespace world_sim {

	std::string movementField(const ecs::World& world, ecs::EntityID colonist) {
		const auto* target = world.getComponent<ecs::MovementTarget>(colonist);
		if (target == nullptr) {
			return {};
		}
		std::string json = std::format(",\"movement\":{{\"active\":{},\"target\":{}", target->active, devMetersJson(target->target));
		if (const auto* velocity = world.getComponent<ecs::Velocity>(colonist)) {
			json += std::format(",\"velocity\":[{:g},{:g}]", velocity->value.x, velocity->value.y);
		}
		const auto* movement = world.tryGetSystem<ecs::MovementSystem>();
		if (const auto* location = world.getComponent<ecs::Location>(colonist); movement != nullptr && location != nullptr) {
			json += std::format(",\"groundSpeedScale\":{:g}", movement->groundSpeedScale(location->point));
		}
		return json + "}";
	}

} // namespace world_sim
