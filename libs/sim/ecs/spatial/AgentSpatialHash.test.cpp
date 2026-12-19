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

    // On the small wrapping sheet, about a test origin.
    class AgentSpatialHashTest : public ::testing::Test {
      protected:
        world::WorldGrid::Scope grid{world::test::smallWrappingSheet()};
        world::test::TestPoints at{world::test::origin({world::Sheet::Main, 7, 3})};
        AgentSpatialHash        hash{kMeterCells};
        std::vector<EntityID>   out;
    };

} // namespace

TEST_F(AgentSpatialHashTest, EmptyQueryReturnsEmpty) {
    hash.queryNeighbors(at(0.0, 0.0), 1.0F, out);
    EXPECT_TRUE(out.empty());
}

TEST_F(AgentSpatialHashTest, MultipleAgentsInRangeAllReturned) {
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

TEST_F(AgentSpatialHashTest, ClearAndRebuildIsConsistent) {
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

// Two agents either side of the seam meridian are neighbours, found from either side.
TEST_F(AgentSpatialHashTest, NeighboursAcrossTheWrap) {
    const world::test::TestPoints seam{world::test::origin({world::Sheet::Main, 0, 3})};
    hash.insert(1u, seam(-0.2, 0.5));
    hash.insert(2u, seam(0.2, 0.5));

    hash.queryNeighbors(seam(-0.2, 0.5), 1.0F, out);
    EXPECT_TRUE(holds(out, 2u));
    hash.queryNeighbors(seam(0.2, 0.5), 1.0F, out);
    EXPECT_TRUE(holds(out, 1u));
}
