#include "PhysicsSystem.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/Location.h"
#include "../components/Movement.h"
#include "TimeSystem.h"

namespace ecs {

void PhysicsSystem::update(float deltaTime) {
    // Integration runs at the player's speed alone, as walking does, so fast-forward (3x/10x) moves
    // colonists faster and pause freezes them. MovementSystem caps each step to the current waypoint,
    // so the larger fast-forward step can't overshoot the arrival threshold and strand a colonist
    // circling its target.
    const float scaledDt = deltaTime * world->getSystem<TimeSystem>().speedScale();

    // Simple Euler integration: the step is a small offset added to the stored point.
    for (auto [entity, location, vel] : world->view<Location, Velocity>()) {
        setPosition(*world, entity, location.point + vel.value * scaledDt);
    }
}

}  // namespace ecs
