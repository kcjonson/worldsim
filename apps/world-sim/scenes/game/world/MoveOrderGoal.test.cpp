#include "scenes/game/world/MoveOrderGoal.h"

#include "scenes/game/world/CreekWorldFixture.test.h"

#include <ecs/PlaceRounding.test.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/Task.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/VisionSystem.h>

#include <gtest/gtest.h>

namespace {

	using ecs::test::fromLanding;
	using ecs::test::pointFromLanding;

	constexpr float kSeenRadiusMeters = 40.0F;
	constexpr float kRiverHalfWidthMeters = 5.0F;
	constexpr float kRiverReachMeters = 200.0F; // past the meshed ground
	constexpr float kNearBankY = world_sim::testing::kCreekY - kRiverHalfWidthMeters;

	world::globe::GroundKeeper* riverGround() {
		static const std::unique_ptr<ecs::testing::LaidGround> ground = world_sim::testing::layStraightWater(
			{.from = {-kRiverReachMeters, world_sim::testing::kCreekY},
			 .to = {kRiverReachMeters, world_sim::testing::kCreekY},
			 .halfWidth = kRiverHalfWidthMeters,
			 .isFord = false}
		);
		return &ground->made.keeper();
	}

	// Ground meshed 100 m round the landing and seen kSeenRadiusMeters round it, with a river too deep to wade along
	// y = kCreekY, and a colonist at the landing.
	class MoveOrderGoalTest : public ::testing::Test {
	  protected:
		MoveOrderGoalTest() { visibility.revealLanding(fromLanding(0.0, 0.0), kSeenRadiusMeters); }

		ecs::EntityID addColonist(glm::vec2 at) {
			const ecs::EntityID colonist = world.createEntity();
			ecs::setPosition(world, colonist, pointFromLanding(at));
			world.addComponent<ecs::AgentRadius>(colonist, ecs::AgentRadius{});
			return colonist;
		}

		[[nodiscard]] std::optional<glm::vec2> goalOf(ecs::EntityID ordered, glm::vec2 clicked) {
			return ecs::test::metersFromLanding(world_sim::moveOrderGoal(world, ordered, pointFromLanding(clicked)));
		}

		ecs::EmptyPlacement			 placement;
		ecs::World					 world;
		ecs::NavigationSystem&		 navigation = world_sim::testing::meshWorldOver(world, placement, riverGround());
		ecs::VisionSystem&			 vision = world.registerSystem<ecs::VisionSystem>();
		ecs::PlayerVisibilitySystem& visibility = world.registerSystem<ecs::PlayerVisibilitySystem>();
		ecs::EntityID				 colonist = addColonist({0.0F, 0.0F});
	};

} // namespace

TEST_F(MoveOrderGoalTest, SeenGoalIsOrderedAsClicked) {
	const world::WorldPoint clicked = fromLanding(10.0, 5.0);
	EXPECT_EQ(world_sim::moveOrderGoal(world, colonist, clicked), std::optional(clicked));
}

TEST_F(MoveOrderGoalTest, UnseenGoalBecomesTheSeenEdgeOnTheWayThere) {
	const world::WorldPoint clicked = fromLanding(kSeenRadiusMeters * 3.0, 0.0);
	const auto				goal = world_sim::moveOrderGoal(world, colonist, clicked);
	ASSERT_TRUE(goal.has_value());
	EXPECT_TRUE(visibility.isSeen(*goal));
	const glm::vec2 meters = world::offset(fromLanding.origin, *goal);
	EXPECT_NEAR(meters.y, 0.0F, 0.01F);
	EXPECT_GT(meters.x, kSeenRadiusMeters * 0.9F);
	EXPECT_LE(meters.x, kSeenRadiusMeters + ecs::test::kPlaceRoundingMeters);
}

// A click on the river goes to his own bank, one nearer the far bank too, and with player visibility off.
TEST_F(MoveOrderGoalTest, SeenGoalOnTheWaterBecomesHisOwnBank) {
	const glm::vec2 clicked{6.0F, world_sim::testing::kCreekY + kRiverHalfWidthMeters - 1.0F};
	for (const bool revealed : {false, true}) {
		visibility.setRevealed(revealed);
		ASSERT_TRUE(revealed || visibility.isSeen(pointFromLanding(clicked)));
		const std::optional<glm::vec2> goal = goalOf(colonist, clicked);
		ASSERT_TRUE(goal.has_value());
		EXPECT_TRUE(navigation.discFitsAt(pointFromLanding(*goal), ecs::AgentRadius{}.radiusMeters));
		EXPECT_LT(goal->y, kNearBankY);
		EXPECT_GT(goal->y, kNearBankY - 1.0F);
		EXPECT_NEAR(goal->x, clicked.x, 1.0F);
	}
}

