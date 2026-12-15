#pragma once

#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

namespace ecs {

/// Current velocity of an entity
struct Velocity {
    glm::vec2 value{0.0f, 0.0f};
};

/// Where a mover is going. Writers still holding play-frame metres give ecs::playFramePoint of them until they
/// hold points (docs/technical/world-coordinates.md section 13, step 4).
struct MovementTarget {
    world::WorldPoint target;
    float speed = 2.0f;   // meters per second
    bool active = false;  // whether entity is moving toward target
};

}  // namespace ecs
