#include "PhysicsSystem.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/Movement.h"
#include "../components/Transform.h"
#include "TimeSystem.h"

namespace ecs {

void PhysicsSystem::update(float deltaTime) {
    // Integration runs at the player's speed alone, as walking does, so fast-forward (3x/10x) moves
    // colonists faster and pause freezes them. MovementSystem caps each step to the current waypoint,
    // so the larger fast-forward step can't overshoot the arrival threshold and strand a colonist
    // circling its target.
    const float scaledDt = deltaTime * world->getSystem<TimeSystem>().speedScale();

    // Simple Euler integration: position += velocity * dt
    for (auto [entity, pos, vel] : world->view<Position, Velocity>()) {
        setPosition(*world, entity, pos.value + vel.value * scaledDt);
    }
}

}  // namespace ecs
