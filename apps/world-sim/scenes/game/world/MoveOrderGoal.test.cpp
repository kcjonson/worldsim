#include "scenes/game/world/MoveOrderGoal.h"

#include "scenes/game/world/CreekWorldFixture.test.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <ecs/ColonyMembership.h>
#include <ecs/PlaceRounding.test.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/Task.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/VisionSystem.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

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

// A wall hides the ground behind it, open or water: a click past it goes to his own side of it, and from there orders
// nothing, so the player is told there is no way.
TEST_F(MoveOrderGoalTest, UnseenGoalPastAWallBecomesHisSideOfIt) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	const glm::vec2					from{60.0F, 0.0F};
	constexpr float					kWallMeters = 12.0F; // from him to either wall, the river 3 m behind the second
	construction::ConstructionWorld walls;
	const auto						build = [&](geometry::Vec2i64 start, geometry::Vec2i64 end) {
		 const construction::SegmentCommitResult wall = walls.commitSegment(
			 construction::test::landingFrame(), start, end, "Wood", "Standard", construction::kInvalidFoundation, walls.version()
		 );
		 ASSERT_TRUE(wall.ok());
		 for (const construction::SegmentId segment : wall.createdSegments) {
			 walls.setSegmentState(segment, construction::FoundationState::Built);
		 }
	};
	ASSERT_NO_FATAL_FAILURE(build({72000, -10000}, {72000, 10000}));
	ASSERT_NO_FATAL_FAILURE(build({50000, 12000}, {70000, 12000}));
	navigation.setConstructionWorld(&walls);
	vision.setConstructionWorld(&walls);
	visibility.setConstructionWorld(&walls);
	vision.setUpdateInterval(1);

	const ecs::EntityID looker = addColonist(from);
	world.addComponent<ecs::Colonist>(looker, ecs::Colonist{"Test"});
	ecs::joinColony(world, looker);
	world.addComponent<ecs::Memory>(looker, ecs::Memory{});
	world.getComponent<ecs::Memory>(looker)->owner = looker;
	world.update(0.016F);
	navigation.finishPendingBuilds();
	world.update(0.016F);

	for (const glm::vec2 way : {glm::vec2{1.0F, 0.0F}, glm::vec2{0.0F, 1.0F}}) {
		SCOPED_TRACE(way.x);
		const glm::vec2 clicked = from + way * 30.0F;
		ASSERT_FALSE(visibility.isSeen(pointFromLanding(clicked)));
		ASSERT_FALSE(visibility.isSeen(pointFromLanding(from + way * (kWallMeters + 1.0F)))) << "test setup: the wall hides what is behind it";
		const std::optional<glm::vec2> goal = goalOf(looker, clicked);
		ASSERT_TRUE(goal.has_value());
		EXPECT_TRUE(visibility.isSeen(pointFromLanding(*goal)));
		EXPECT_LT(glm::dot(*goal - from, way), kWallMeters);
		EXPECT_GT(glm::dot(*goal - from, way), kWallMeters - 1.5F);
		EXPECT_FALSE(goalOf(addColonist(*goal), clicked).has_value());
	}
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
