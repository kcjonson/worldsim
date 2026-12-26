#include "CreaturePose.h"

#include "ColliderEntityIndex.h"
#include "World.h"
#include "components/Action.h"
#include "components/AnimationState.h"
#include "components/Appearance.h"
#include "components/Task.h"
#include "components/Transform.h"
#include "systems/PlacedItemSystem.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>
#include <ecs/EntityPosition.h>
#include <ecs/NearPlaces.test.h>

#include <glm/vec2.hpp>
#include <gtest/gtest.h>

#include <cmath>

#include <memory>
#include <numbers>

using ecs::test::fromLanding;
using ecs::test::isNear;
using ecs::test::kLanding;
using ecs::test::metersFromLanding;
using ecs::test::kPlaceRoundingMeters;

using namespace ecs;

namespace {

	constexpr const char* kChair = "Test_PoseChair";
	constexpr const char* kBed = "Test_PoseBed";
	constexpr const char* kBench = "Test_PoseBench";
	constexpr const char* kWorktop = "Test_PoseWorktop";
	constexpr float		  kQuarterTurn = std::numbers::pi_v<float> * 0.5F;

	// A flat parts item with a use area in front, and the use pose given.
	void registerItem(const char* defName, std::optional<assets::UsePose> usePose) {
		assets::AssetDefinition item;
		item.defName = defName;
		item.assetType = assets::AssetType::Parts;
		assets::PartsAsset parts;
		parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-0.5F, 0.4F}, {0.5F, 0.4F}, {0.5F, 1.2F}, {-0.5F, 1.2F}}}}});
		item.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
		item.usePose = std::move(usePose);
		assets::AssetRegistry::Get().registerTestDefinition(item);
	}

	class CreaturePoseTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			registerItem(kChair, assets::UsePose{.motion = "sit", .point = glm::vec2{0.0F, 0.25F}, .facingRadians = 0.0F});
			registerItem(
				kBed,
				assets::UsePose{
					.motion = "sleep",
					.point = glm::vec2{0.5F, 0.0F},
					.facingRadians = -kQuarterTurn,
					.restTopMeters = 0.36F,
					.cover = assets::UseCover{},
				}
			);
			registerItem(kBench, std::nullopt);
			// A worktop 0.6 m deep behind the use area, its top at 0.85 m.
			registerItem(
				kWorktop,
				assets::UsePose{
					.motion = "workAtSurface",
					.hands = assets::UsePose::HandSurface{.topMeters = 0.85F, .outline = {{-0.5F, -0.2F}, {0.5F, -0.2F}, {0.5F, 0.4F}, {-0.5F, 0.4F}}},
				}
			);
			items = &world.registerSystem<PlacedItemSystem>();
			creature = world.createEntity();
			ecs::setPosition(world, creature, fromLanding(1.0F, 1.0F));
			world.addComponent<Action>(creature, Action{});
			world.addComponent<Task>(creature, Task{});
		}
		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		// The item installed at `at`, and the creature's chain walked to it.
		EntityID walkedTo(const char* defName, glm::vec2 at, float turnRadians) {
			const EntityID item = world.createEntity();
			ecs::setPosition(world, item, kLanding + at);
			world.addComponent<Rotation>(item, Rotation{turnRadians});
			world.addComponent<Appearance>(item, Appearance{defName});
			static_cast<void>(obstacles.refresh(world, assets::AssetRegistry::Get()));
			items->items().refresh(obstacles, world, assets::AssetRegistry::Get());

			const uint32_t defNameId = assets::AssetRegistry::Get().getDefNameId(defName);
			ChainTarget&   target = world.getComponent<Task>(creature)->chain.stepTarget;
			target.identity = placeKey(kLanding + at, defNameId);
			target.defNameId = defNameId;
			target.position = kLanding + at;
			return item;
		}

		void doing(const ActionValues& values, TaskState state) {
			world.getComponent<Action>(creature)->values = &values;
			world.getComponent<Task>(creature)->state = state;
		}

		[[nodiscard]] CreaturePose pose() const { return creaturePose(world, creature); }

		// From the landing, the spot `meters` from the one at `at` as whoever stands there has them: near a pole its east
		// is not the landing's.
		[[nodiscard]] static glm::vec2 beside(glm::vec2 at, glm::vec2 meters) { return metersFromLanding(world::Frame::at(kLanding + at).point(meters)); }

		World				world;
		ColliderEntityIndex obstacles;
		PlacedItemSystem*	items = nullptr;
		EntityID			creature = kInvalidEntity;
		ActionValues		working{.motion = "work"};
		ActionValues		eating{};
	};

} // namespace

