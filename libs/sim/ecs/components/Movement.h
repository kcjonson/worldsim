#pragma once

#include "../EntityID.h"

#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstdint>

namespace ecs {

/// Current velocity of an entity
struct Velocity {
    glm::vec2 value{0.0f, 0.0f};
};

/// How far a mover following a route has got since he last left a spot, and how far he was told to walk meanwhile
/// (MovementSystem's stall check). It outlives the route: one asked again from the same spot to the same goal is no
/// progress. A new goal starts it over; a creature walked to stays the same goal wherever it moves.
struct WalkProgress {
    world::WorldPoint    from;                 // the spot; nowhere until he first walks
    EntityID             creature = kInvalidEntity; // the creature he was walking to at the last look, wherever it is
    world::WorldPoint    goal;                 // else the place
    float                orderedMeters = 0.0f; // told to walk since the last look at where he is
    std::uint8_t         looksHeld = 0;        // looks in a row that found him still at `from`
    bool                 askedAgain = false;   // his route from here was asked for again already
};

/// Where a mover is going.
struct MovementTarget {
    world::WorldPoint target;
    float speed = 2.0f;   // meters per second
    bool active = false;  // whether entity is moving toward target
    WalkProgress progress{};
};

}  // namespace ecs
