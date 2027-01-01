#include "scenes/game/world/MoveOrderGoal.h"

#include "scenes/game/world/CreekWorldFixture.test.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/RecipeRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <ecs/ColonyMembership.h>
#include <ecs/PlaceRounding.test.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Needs.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/Task.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/DoorSystem.h>
#include <ecs/systems/MovementSystem.h>
#include <ecs/systems/PhysicsSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/ShippedPriorityConfig.test.h>
#include <ecs/systems/VisionSystem.h>
#include <ecs/systems/WallCollisionSystem.h>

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

// From the far bank the river is seen past the last of his bank that is: he goes to the seen ground of his nearest the click.
TEST_F(MoveOrderGoalTest, SeenGoalOnTheWaterByAnUnseenBankBecomesTheNearestSeenGround) {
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
	const float		bankY = farBankY + ecs::AgentRadius{}.radiusMeters;
	const glm::vec2 lastSeen{std::sqrt(kSeenRadiusMeters * kSeenRadiusMeters - bankY * bankY), bankY};
	EXPECT_LT(glm::distance(*goal, lastSeen), 0.5F) << goal->x << ", " << goal->y;

	visibility.setRevealed(true);
	EXPECT_EQ(world_sim::moveOrderGoal(world, across, pointFromLanding(clicked)), bank);
}

// A closed room at the edge of seen ground: the click in it is seen, the ground nearest it past the north wall isn't, and he
// goes to the nearest that is, past the east wall.
TEST_F(MoveOrderGoalTest, SeenGoalInAClosedRoomByUnseenGroundBecomesTheNearestSeenGround) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld			 walls;
	const std::vector<geometry::Vec2i64> corners{{-2000, -35000}, {2000, -35000}, {2000, -39700}, {-2000, -39700}};
	for (std::size_t corner = 0; corner < corners.size(); ++corner) {
		const construction::SegmentCommitResult wall = walls.commitSegment(
			construction::test::landingFrame(), corners[corner], corners[(corner + 1) % corners.size()], "Wood", "Standard",
			construction::kInvalidFoundation, walls.version()
		);
		ASSERT_TRUE(wall.ok());
		ASSERT_TRUE(walls.setSegmentState(wall.id, construction::FoundationState::Built));
	}
	navigation.setConstructionWorld(&walls);
	world.update(0.016F);
	navigation.finishPendingBuilds();

	const glm::vec2 clicked{0.3F, -39.0F};
	constexpr float kPastAWall = 0.1F + ecs::AgentRadius{}.radiusMeters;
	ASSERT_TRUE(visibility.isSeen(pointFromLanding(clicked)));
	ASSERT_FALSE(visibility.isSeen(pointFromLanding(glm::vec2{clicked.x, -39.7F - kPastAWall}))) << "test setup: the nearest ground is unseen";
	const std::optional<glm::vec2> goal = goalOf(colonist, clicked);
	ASSERT_TRUE(goal.has_value());
	EXPECT_TRUE(visibility.isSeen(pointFromLanding(*goal)));
	EXPECT_LT(glm::distance(*goal, {2.0F + kPastAWall, clicked.y}), 0.15F) << goal->x << ", " << goal->y;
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
// nothing.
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

namespace {

	// A 4 by 6 m room with a door in the middle of its south wall, all of it seen, and the systems that walk a colonist who
	// knows it.
	class MoveOrderTest : public MoveOrderGoalTest {
	  protected:
		static constexpr glm::vec2 kStart{-28.0F, -12.0F}; // south of the door
		static constexpr glm::vec2 kInRoom{-29.0F, -21.0F}; // nearest its west wall
		static constexpr glm::vec2 kPastTheWall{-30.0F - 0.1F - ecs::AgentRadius{}.radiusMeters, -21.0F};

		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			ASSERT_TRUE(ecs::loadShippedPriorityConfig());
			visibility.setRevealed(true);