// The action's motion, once he has arrived and it runs; nothing on the walk there, and nothing with no action.
TEST_F(CreaturePoseTest, AnActionGivesItsMotionOnceItsWalkHasEnded) {
	EXPECT_TRUE(pose().motion.empty()) << "no action runs";

	doing(working, TaskState::Moving);
	EXPECT_TRUE(pose().motion.empty()) << "still walking";

	doing(working, TaskState::Arrived);
	const CreaturePose labouring = pose();
	EXPECT_EQ(labouring.motion, "work");
	EXPECT_FALSE(labouring.point.has_value());
	EXPECT_FALSE(labouring.turnRadians.has_value()) << "nothing to face";
	EXPECT_FALSE(labouring.restsOn.has_value());
	EXPECT_FALSE(labouring.handSurfaceMeters.has_value());

	doing(eating, TaskState::Arrived);
	EXPECT_TRUE(pose().motion.empty()) << "an action with no motion";

	walkedTo(kBench, {4.0F, 4.0F}, kQuarterTurn);
	doing(working, TaskState::Arrived);
	EXPECT_EQ(pose().motion, "work") << "an item with no use pose leaves the action's";
	EXPECT_FALSE(pose().point.has_value());
}

// Working at something with no use pose, he faces it from wherever he stands.
TEST_F(CreaturePoseTest, AWorkTargetWithNoUsePoseTurnsHimTowardIt) {
	const float rounding = kPlaceRoundingMeters / 3.0F; // of a turn toward something 3 m off
	walkedTo(kBench, beside({1.0F, 1.0F}, {3.0F, 0.0F}), 0.0F);
	doing(working, TaskState::Arrived);
	ASSERT_TRUE(pose().turnRadians.has_value());
	EXPECT_NEAR(*pose().turnRadians, -kQuarterTurn, rounding) << "the target is on his +x, the screen's right";

	walkedTo(kBench, beside({1.0F, 1.0F}, {0.0F, 3.0F}), 0.0F);
	ASSERT_TRUE(pose().turnRadians.has_value());
	EXPECT_NEAR(*pose().turnRadians, 0.0F, rounding) << "the target is down the screen, so he faces the viewer";

	doing(eating, TaskState::Arrived);
	EXPECT_FALSE(pose().turnRadians.has_value()) << "an action with no motion turns nothing";
}

// The drawn turn follows the heading the short way round, a bounded step at a time.
TEST(EasedTurnTest, StepsTowardTheTargetTheShortWayRound) {
	const float degree = std::numbers::pi_v<float> / 180.0F;
	EXPECT_NEAR(easedTurn(0.0F, 90.0F * degree, 30.0F * degree), 30.0F * degree, 1e-5F);
	EXPECT_NEAR(easedTurn(80.0F * degree, 90.0F * degree, 30.0F * degree), 90.0F * degree, 1e-5F) << "it stops at the target";
	EXPECT_NEAR(easedTurn(170.0F * degree, -170.0F * degree, 5.0F * degree), 175.0F * degree, 1e-5F) << "across the wrap, not back round";
	EXPECT_NEAR(easedTurn(175.0F * degree, -170.0F * degree, 10.0F * degree), -175.0F * degree, 1e-5F) << "and wrapped";
}

TEST(TurnTowardTest, IsTheTurnWhoseFrontIsTheDirection) {
	EXPECT_NEAR(turnToward({0.0F, 1.0F}), 0.0F, 1e-6F);
	EXPECT_NEAR(turnToward({-1.0F, 0.0F}), kQuarterTurn, 1e-6F) << "a quarter turn clockwise faces the screen's left";
	EXPECT_NEAR(std::abs(turnToward({0.0F, -1.0F})), 2.0F * kQuarterTurn, 1e-6F);
}

