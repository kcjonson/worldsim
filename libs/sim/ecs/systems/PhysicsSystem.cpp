#include "PhysicsSystem.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/Location.h"
#include "../components/Movement.h"
#include "FarAnimalSystem.h"

#include <world/coordinates/WorldGrid.h>

namespace ecs {

void PhysicsSystem::update(float deltaTime) {
    // Simple Euler integration: a small step over the round ground, with what the place rounded off carried to the next, so a
    // long walk is as long as its steps.
    const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
    for (auto [entity, location, vel] : world->view<Location, Velocity>()) {
        if (vel.value == glm::vec2(0.0F)) {
            continue;
        }
        if (isBetweenTurns(*world, entity)) {
            continue;
        }
        const float step = stepOf(*world, entity, deltaTime);
        const geometry::globe::MoverPosition next = geometry::globe::moved(
            planet, {.place = location.point.place(), .remainder = location.remainderMillimeters}, glm::dvec2(vel.value * step)
        );
        setPosition(*world, entity, next.place);
        location.remainderMillimeters = next.remainder;
    }
}

}  // namespace ecs
