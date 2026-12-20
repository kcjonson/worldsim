#include "PhysicsSystem.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/Location.h"
#include "../components/Movement.h"
#include "TimeSystem.h"

#include <world/coordinates/WorldGrid.h>

namespace ecs {

void PhysicsSystem::update(float deltaTime) {
    // Integration runs at the player's speed alone, as walking does, so fast-forward (3x/10x) moves
    // colonists faster and pause freezes them. MovementSystem caps each step to the current waypoint,
    // so the larger fast-forward step can't overshoot the arrival threshold and strand a colonist
    // circling its target.
    const float scaledDt = deltaTime * world->getSystem<TimeSystem>().speedScale();

    // Simple Euler integration: the step is a small offset added to the stored point. Until the caps exist a join line
    // is the edge of the world (world-coordinates.md 2.4): a step that would cross it is not taken.
    const world::WorldGrid& grid = world::WorldGrid::active();
    for (auto [entity, location, vel] : world->view<Location, Velocity>()) {
        const glm::vec2 step = vel.value * scaledDt;
        if (!grid.leaves(location.point, step)) {
            setPosition(*world, entity, location.point + step);
        }
    }
}

}  // namespace ecs
