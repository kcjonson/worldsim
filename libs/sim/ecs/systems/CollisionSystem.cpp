#include "CollisionSystem.h"

#include "FarAnimalSystem.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/Movement.h"

#include <world/coordinates/Frame.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>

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

// Two walking into each other would be pushed back evenly along their own ways for good. So the push is turned aside by
// this share of its length, which gets them round each other, and of two alike the higher id takes 55% of it, which lets
// one first to a corner both make for. Much more than that, and one can hold off three in a corridor, or be pushed through
// a wall. Both come in evenly, not all at once, between these cosines of the way each walks to the way to the
// other. The side turned to still flips at dead centre.
static constexpr float kGlancingCosine = 0.85f;
static constexpr float kHeadOnCosine = 0.95f;
static constexpr float kPushAside = 0.1f;
static constexpr float kYielderExtra = 0.2f; // times both shares, so a pinned one stays put

// `velocity`, read in `own`, as it is in `other`.
static glm::vec2 velocityIn(const world::Frame& other, const world::Frame& own, glm::vec2 velocity) {
    const glm::dvec3 along = own.globe().east() * static_cast<double>(velocity.x) + own.globe().south() * static_cast<double>(velocity.y);
    return {static_cast<float>(glm::dot(along, other.globe().east())), static_cast<float>(glm::dot(along, other.globe().south()))};
}

// How straight `velocity` heads along `direction`: 0 from glancing, or standing still, to 1 for head-on.
static float headOnShare(glm::vec2 velocity, glm::vec2 direction) {
    const float speed = glm::length(velocity);
    const float cosine = speed > 0.0f ? glm::dot(velocity, direction) / speed : 0.0f;
    return std::clamp((cosine - kGlancingCosine) / (kHeadOnCosine - kGlancingCosine), 0.0f, 1.0f);
}

void CollisionSystem::update(float /*deltaTime*/) {
    // Two relaxation iterations converge faster than one for dense clusters
    // without the cost of full LCP solvers.
    bool isPushed = true;
    for (int iter = 0; iter < 2 && isPushed; ++iter) {
        isPushed = false; // with nobody pushed, another round finds the same
        // Rebuild the hash from current positions at the start of each iteration:
        // iteration 1's pushes move agents, so iteration 2 must query against the
        // updated positions, not a hash built from stale ones.
        m_hash.clear();
        for (auto [entity, location, radius] : world->view<Location, AgentRadius>()) {
            if (!isFarAnimal(*world, entity)) {
                m_hash.insert(entity, location.point);
            }
        }

        for (auto [entityA, locationA, radiusA] : world->view<Location, AgentRadius>()) {
            if (isFarAnimal(*world, entityA)) {
                continue;
            }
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

                const Velocity* velocityA = world->getComponent<Velocity>(entityA);
                const Velocity* velocityB = world->getComponent<Velocity>(entityB);
                float           headOn = velocityA != nullptr && velocityB != nullptr ? headOnShare(velocityA->value, n) : 0.0f;
                if (headOn > 0.0f) {
                    const glm::vec2 headingB = velocityIn(frame, world::Frame::at(locationB->point), velocityB->value);
                    headOn = std::min(headOn, headOnShare(headingB, -n));
                    if (headOn > 0.0f) {
                        // To the side they already pass on, either one when dead centre.
                        const glm::vec2 closing = velocityA->value - headingB;
                        const float     side = closing.x * n.y - closing.y * n.x > 0.0f ? 1.0f : -1.0f;
                        n = glm::normalize(n + side * headOn * kPushAside * glm::vec2(-n.y, n.x));
                    }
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
                const float extra = headOn * kYielderExtra * wA * wB;
                wA -= extra;
                wB += extra;

                isPushed = true;
                setPosition(*world, entityA, frame.point(-n * (pushDist * wA)));
                setPosition(*world, entityB, frame.point(placeB + glm::dvec2(n * (pushDist * wB))));
            }
        }
    }
}

} // namespace ecs