			const std::vector<geometry::Vec2i64> corners{{-30000, -18000}, {-26000, -18000}, {-26000, -24000}, {-30000, -24000}};
			for (std::size_t corner = 0; corner < corners.size(); ++corner) {
				const construction::SegmentCommitResult wall = walls.commitSegment(
					construction::test::landingFrame(), corners[corner], corners[(corner + 1) % corners.size()], "Wood", "Standard",
					construction::kInvalidFoundation, walls.version()
				);
				ASSERT_TRUE(wall.ok());
				ASSERT_TRUE(walls.setSegmentState(wall.id, construction::FoundationState::Built));
				if (corner == 0) {
					door = walls.addOpening(wall.id, 0.5F, "Door", "Wood", "Regular");
					ASSERT_TRUE(walls.setOpeningState(door, construction::FoundationState::Built));
				}
			}
			navigation.setConstructionWorld(&walls);
			vision.setConstructionWorld(&walls);
			visibility.setConstructionWorld(&walls);
			world.registerSystem<ecs::DoorSystem>().setConstructionWorld(&walls);
			ecs::AIDecisionSystem& decisions = world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
			decisions.setNavigationSystem(&navigation);
			world.registerSystem<ecs::MovementSystem>().setConstructionWorld(&walls);
			world.registerSystem<ecs::PhysicsSystem>();
			world.registerSystem<ecs::WallCollisionSystem>().setConstructionWorld(&walls);
			world.update(kTick);
			navigation.finishPendingBuilds();

			walker = addColonist(kStart);
			world.addComponent<ecs::Colonist>(walker, ecs::Colonist{"Walker"});
			ecs::joinColony(world, walker);
			world.addComponent<ecs::Velocity>(walker, ecs::Velocity{});
			world.addComponent<ecs::MovementTarget>(walker, ecs::MovementTarget{pointFromLanding(kStart), 2.0F, false});
			world.addComponent<ecs::NeedsComponent>(walker, ecs::testing::shippedNeeds());
			world.addComponent<ecs::Inventory>(walker, ecs::Inventory::createForColonist());
			world.addComponent<ecs::Task>(walker, ecs::Task{});
			ecs::Memory memory;
			memory.owner = walker;
			for (const construction::WallSegment& wall : walls.segments()) {
				memory.rememberSegment(wall.id);
			}
			memory.rememberOpening(door);
			world.addComponent<ecs::Memory>(walker, std::move(memory));
			ASSERT_EQ(decisions.enterControl(walker), ecs::AIDecisionSystem::OrderRefusal::None);
		}
		void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

		void set(construction::DoorSetting setting) { ASSERT_TRUE(walls.setDoorSetting(door, setting)); }

		[[nodiscard]] glm::vec2 at() { return ecs::test::metersFromLanding(world.getComponent<ecs::Location>(walker)->point); }
		[[nodiscard]] const ecs::Task& task() { return *world.getComponent<ecs::Task>(walker); }

		void tick() {
			world.update(kTick);
			order.follow(world);
			EXPECT_NE(task().navState, ecs::NavState::CantFindWayTo) << "his card would say so";
		}

		void giveUpHisWay() {
			ecs::Task& given = *world.getComponent<ecs::Task>(walker);
			navigation.cancelRoute(given.routeTicket);
			given.routeTicket = navigation.refusedRoute();
			given.routeGoal = given.targetPosition;
		}

		// Until he has come to where he was sent.
		void walk() {
			for (int count = 0; count < 1800 && task().state == ecs::TaskState::Moving; ++count) {
				tick();
			}
			EXPECT_EQ(task().state, ecs::TaskState::Arrived);
		}

		static constexpr float		  kTick = 1.0F / 30.0F;
		construction::ConstructionWorld walls;
		construction::OpeningId		  door = construction::kInvalidOpening;
		ecs::EntityID				  walker = ecs::kInvalidEntity;
		world_sim::MoveOrder		  order;
	};

} // namespace

TEST_F(MoveOrderTest, AnOrderHeCanWalkGoesToTheClick) {
	EXPECT_EQ(order.give(world, walker, pointFromLanding(kInRoom)), std::optional(pointFromLanding(kInRoom)));
	walk();
	EXPECT_LT(glm::distance(at(), kInRoom), 0.1F);
}

// He goes round to the wall nearest the click. Ordered there again he stays, and unlocking the door doesn't call him in.
TEST_F(MoveOrderTest, AnOrderIntoALockedRoomEndsAsNearAsHeCanWalk) {
	set(construction::DoorSetting::LockedClosed);
	world.update(kTick);
	ASSERT_TRUE(order.give(world, walker, pointFromLanding(kInRoom)).has_value());
	walk();
	EXPECT_LT(glm::distance(at(), kPastTheWall), 0.15F) << at().x << ", " << at().y;

	const glm::vec2 stopped = at();
	ASSERT_TRUE(order.give(world, walker, pointFromLanding(kInRoom)).has_value());
	walk();
	EXPECT_LT(glm::distance(at(), stopped), 0.1F);

	set(construction::DoorSetting::Ordinary);
	for (int count = 0; count < 60; ++count) {
		tick();
	}
	EXPECT_LT(glm::distance(at(), stopped), 0.1F) << "the order ended when he stopped";
}

