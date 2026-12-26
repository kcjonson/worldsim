#include "CollisionSystem.h"

#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/Transform.h"

#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/PlaceRounding.test.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <cmath>
#include <gtest/gtest.h>

using ecs::test::kLanding;

using namespace ecs;

namespace {

// Build a world with two agents and return the system reference.
// Positions and radii come from the caller.
struct TwoAgentFixture {
    World            world;
    EntityID         a;
    EntityID         b;
    CollisionSystem* sys = nullptr;

    TwoAgentFixture(glm::vec2 posA, glm::vec2 posB,
                    float rA = 0.3f, float rB = 0.3f,
                    float invMassA = 1.0f, float invMassB = 1.0f) {
        a = world.createEntity();
        ecs::setPosition(world, a, kLanding + posA);
        world.addComponent<AgentRadius>(a, AgentRadius{rA, invMassA});

        b = world.createEntity();
        ecs::setPosition(world, b, kLanding + posB);
        world.addComponent<AgentRadius>(b, AgentRadius{rB, invMassB});

        sys = &world.registerSystem<CollisionSystem>();
    }
};

} // namespace

TEST(CollisionSystem, CoincidentAgentsSeparateToAtLeastSumOfRadii) {
    TwoAgentFixture f({0.0f, 0.0f}, {0.0f, 0.0f});

    // A few updates to let relaxation converge.
    for (int i = 0; i < 5; ++i) {
        f.sys->update(0.0f);
    }

    auto* posA = f.world.getComponent<Location>(f.a);
    auto* posB = f.world.getComponent<Location>(f.b);
    ASSERT_NE(posA, nullptr);
    ASSERT_NE(posB, nullptr);

    float dx = world::offset(kLanding, posB->point).x - world::offset(kLanding, posA->point).x;
    float dy = world::offset(kLanding, posB->point).y - world::offset(kLanding, posA->point).y;
    float dist = std::sqrt(dx * dx + dy * dy);

    // They must be at least ~0.6 apart (2 * 0.3) — allow a small epsilon.
    EXPECT_GE(dist, 0.55f);

    // Neither should have teleported to infinity.
    EXPECT_LT(std::abs(world::offset(kLanding, posA->point).x), 5.0f);
    EXPECT_LT(std::abs(world::offset(kLanding, posA->point).y), 5.0f);
    EXPECT_LT(std::abs(world::offset(kLanding, posB->point).x), 5.0f);
    EXPECT_LT(std::abs(world::offset(kLanding, posB->point).y), 5.0f);
}

TEST(CollisionSystem, OverlappingAlongXSeparatesSymmetrically) {
    // Place them 0.2m apart along X, but their combined diameter is 0.6m —
    // so they overlap by 0.4m. Equal mass → each should move ~0.2m.
    TwoAgentFixture f({0.0f, 0.0f}, {0.2f, 0.0f});
    f.sys->update(0.0f);

    auto* posA = f.world.getComponent<Location>(f.a);
    auto* posB = f.world.getComponent<Location>(f.b);

    // B should be to the right of A after separation.
    EXPECT_LT(world::offset(kLanding, posA->point).x, world::offset(kLanding, posB->point).x);

    float dist = world::offset(kLanding, posB->point).x - world::offset(kLanding, posA->point).x;
    // Should have increased toward 0.6 (sum of radii).
    EXPECT_GT(dist, 0.2f);

    // Symmetric: A moved left roughly the same amount B moved right.
    // posA should be negative (pushed left) and posB positive (pushed right).
    EXPECT_LT(world::offset(kLanding, posA->point).x, 0.0f);
    EXPECT_GT(world::offset(kLanding, posB->point).x, 0.2f);
}

TEST(CollisionSystem, PinnedAgentDoesNotMove) {
    // Agent B is pinned (invMass=0); only A should move.
    TwoAgentFixture f({0.0f, 0.0f}, {0.2f, 0.0f},
                      0.3f, 0.3f,
                      /*invMassA=*/1.0f, /*invMassB=*/0.0f);

    glm::vec2 pinnedPos = {0.2f, 0.0f};
    f.sys->update(0.0f);

    auto* posA = f.world.getComponent<Location>(f.a);
    auto* posB = f.world.getComponent<Location>(f.b);

    // B must not move.
    EXPECT_EQ(posB->point, kLanding + pinnedPos);

    // A must have moved left (away from B).
    EXPECT_LT(world::offset(kLanding, posA->point).x, 0.0f);
}

TEST(CollisionSystem, NonOverlappingAgentsAreUnchanged) {
    // Place agents 1.0m apart; sum of radii = 0.6m, so no overlap.
    TwoAgentFixture f({0.0f, 0.0f}, {1.0f, 0.0f});
    f.sys->update(0.0f);

    auto* posA = f.world.getComponent<Location>(f.a);
    auto* posB = f.world.getComponent<Location>(f.b);

    EXPECT_EQ(posA->point, kLanding);
    EXPECT_EQ(posB->point, kLanding + glm::vec2(1.0f, 0.0f));
}

// North turns between two who stand by a pole, and they are still pushed straight apart, over the pole too.
TEST(CollisionSystem, PairByAPoleIsPushedStraightApart) {
    struct Pair {
        const char* name;
        glm::dvec2  first; // metres from the pole
        glm::dvec2  second;
    };
    for (const double latitude : {90.0, -90.0}) {
        const world::Frame pole = world::Frame::at(world::test::pointAt({"", latitude, 0.0}));
        for (const Pair& pair : {
                 Pair{"side by side 1.4 m from it", {-0.1, 1.4}, {0.1, 1.4}},
                 Pair{"one on each side of it", {-0.1, 0.0}, {0.1, 0.0}},
                 Pair{"one pushed over it", {0.3, 0.05}, {0.1, 0.05}},
             }) {
            SCOPED_TRACE(::testing::Message() << pair.name << ", latitude " << latitude);
            World world;
            const auto stand = [&](glm::dvec2 meters) {
                const EntityID agent = world.createEntity();
                ecs::setPosition(world, agent, pole.point(meters));
                world.addComponent<AgentRadius>(agent, AgentRadius{0.3f, 1.0f});
                return agent;
            };
            const EntityID first = stand(pair.first);
            const EntityID second = stand(pair.second);
            world.registerSystem<CollisionSystem>().update(0.0f);

            const glm::dvec2 middle = 0.5 * (pair.first + pair.second);
            const glm::dvec2 apart = glm::normalize(pair.second - pair.first) * 0.31; // half of 0.2 m and 1.05 times the 0.4 m overlap
            const auto       missedBy = [&](EntityID agent, glm::dvec2 expected) {
                return glm::distance(pole.metersExact(ecs::placeOf(world, agent)), expected);
            };
            EXPECT_LE(missedBy(first, middle - apart), ecs::test::kPlaceRoundingMeters);
            EXPECT_LE(missedBy(second, middle + apart), ecs::test::kPlaceRoundingMeters);
        }
    }
}
