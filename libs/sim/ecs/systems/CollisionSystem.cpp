#include "CollisionSystem.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/Movement.h"
#include <cstdlib>

#include <world/coordinates/Frame.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

namespace ecs {

// Query radius uses 2 * kMaxAgentRadius so we catch all possible overlapping
// pairs regardless of each agent's individual radius.
static constexpr float kMaxAgentRadius = 0.5f;

// Eight pre-normalized fallback directions for coincident agents, indexed by an
// integer id-hash. A fixed table of literal constants is identical on every
// platform; std::cos/std::sin vary across libm versions and would break the
// determinism the separation needs for multiplayer replay.
static constexpr float kInvSqrt2 = 0.70710678118654752440f;
static const glm::vec2 kFallbackDirs[8] = {
    {1.0f, 0.0f},  {kInvSqrt2, kInvSqrt2},   {0.0f, 1.0f},  {-kInvSqrt2, kInvSqrt2},
    {-1.0f, 0.0f}, {-kInvSqrt2, -kInvSqrt2}, {0.0f, -1.0f}, {kInvSqrt2, -kInvSqrt2},
};

static bool walksAlong(const Velocity* velocity, glm::vec2 direction, float cone) {
    if (velocity == nullptr) return false;
    const float speed = glm::length(velocity->value);
    return speed > 0.01f && glm::dot(velocity->value, direction) > cone * speed;
}

void CollisionSystem::update(float /*deltaTime*/) {
    // Two relaxation iterations converge faster than one for dense clusters
    // without the cost of full LCP solvers.
    for (int iter = 0; iter < 2; ++iter) {
        // Rebuild the hash from current positions at the start of each iteration:
        // iteration 1's pushes move agents, so iteration 2 must query against the
        // updated positions, not a hash built from stale ones.
        m_hash.clear();
        for (auto [entity, location, radius] : world->view<Location, AgentRadius>()) {
            m_hash.insert(entity, location.point);
        }

        for (auto [entityA, locationA, radiusA] : world->view<Location, AgentRadius>()) {
            m_hash.queryNeighbors(locationA.point, 2.0f * kMaxAgentRadius, m_scratch);

            for (EntityID entityB : m_scratch) {
                if (entityB <= entityA) {
                    // Process each unordered pair exactly once (lower id is A).
                    continue;
                }

                const Location* locationB   = world->getComponent<Location>(entityB);
                AgentRadius*    radiusCompB = world->getComponent<AgentRadius>(entityB);
                if (!locationB || !radiusCompB) {
                    continue;
                }

                // Both are measured and pushed in A's frame: near a pole a direction read in it is another way in B's.
                const world::Frame frame = world::Frame::at(locationA.point);
                const glm::dvec2   placeB = frame.metersExact(locationB->point);
                const glm::vec2    dvec(placeB);
                float              dist = glm::length(dvec);
                float     overlap = (radiusA.radiusMeters + radiusCompB->radiusMeters) - dist;

                if (overlap <= 0.0f) {
                    continue;
                }

                glm::vec2 n;
                if (dist > 1e-4f) {
                    n = dvec / dist;
                } else {
                    // Coincident agents: pick a deterministic fallback direction from a
                    // fixed table by an integer id-hash. No rand()/time and no trig, so
                    // the result is identical across platforms (multiplayer replay safe).
                    n = kFallbackDirs[(entityA * 131u + entityB) % 8u];
                }

                // 5% separation bias so agents settle with a hair of clearance.
                // Clamped to kMaxAgentRadius per iteration to prevent explosion
                // from deep initial overlaps.
                float pushDist = overlap * 1.05f;
                if (pushDist > kMaxAgentRadius) {
                    pushDist = kMaxAgentRadius;
                }

                float totalInvMass = radiusA.invMass + radiusCompB->invMass;
                if (totalInvMass == 0.0f) {
                    continue; // both pinned
                }

                float wA = radiusA.invMass      / totalInvMass;
                float wB = radiusCompB->invMass / totalInvMass;
                static const float cone = std::getenv("CONE") ? std::atof(std::getenv("CONE")) : 0.9f;
                static const float turn = std::getenv("TURN") ? std::atof(std::getenv("TURN")) : 0.02f;
                if (wA > 0.0f && wB > 0.0f && walksAlong(world->getComponent<Velocity>(entityA), n, cone) &&
                    walksAlong(world->getComponent<Velocity>(entityB), -n, cone) && walksAlong(world->getComponent<Velocity>(entityA), -glm::normalize(world->getComponent<Velocity>(entityB)->value), std::getenv("OPP") ? std::atof(std::getenv("OPP")) : -1.0f)) {
                    wA = 0.0f; wB = 1.0f;
                    static const bool sided = std::getenv("SIDED") != nullptr;
 const glm::vec2 h = world->getComponent<Velocity>(entityA)->value; const float cross = h.x * n.y - h.y * n.x; const float sign = sided && cross > 0.0f ? 1.0f : -1.0f;
 n = glm::normalize(n + sign * turn * glm::vec2(-n.y, n.x));
                }

                setPosition(*world, entityA, frame.point(-n * (pushDist * wA)));
                setPosition(*world, entityB, frame.point(placeB + glm::dvec2(n * (pushDist * wB))));
            }
        }
    }
}

} // namespace ecs