TEST_F(MoveOrderTest, ADoorLockedOnTheWayEndsItAsNearAsHeCanWalk) {
	ASSERT_TRUE(order.give(world, walker, pointFromLanding(kInRoom)).has_value());
	for (int count = 0; count < 300 && at().y > -15.0F; ++count) {
		tick();
	}
	ASSERT_LT(at().y, -15.0F) << "test setup: he set off for the door";
	set(construction::DoorSetting::LockedClosed);
	walk();
	EXPECT_LT(glm::distance(at(), kPastTheWall), 0.15F) << at().x << ", " << at().y;
}

// Given an order while he walks, with nowhere nearer the new click than where he is, he stops there.
TEST_F(MoveOrderTest, AnOrderWithNowhereNearerEndsAnEarlierWalk) {
	visibility.setRevealed(false);
	ASSERT_TRUE(order.give(world, walker, pointFromLanding(glm::vec2{-20.0F, -12.0F})).has_value());
	for (int count = 0; count < 30; ++count) {
		tick();
	}
	ASSERT_GT(glm::distance(at(), kStart), 0.5F) << "test setup: he set off";
	ecs::setPosition(world, walker, pointFromLanding(glm::vec2{0.0F, kNearBankY - 0.4F}));
	const glm::vec2 stood = at();
	ASSERT_TRUE(order.give(world, walker, pointFromLanding(glm::vec2{0.0F, 200.0F})).has_value());
	walk();
	EXPECT_LT(glm::distance(at(), stood), 0.1F);
}

// Standing where nobody can, with nowhere nearer the click, he is told of the place the order takes him to.
TEST_F(MoveOrderTest, ThePlaceToldIsTheOneTheOrderSendsHimTo) {
	visibility.setRevealed(false);
	const world::WorldPoint inTheWater = pointFromLanding(glm::vec2{0.0F, kNearBankY + 0.5F});
	const world::WorldPoint clicked = pointFromLanding(glm::vec2{0.0F, 200.0F});
	ecs::setPosition(world, walker, inTheWater);
	ASSERT_FALSE(navigation.isValidPosition(inTheWater));
	ASSERT_FALSE(world_sim::moveOrderGoal(world, walker, clicked).has_value());
	const std::optional<world::WorldPoint> told = order.placeFor(world, walker, clicked);
	ASSERT_TRUE(told.has_value());
	EXPECT_TRUE(navigation.isValidPosition(*told));
	EXPECT_EQ(order.give(world, walker, clicked), told);
}

// MovementSystem gives up a way nav still knows, held on it by something else: he stops where he has got to, for a seen click
// and for an unseen one, whose goal is another from every place he stands at. Held there too, the order is over.
TEST_F(MoveOrderTest, AWayHeCantFollowEndsTheOrderWhereHeIs) {
	for (const bool isSeen : {true, false}) {
		SCOPED_TRACE(isSeen);
		visibility.setRevealed(isSeen);
		ecs::setPosition(world, walker, pointFromLanding(kStart));
		const glm::vec2 clicked = isSeen ? kInRoom : glm::vec2{-95.0F, -20.0F};
		ASSERT_EQ(ecs::PlayerVisibilitySystem::gate(world) == nullptr || visibility.isSeen(pointFromLanding(clicked)), isSeen);
		ASSERT_TRUE(order.give(world, walker, pointFromLanding(clicked)).has_value());
		for (int count = 0; count < 30; ++count) {
			tick();
		}
		ASSERT_GT(glm::distance(at(), kStart), 0.5F) << "test setup: he set off";
		giveUpHisWay();
		tick();
		EXPECT_LT(glm::distance(ecs::test::metersFromLanding(task().targetPosition), at()), 0.2F) << "sent to where he is";
		if (task().state == ecs::TaskState::Moving) {
			giveUpHisWay();
			tick();
		}
		EXPECT_EQ(task().state, ecs::TaskState::Arrived);
	}
}

// Let go of, he goes his own ways, and the order says nothing about them.
TEST_F(MoveOrderTest, TheOrderEndsWhenHeIsLetGoOf) {
	ASSERT_TRUE(order.give(world, walker, pointFromLanding(kInRoom)).has_value());
	world.removeComponent<ecs::PlayerControlled>(walker);
	ecs::Task& given = *world.getComponent<ecs::Task>(walker);
	given.navState = ecs::NavState::CantFindWayTo;
	order.follow(world);
	EXPECT_EQ(given.navState, ecs::NavState::CantFindWayTo);
}
