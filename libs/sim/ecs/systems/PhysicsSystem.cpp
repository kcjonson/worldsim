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

    // Simple Euler integration: a small step over the round ground, with what the place rounded off carried to the next, so a
    // long walk is as long as its steps.
    const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
    for (auto [entity, location, vel] : world->view<Location, Velocity>()) {
        if (vel.value == glm::vec2(0.0F)) {
            continue;
        }
        const geometry::globe::MoverPosition next = geometry::globe::moved(
            planet, {.place = location.point.place(), .remainder = location.remainderMillimeters}, glm::dvec2(vel.value * scaledDt)
        );
        setPosition(*world, entity, next.place);
        location.remainderMillimeters = next.remainder;
    }
}

}  // namespace ecs
