#include "MovementSystem.h"

#include "../PointText.h"
#include "../TargetIdentity.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/FacingDirection.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Task.h"
#include "../components/Transform.h"
#include "NavigationSystem.h"
#include "TimeSystem.h"
#include "WallCollisionSystem.h"

#include <construction/ConstructionWorld.h>
#include <world/coordinates/Frame.h>
#include <world/globe/GroundKeeper.h>

#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <variant>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cmath>
#include <vector>
#include <glm/geometric.hpp>

namespace ecs {

namespace {
// When fast-forwarding, cap the per-tick speed so one scaled integration step lands on the target
// at `distance` instead of overshooting it. PhysicsSystem integrates pos += vel * deltaTime *
// timeScale, so at 10x a 2 m/s colonist would step ~0.33 m -- past the 0.1 m arrival threshold --
// and circle its goal without ever registering Arrived. Capping the step also stops a colonist
// cutting across a path corner (through a wall) when a big step would skip a waypoint. A no-op at 1x
// (scaledDt == deltaTime) and in TimeSystem-less tests, so existing movement behavior is unchanged.
float clampStepSpeed(float speed, float distance, float scaledDt, bool fastForward) {
    if (fastForward && speed * scaledDt > distance) {
        return distance / scaledDt;
    }
    return speed;
}

// The stall check (WalkProgress) goes by the metres a mover is told to walk, so it runs alike at every speed and on any
// ground, and stands still while he is paused or waits at the edge of meshed ground. Each kLookMeters of them it looks
// whether he has got kLeftSpotMeters away from where he was; kStallLooks looks in a row that find him there are a stall.
constexpr float        kLookMeters = 1.0f;
constexpr float        kLeftSpotMeters = 0.5f;
constexpr std::uint8_t kStallLooks = 6;
// A frame's stride counts for no more than this, so fast-forward gives movers pushing past each other frames to do it in.
constexpr float kMostCountedStride = 0.25f;

// A task's routeBeliefVersion that no belief of his has, so a route refused under it says nothing of its target for good
// (AIDecisionSystem::failRoute).
constexpr std::uint64_t kNoBelief = std::numeric_limits<std::uint64_t>::max();

// Counts the `stride` metres a mover is told to walk. Whether a look is due.
bool lookIsDue(WalkProgress& progress, float stride) {
    progress.orderedMeters += std::min(stride, kMostCountedStride);
    return progress.orderedMeters >= kLookMeters;
}

// The look: whether the mover walking to `creature`, else to `goal`, at `point` (`position` in `frame`), has stalled.
bool hasStalled(WalkProgress& progress, EntityID creature, world::WorldPoint goal, const world::Frame& frame, world::WorldPoint point,
                glm::vec2 position) {
    const bool sameGoal = progress.creature == creature && (creature != kInvalidEntity || progress.goal == goal);
    if (!sameGoal || !progress.from.isSomewhere() || !frame.reaches(progress.from) ||
        glm::distance(frame.meters(progress.from), position) > kLeftSpotMeters) {
        progress = {.from = point, .creature = creature, .goal = goal};
        return false;
    }
    progress.orderedMeters = 0.0f;
    if (++progress.looksHeld < kStallLooks) {
        return false;
    }
    progress.looksHeld = 0;
    return true;
}
}  // namespace

void MovementSystem::stall(EntityID entity, const Location& location, MovementTarget& target, NavPath& route, NavigationSystem* nav) {
    // Collision leaves a body clear of what it is against by up to a place's rounding.
    constexpr float kTouchMeters = 0.05f;
    const auto*     agent = world->getComponent<AgentRadius>(entity);
    const float     radius = (agent != nullptr ? agent->radiusMeters : AgentRadius{}.radiusMeters) + kTouchMeters;

    auto*       memory = world->getComponent<Memory>(entity);
    bool        learned = false;
    std::string against;
    if (constructionWorld != nullptr) {
        const BuiltWallsTouched touched = builtWallsTouched(*constructionWorld, location.point, radius);
        for (const construction::SegmentId wall : touched.walls) {
            const bool isNew = memory != nullptr && memory->rememberSegment(wall);
            learned = learned || isNew;
            against += " wall " + std::to_string(wall) + (isNew ? " (new to them)" : "");
        }
        for (const construction::OpeningId opening : touched.openings) {
            const bool isNew = memory != nullptr && memory->rememberOpening(opening);
            learned = learned || isNew;
            against += " opening " + std::to_string(opening) + (isNew ? " (new to them)" : "");
        }
    }
    const world::Frame frame = world::Frame::at(location.point);
    bool               byAnotherMover = false;
    for (auto [other, otherLocation, otherAgent] : world->view<Location, AgentRadius>()) {
        if (other != entity && frame.reaches(otherLocation.point) &&
            glm::distance(frame.meters(otherLocation.point), frame.meters(location.point)) < radius + otherAgent.radiusMeters) {
            byAnotherMover = true;
            against += " mover " + std::to_string(other);
        }
    }
    const world::WorldPoint waypoint = route.waypoints[route.current];
    const glm::vec2         ahead = frame.meters(waypoint) - frame.meters(location.point);
    if (nav != nullptr && glm::length(ahead) > kTouchMeters &&
        !nav->isValidPosition(frame.point(frame.meters(location.point) + ahead * (kTouchMeters / glm::length(ahead))))) {
        against += " ground nobody can stand on";
    }

    auto*      task = world->getComponent<Task>(entity);
    const bool canAsk = nav != nullptr && memory != nullptr && task != nullptr && task->state == TaskState::Moving;
    const char* outcome = "stopping";
    if (learned) {
        outcome = "routing round what they learned";
    } else if (canAsk && !target.progress.askedAgain) {
        outcome = "asking for the route again";
    }
    LOG_WARNING(Engine, "[Nav] Entity %llu: held at %s short of waypoint %zu of %zu at %s, against:%s; %s",
                static_cast<unsigned long long>(entity), pointText(location.point).c_str(), route.current, route.waypoints.size(),
                pointText(waypoint).c_str(), against.empty() ? " nothing found" : against.c_str(), outcome);
    if (learned) {
        return; // Memory::beliefVersion moved, for which the AI asks for the route again.
    }

    route.valid = false;
    target.active = false;
    if (!canAsk) {
        target.progress = {};
        return;
    }
    // Standing with no route, as while one is asked for: the AI asks for one, or takes the answer already out.
    task->navState = NavState::AwaitingRoute;
    if (!target.progress.askedAgain) {
        target.progress.askedAgain = true;
        return;
    }
    target.progress = {};
    nav->cancelRoute(task->routeTicket);
    task->routeTicket = nav->refusedRoute();
    task->routeGoal = task->targetPosition;
    // Another mover moves on, so with one against him the refusal leaves no verdict on the target.
    task->routeBeliefVersion = byAnotherMover ? kNoBelief : memory->beliefVersion;
}

float MovementSystem::groundSpeedScale(world::WorldPoint position) const {
    if (constructionWorld != nullptr) {
        if (const std::optional<float> floor = constructionWorld->floorSpeedModifierAt(position)) {
            return *floor;
        }
    }
    const std::shared_ptr<const world::globe::KeptGround> kept =
        ground != nullptr ? ground->groundAt(position.place(), world::globe::GroundScope::Simulation) : nullptr;
    return kept != nullptr ? kept->answers.speedModifierAt(position.place(), landModifiers, wadingModifier).value_or(1.0F) : 1.0F;
}

void MovementSystem::update(float deltaTime) {
    // Walking runs at the player's speed alone, never the clock rate, so it keeps its on-screen pace
    // (game-clock.md, Walking is the exception). PhysicsSystem scales the integration step by the same
    // factor, and a route's step is spent along it so fast-forward can't overshoot a waypoint; the direct
    // movement below caps its step the same way (see clampStepSpeed).
    const float scaledDt = deltaTime * world->getSystem<TimeSystem>().speedScale();
    const bool  fastForward = scaledDt > deltaTime;
    NavigationSystem* nav = world->tryGetSystem<NavigationSystem>();

    // Process all entities with movement targets
    for (auto [entity, location, vel, target] :
         world->view<Location, Velocity, MovementTarget>()) {
        const MoverTimer timer = world->moverTimer(entity);
        // An inactive target means standing still, whoever switched it off (arrival here, an
        // in-place need action, a nav hold, taking control). Zeroing here, before PhysicsSystem
        // integrates, is the one stop: a colonist never coasts on the last stride's velocity.
        if (!target.active) {
            vel.value = {0.0f, 0.0f};
            // Nobody stands in a locked doorway, whatever he is doing: he steps out of it.
            const std::optional<world::WorldPoint> out = nav != nullptr ? nav->stepOutOfLockedDoorway(entity) : std::nullopt;
            if (out.has_value() && scaledDt > 0.0f) {
                const glm::vec2 toOut = glm::vec2(world::offsetExact(location.point, *out));
                const float     distance = glm::length(toOut);
                const float     stride = std::min(target.speed * groundSpeedScale(location.point) * scaledDt, distance);
                vel.value = distance > 0.0f ? toOut * (stride / (distance * scaledDt)) : vel.value;
            }
            continue;
        }
        const float speed = target.speed * groundSpeedScale(location.point);

        // Steering runs in a frame at the mover (world-coordinates.md section 4), so the same state gives
        // the same floats wherever it is.
        const world::Frame frame = world::Frame::at(location.point);
        const glm::vec2    position = frame.meters(location.point);

        // Navmesh path-following is THE way a colonist moves in the running game: steer along
        // the NavPath waypoints the AI planned. The direct-movement block below runs only when
        // no valid NavPath is present, which in-game cannot happen for a Moving task (the AI
        // requests a route, or HOLDS, before this system runs). It is exercised solely by the
        // headless test harness, which wires no NavigationSystem and so builds no mesh.
        auto* navPath = world->getComponent<NavPath>(entity);
        if (navPath != nullptr && navPath->valid && !navPath->done()) {
            const std::vector<world::WorldPoint>& waypoints = navPath->waypoints;
            const auto isFinal = [&] { return navPath->current + 1 >= waypoints.size(); };
            const auto waypointAt = [&](std::size_t index) { return frame.meters(waypoints[index]); };

            // The same arrival distance as the direct movement below (the headless no-NavigationSystem case), so
            // ActionSystem's arrival hand-offs fire at the same distance either way.
            if (isFinal() && glm::distance(position, waypointAt(navPath->current)) < kArrivalMeters) {
                // Reached the goal: same arrival hand-off the direct-movement block performs.
                ++navPath->current;
                vel.value = {0.0f, 0.0f};
                target.active = false;
                target.progress = {};
                navPath->valid = false;

                if (auto* task = world->getComponent<Task>(entity)) {
                    if (task->state == TaskState::Moving) {
                        task->state = TaskState::Arrived;
                    }
                }
                continue;
            }
            // He walks to each corner, for a line that cuts it can pass nearer what the route turns round than it does. Only a
            // corner within reach that he got no nearer to is passed by: a wall or another mover keeps him off it.
            constexpr float kCornerReach = 0.15f;
            const auto      headedFor = navPath->current;
            const float     toCorner = glm::distance(position, waypointAt(headedFor));
            if (scaledDt > 0.0f && !isFinal() && toCorner < kCornerReach && toCorner >= navPath->toCorner) {
                ++navPath->current;
            }

            // This frame's stride is spent along the route, through every corner it reaches, so
            // corners closer together than a stride (a route threading trees) are walked, never
            // overshot and stepped back to; the stride ends on the final waypoint, not past it. Each
            // leg of it stops where he would see past meshed ground, and a corner he stops short of
            // is not rounded.
            // A leg nav lets through whole, or stops at its start, stays exact.
            const auto within = [&](glm::vec2 from, glm::vec2 to) -> glm::vec2 {
                if (nav == nullptr) {
                    return to;
                }
                const world::WorldPoint fromPoint = frame.point(from);
                const world::WorldPoint toPoint = frame.point(to);
                const world::WorldPoint reached = nav->stepWithinSight(entity, fromPoint, toPoint);
                if (reached == toPoint) {
                    return to;
                }
                if (reached == fromPoint) {
                    return from;
                }
                return frame.meters(reached);
            };
            float     left = speed * scaledDt;
            glm::vec2 at = position;
            while (!isFinal() && glm::distance(at, waypointAt(navPath->current)) <= left) {
                const glm::vec2 waypoint = waypointAt(navPath->current);
                const glm::vec2 corner = within(at, waypoint);
                if (corner != waypoint) {
                    at = corner;
                    left = 0.0f;
                    break;
                }
                left -= glm::distance(at, corner);
                at = corner;
                ++navPath->current;
            }
            const glm::vec2 toWaypoint = waypointAt(navPath->current) - at;
            const float     distance = glm::length(toWaypoint);
            const glm::vec2 end = within(at, distance > 0.0001f ? at + toWaypoint * (std::min(left, distance) / distance) : at);
            if (scaledDt > 0.0f) {
                // Waiting at the edge of meshed ground (end is position) isn't being kept off.
                navPath->toCorner = navPath->current == headedFor && end != position ? toCorner : std::numeric_limits<float>::max();
                vel.value = (end - position) / scaledDt;
                if (lookIsDue(target.progress, glm::distance(end, position))) {
                    // The stand point beside a target may be picked anew with each route to it, and a creature he follows
                    // moves.
                    const auto*             task = world->getComponent<Task>(entity);
                    const auto*             followed = task != nullptr ? std::get_if<MoverKey>(&task->chain.stepTarget.identity) : nullptr;
                    const EntityID          creature = followed != nullptr ? followed->entity : kInvalidEntity;
                    const world::WorldPoint goal = task != nullptr ? task->workTarget() : target.target;
                    if (hasStalled(target.progress, creature, goal, frame, location.point, position)) {
                        stall(entity, location, target, *navPath, nav);
                        vel.value = target.active ? vel.value : glm::vec2{0.0f, 0.0f};
                    }
                }
            } else {
                // Paused: nothing moves, but the mover still faces where it is going.
                const glm::vec2 heading = waypointAt(navPath->current) - position;
                const float     headingLength = glm::length(heading);
                vel.value = headingLength > 0.0001f ? heading * (speed / headingLength) : glm::vec2{0.0f, 0.0f};
            }
            continue;
        }

        glm::vec2 toTarget = frame.meters(target.target) - position;
        float distance = glm::length(toTarget);

        if (distance < kArrivalMeters) {
            // Arrived at target
            vel.value = {0.0f, 0.0f};
            target.active = false;

            // Update Task state if entity has a Task component
            if (auto* task = world->getComponent<Task>(entity)) {
                if (task->state == TaskState::Moving) {
                    task->state = TaskState::Arrived;
                }
            }
            continue;
        }

        // Set velocity toward target at movement speed
        glm::vec2 direction = toTarget / distance;  // Normalize
        vel.value = direction * clampStepSpeed(speed, distance, scaledDt, fastForward);
    }

    // Update facing direction based on velocity
    for (auto [entity, rot, vel] : world->view<Rotation, Velocity>()) {
        if (glm::length(vel.value) > 0.01f) {
            rot.radians = std::atan2(vel.value.y, vel.value.x);
        }
    }

    // Update FacingDirection for directional sprite selection (4-way quantization)
    for (auto [entity, facing, vel] : world->view<FacingDirection, Velocity>()) {
        if (glm::length(vel.value) > 0.01f) {
            // Quantize angle to 4 cardinal directions
            float angle = std::atan2(vel.value.y, vel.value.x);
            constexpr float kQuarterPi = 0.25f * std::numbers::pi_v<float>;

            // World +Y draws lower on screen (toward the viewer), so +Y velocity is Down.
            // Right: -45° to 45° (-0.25π to 0.25π)
            // Down: 45° to 135° (0.25π to 0.75π)
            // Left: 135° to -135° (0.75π to -0.75π, wrapping)
            // Up: -135° to -45° (-0.75π to -0.25π)
            if (angle >= -kQuarterPi && angle < kQuarterPi) {
                facing.direction = CardinalDirection::Right;
            } else if (angle >= kQuarterPi && angle < 3.0f * kQuarterPi) {
                facing.direction = CardinalDirection::Down;
            } else if (angle >= -3.0f * kQuarterPi && angle < -kQuarterPi) {
                facing.direction = CardinalDirection::Up;
            } else {
                facing.direction = CardinalDirection::Left;
            }
        }
    }
}

}  // namespace ecs