// From the far bank the river is seen past the last of his bank that is: he goes to seen ground on the way to the click.
TEST_F(MoveOrderGoalTest, SeenGoalOnTheWaterByAnUnseenBankBecomesSeenGroundOnTheWay) {
	const float				  farBankY = world_sim::testing::kCreekY + kRiverHalfWidthMeters;
	const glm::vec2			  from{0.0F, farBankY + 5.0F};
	const glm::vec2			  clicked{34.0F, kNearBankY + 2.0F};
	const ecs::EntityID		  across = addColonist(from);
	const std::optional<world::WorldPoint> bank = navigation.moveOrderPoint(pointFromLanding(clicked), pointFromLanding(from), ecs::AgentRadius{}.radiusMeters);
	ASSERT_TRUE(visibility.isSeen(pointFromLanding(clicked)));
	ASSERT_TRUE(bank.has_value());
	ASSERT_FALSE(visibility.isSeen(*bank)) << "test setup: his bank nearest the click is unseen";
	const std::optional<glm::vec2> goal = goalOf(across, clicked);
	ASSERT_TRUE(goal.has_value());
	EXPECT_TRUE(visibility.isSeen(pointFromLanding(*goal)));
	EXPECT_TRUE(navigation.connected(pointFromLanding(from), pointFromLanding(*goal)));
	EXPECT_GT(goal->y, farBankY);
	EXPECT_GT(goal->x, 5.0F);

	visibility.setRevealed(true);
	EXPECT_EQ(world_sim::moveOrderGoal(world, across, pointFromLanding(clicked)), bank);
}

// The seen edge lies on the far bank, then in the river: either way he goes to the near bank, on the line he was sent.
TEST_F(MoveOrderGoalTest, UnseenGoalAcrossARiverBecomesTheNearBank) {
	for (const glm::vec2 clicked : {glm::vec2{0.0F, 200.0F}, glm::vec2{180.0F, 100.0F}}) {
		SCOPED_TRACE(clicked.x);
		const std::optional<glm::vec2> goal = goalOf(colonist, clicked);
		ASSERT_TRUE(goal.has_value());
		EXPECT_TRUE(navigation.connected(fromLanding(0.0, 0.0), pointFromLanding(*goal)));
		EXPECT_TRUE(visibility.isSeen(pointFromLanding(*goal)));
		EXPECT_LT(goal->y, kNearBankY);
		EXPECT_GT(goal->y, kNearBankY - 1.5F);
		EXPECT_NEAR(goal->x, goal->y * clicked.x / clicked.y, 0.05F);
	}
}

TEST_F(MoveOrderGoalTest, UnseenGoalAcrossTheRiverHeStandsAtOrdersNothing) {
	EXPECT_FALSE(goalOf(addColonist({0.0F, kNearBankY - 0.4F}), {0.0F, 200.0F}).has_value());
}

TEST_F(MoveOrderGoalTest, NothingSeenOnTheWayOrdersNothing) {
	EXPECT_FALSE(goalOf(addColonist({60.0F, 0.0F}), {90.0F, 0.0F}).has_value());
}

TEST_F(MoveOrderGoalTest, RevealOrdersTheClickedPoint) {
	visibility.setRevealed(true);
	const world::WorldPoint clicked = fromLanding(kSeenRadiusMeters * 2.0, 0.0);
	EXPECT_EQ(world_sim::moveOrderGoal(world, colonist, clicked), std::optional(clicked));
}

TEST(MoveOrderWatch, TellsOnceWhenAnOrderFindsNoWay) {
	using ecs::NavState;
	ecs::World			world;
	const ecs::EntityID colonist = world.createEntity();
	world.addComponent<ecs::PlayerControlled>(colonist, ecs::PlayerControlled{});
	world.addComponent<ecs::Task>(colonist, ecs::Task{});
	const auto nav = [&](NavState state, ecs::TaskState task = ecs::TaskState::Moving) {
		world.getComponent<ecs::Task>(colonist)->state = task;
		world.getComponent<ecs::Task>(colonist)->navState = state;
	};
	world_sim::MoveOrderWatch watch;

	nav(NavState::CantFindWayTo);
	EXPECT_FALSE(watch.takeNoWay(world)) << "nothing was ordered";

	for (int order = 0; order < 2; ++order) {
		watch.ordered(colonist);
		for (const NavState waiting : {NavState::AwaitingRoute, NavState::AwaitingMesh, NavState::Traveling, NavState::Rerouting}) {
			nav(waiting);
			EXPECT_FALSE(watch.takeNoWay(world));
		}
		nav(NavState::CantFindWayTo);
		EXPECT_TRUE(watch.takeNoWay(world));
		EXPECT_FALSE(watch.takeNoWay(world)) << "told once an order";
	}

	// Held inside a placed obstacle: told once the wait is noticeable.
	nav(NavState::AwaitingRoute);
	ecs::Task& task = *world.getComponent<ecs::Task>(colonist);
	task.awaitingSnap = true;
	watch.ordered(colonist);
	task.routeWaitTicks = ecs::Task::kFindingWayTicks - 1;
	EXPECT_FALSE(watch.takeNoWay(world));
	task.routeWaitTicks = ecs::Task::kFindingWayTicks;
	EXPECT_TRUE(watch.takeNoWay(world));
	EXPECT_FALSE(watch.takeNoWay(world));
	task.awaitingSnap = false;

	watch.ordered(colonist);
	nav(NavState::Traveling, ecs::TaskState::Pending);
	EXPECT_FALSE(watch.takeNoWay(world));
	nav(NavState::CantFindWayTo);
	EXPECT_FALSE(watch.takeNoWay(world)) << "the order ended when he got there";

	watch.ordered(colonist);
	world.removeComponent<ecs::PlayerControlled>(colonist);
	EXPECT_FALSE(watch.takeNoWay(world)) << "let go of, he fails his own routes";
}
