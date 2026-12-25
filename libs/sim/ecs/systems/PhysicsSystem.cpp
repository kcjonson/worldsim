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

    // Simple Euler integration: the step is a small offset added to the stored point, with what that rounded off carried
    // to the next step, so a long walk is as long as its steps. Until the caps exist a join line is the edge of the
    // world (world-coordinates.md 2.4): a step that would cross it is not taken.
    const world::WorldGrid& grid = world::WorldGrid::active();
    for (auto [entity, location, vel] : world->view<Location, Velocity>()) {
        if (vel.value == glm::vec2(0.0F)) {
            continue;
        }
        const glm::dvec2 step = glm::dvec2(vel.value * scaledDt) + location.remainderMillimeters * 0.001;
        if (grid.leaves(location.point, step)) {
            continue;
        }
        const world::WorldPoint next = location.point + step;
        const glm::dvec2        remainder = (step - world::offsetExact(location.point, next)) * 1000.0;
        setPosition(*world, entity, next);
        location.remainderMillimeters = remainder;
    }
}

}  // namespace ecs
