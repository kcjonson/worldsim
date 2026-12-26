#include "scenes/game/world/MoveOrderGoal.h"

#include "scenes/game/world/PlayerVisibilityFixture.test.h"

#include <ecs/PlaceRounding.test.h>

#include <gtest/gtest.h>

namespace {

	using ecs::test::fromLanding;
	using ecs::test::pointFromLanding;
	using world_sim::testing::kSeenPoint;
	using world_sim::testing::kSeenRadiusMeters;

	class MoveOrderGoalTest : public ::testing::Test {
	  protected:
		world_sim::testing::SeenWorld seen;
		ecs::EntityID				  colonist = seen.addColonist({0.0F, 0.0F}, 5.0F);
	};

} // namespace

TEST_F(MoveOrderGoalTest, SeenGoalIsOrderedAsClicked) {
	const auto goal = world_sim::moveOrderGoal(seen.world, colonist, pointFromLanding(kSeenPoint));
	ASSERT_TRUE(goal.has_value());
	EXPECT_EQ(*goal, pointFromLanding(kSeenPoint));
}

TEST_F(MoveOrderGoalTest, UnseenGoalBecomesTheSeenEdgeOnTheWayThere) {
	const world::WorldPoint clicked = fromLanding(kSeenRadiusMeters * 3.0, 0.0);
	const auto				goal = world_sim::moveOrderGoal(seen.world, colonist, clicked);
	ASSERT_TRUE(goal.has_value());
	EXPECT_TRUE(seen.visibility.isSeen(*goal));
	const glm::vec2 meters = world::offset(fromLanding.origin, *goal);
	EXPECT_NEAR(meters.y, 0.0F, 0.01F);
	EXPECT_GT(meters.x, kSeenRadiusMeters * 0.9F);
	EXPECT_LE(meters.x, kSeenRadiusMeters + ecs::test::kPlaceRoundingMeters);
}

TEST_F(MoveOrderGoalTest, NothingSeenOnTheWayOrdersNothing) {
	const ecs::EntityID stranded = seen.addColonist({500.0F, 0.0F}, 5.0F);
	EXPECT_FALSE(world_sim::moveOrderGoal(seen.world, stranded, fromLanding(600.0, 0.0)).has_value());
}

TEST_F(MoveOrderGoalTest, RevealOrdersTheClickedPoint) {
	seen.visibility.setRevealed(true);
	const world::WorldPoint clicked = fromLanding(kSeenRadiusMeters * 3.0, 0.0);
	const auto				goal = world_sim::moveOrderGoal(seen.world, colonist, clicked);
	ASSERT_TRUE(goal.has_value());
	EXPECT_EQ(*goal, clicked);
}