// A worktop puts his hands on its top, as far ahead as he can reach or its far edge allows.
TEST_F(CreaturePoseTest, AWorktopGivesAHandSurfaceAndHowFarAheadTheHandsGo) {
	ecs::setPosition(world, creature, fromLanding(5.0F, 5.7F));
	walkedTo(kWorktop, beside({5.0F, 5.7F}, {0.0F, -0.7F}), 0.0F);
	doing(working, TaskState::Arrived);
	const CreaturePose reaching = pose();
	EXPECT_EQ(reaching.motion, "workAtSurface");
	EXPECT_FALSE(reaching.point.has_value()) << "he stays where he walked to";
	ASSERT_TRUE(reaching.turnRadians.has_value());
	EXPECT_NEAR(std::abs(*reaching.turnRadians), 2.0F * kQuarterTurn, kPlaceRoundingMeters / 0.7F) << "facing the item, up the screen";
	ASSERT_TRUE(reaching.handSurfaceMeters.has_value());
	EXPECT_FLOAT_EQ(*reaching.handSurfaceMeters, 0.85F);
	EXPECT_NEAR(reaching.handForwardMeters, kHandReachMeters, 1e-4F) << "the far edge is 0.9 m off";

	ecs::setPosition(world, creature, fromLanding(5.0F, 5.1F));
	EXPECT_NEAR(pose().handForwardMeters, 0.25F, kPlaceRoundingMeters) << "0.05 m short of the far edge, 0.3 m ahead";
}

// A craft's target is its station as an entity, named for what the goal makes: the item installed there gives the pose.
TEST_F(CreaturePoseTest, AStationTargetedAsAnEntityGivesItsUsePose) {
	const EntityID station = walkedTo(kWorktop, {5.0F, 5.0F}, 0.0F);
	ChainTarget&   target = world.getComponent<Task>(creature)->chain.stepTarget;
	target.identity = EntityKey{station};
	target.defNameId = assets::AssetRegistry::Get().getDefNameId(kChair);
	ecs::setPosition(world, creature, fromLanding(5.0F, 5.7F));
	doing(working, TaskState::Arrived);
	EXPECT_EQ(pose().motion, "workAtSurface");
	EXPECT_TRUE(pose().handSurfaceMeters.has_value());
}

// A chair puts him at its point, turned with it and facing its front.
TEST_F(CreaturePoseTest, AChairSeatsHimFacingItsFront) {
	walkedTo(kChair, {5.0F, 5.0F}, 0.0F);
	doing(eating, TaskState::Moving);
	EXPECT_FALSE(pose().point.has_value()) << "not before he arrives";

	doing(eating, TaskState::Arrived);
	const CreaturePose seated = pose();
	EXPECT_EQ(seated.motion, "sit");
	ASSERT_TRUE(seated.point.has_value());
	EXPECT_TRUE(isNear(*seated.point, beside({5.0F, 5.0F}, {0.0F, 0.25F})));
	ASSERT_TRUE(seated.turnRadians.has_value());
	EXPECT_FLOAT_EQ(*seated.turnRadians, 0.0F);
	EXPECT_FALSE(seated.restsOn.has_value()) << "on the ground";

	walkedTo(kChair, {8.0F, 5.0F}, kQuarterTurn);
	const CreaturePose turned = pose();
	ASSERT_TRUE(turned.point.has_value());
	EXPECT_TRUE(isNear(*turned.point, beside({8.0F, 5.0F}, {-0.25F, 0.0F}))) << "a quarter turn puts its front on the -x side";
	ASSERT_TRUE(turned.turnRadians.has_value());
	EXPECT_FLOAT_EQ(*turned.turnRadians, kQuarterTurn) << "the item's turn faces its front";
}

// A bed lays him at its point on the top of its mattress, turned as it is, under the cover its definition gives.
TEST_F(CreaturePoseTest, ABedTurnsHimWithItAndRestsHimOnItsMattress) {
	walkedTo(kBed, {5.0F, 5.0F}, kQuarterTurn);
	doing(working, TaskState::Arrived);
	const CreaturePose lying = pose();
	EXPECT_EQ(lying.motion, "sleep") << "the item's motion, over the action's";
	ASSERT_TRUE(lying.point.has_value());
	EXPECT_TRUE(isNear(*lying.point, beside({5.0F, 5.0F}, {0.0F, 0.5F})));
	ASSERT_TRUE(lying.turnRadians.has_value());
	EXPECT_NEAR(*lying.turnRadians, 0.0F, 1e-6F) << "the bed's quarter turn and its facing of a quarter turn back";
	ASSERT_TRUE(lying.restsOn.has_value());
	EXPECT_EQ(lying.restsOn->defNameId, assets::AssetRegistry::Get().getDefNameId(kBed));
	EXPECT_EQ(lying.restsOn->position, kLanding + glm::vec2(5.0F, 5.0F));
	EXPECT_FLOAT_EQ(lying.restsOn->turnRadians, kQuarterTurn);
	EXPECT_FLOAT_EQ(lying.restsOn->topMeters, 0.36F);
	const assets::AssetDefinition* bed = assets::AssetRegistry::Get().getDefinition(kBed);
	EXPECT_EQ(lying.restsOn->cover, &*bed->usePose->cover);
}
