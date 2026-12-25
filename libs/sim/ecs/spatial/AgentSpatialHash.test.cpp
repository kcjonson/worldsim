#include "AgentSpatialHash.h"

#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <algorithm>

using namespace ecs;

namespace {

    constexpr world::CellSize kMeterCells = *world::CellSize::fromMillimeters(1000);

    bool holds(const std::vector<EntityID>& ids, EntityID id) {
        return std::find(ids.begin(), ids.end(), id) != ids.end();
    }

    // On the smallest planet, about each of the test places.
    class AgentSpatialHashTest : public ::testing::TestWithParam<world::test::TestPlace> {
      protected:
        world::WorldGrid::Scope grid{world::test::smallPlanet()};
        world::test::TestPoints at{world::test::pointAt(GetParam())};
        AgentSpatialHash        hash{kMeterCells};
        std::vector<EntityID>   out;
    };

} // namespace

INSTANTIATE_TEST_SUITE_P(Places, AgentSpatialHashTest, ::testing::ValuesIn(world::test::kTestPlaces), ::testing::PrintToStringParamName());

TEST_P(AgentSpatialHashTest, EmptyQueryReturnsEmpty) {
    hash.queryNeighbors(at(0.0, 0.0), 1.0F, out);
    EXPECT_TRUE(out.empty());
}

TEST_P(AgentSpatialHashTest, MultipleAgentsInRangeAllReturned) {
    hash.insert(10u, at(0.0, 0.0));
    hash.insert(11u, at(0.3, 0.0));
    hash.insert(12u, at(0.0, -0.3));
    hash.insert(99u, at(50.0, 50.0));

    hash.queryNeighbors(at(0.0, 0.0), 1.0F, out);

    EXPECT_TRUE(holds(out, 10u));
    EXPECT_TRUE(holds(out, 11u));
    EXPECT_TRUE(holds(out, 12u));
    EXPECT_FALSE(holds(out, 99u));
}

TEST_P(AgentSpatialHashTest, ClearAndRebuildIsConsistent) {
    hash.insert(1u, at(0.0, 0.0));
    hash.insert(2u, at(0.1, 0.0));

    hash.clear();
    hash.queryNeighbors(at(0.0, 0.0), 1.0F, out);
    EXPECT_TRUE(out.empty());

    hash.insert(1u, at(0.0, 0.0));
    hash.queryNeighbors(at(0.0, 0.0), 1.0F, out);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0], 1u);
}

// Two agents either side of the place are neighbours, found from either side, longitude 180 between them or a pole near.
TEST_P(AgentSpatialHashTest, NeighboursOnEitherSideFindEachOther) {
    hash.insert(1u, at(-0.2, 0.5));
    hash.insert(2u, at(0.2, 0.5));

    hash.queryNeighbors(at(-0.2, 0.5), 1.0F, out);
    EXPECT_TRUE(holds(out, 2u));
    hash.queryNeighbors(at(0.2, 0.5), 1.0F, out);
    EXPECT_TRUE(holds(out, 1u));
}
