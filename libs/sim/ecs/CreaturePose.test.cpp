#include "CreaturePose.h"

#include "ColliderEntityIndex.h"
#include "World.h"
#include "components/Action.h"
#include "components/Appearance.h"
#include "components/Task.h"
#include "components/Transform.h"
#include "systems/PlacedItemSystem.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>
#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>

#include <gtest/gtest.h>

#include <memory>
#include <numbers>

using ecs::test::fromLanding;
using ecs::test::kLanding;
using ecs::test::metersFromLanding;

using namespace ecs;

namespace {

	constexpr const char* kChair = "Test_PoseChair";
	constexpr const char* kBed = "Test_PoseBed";
	constexpr const char* kBench = "Test_PoseBench";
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
			registerItem(kChair, assets::UsePose{.motion = "sit", .point = {0.0F, 0.25F}});
			registerItem(kBed, assets::UsePose{.motion = "sleep", .point = {0.5F, 0.0F}, .height = 0.36F, .turns = true});
			registerItem(kBench, std::nullopt);
			items = &world.registerSystem<PlacedItemSystem>();
			creature = world.createEntity();
			ecs::setPosition(world, creature, fromLanding(1.0F, 1.0F));
			world.addComponent<Action>(creature, Action{});
			world.addComponent<Task>(creature, Task{});
		}
		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		// The item installed at `at`, and the creature's chain walked to it.
		void walkedTo(const char* defName, glm::vec2 at, float turnRadians) {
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
		}

		void doing(const ActionValues& values, TaskState state) {
			world.getComponent<Action>(creature)->values = &values;
			world.getComponent<Task>(creature)->state = state;
		}

		[[nodiscard]] CreaturePose pose() const { return creaturePose(world, creature); }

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
	EXPECT_FALSE(labouring.facing.has_value());
	EXPECT_FLOAT_EQ(labouring.rotation, 0.0F);

	doing(eating, TaskState::Arrived);
	EXPECT_TRUE(pose().motion.empty()) << "an action with no motion";

	walkedTo(kBench, {4.0F, 4.0F}, kQuarterTurn);
	doing(working, TaskState::Arrived);
	EXPECT_EQ(pose().motion, "work") << "an item with no use pose leaves the action's";
	EXPECT_FALSE(pose().point.has_value());
}

// A chair seats him at its point, turned with it, upright and facing its front.
TEST_F(CreaturePoseTest, AChairSeatsHimFacingItsFront) {
	walkedTo(kChair, {5.0F, 5.0F}, 0.0F);
	doing(eating, TaskState::Moving);
	EXPECT_FALSE(pose().point.has_value()) << "not before he arrives";

	doing(eating, TaskState::Arrived);
	const CreaturePose seated = pose();
	EXPECT_EQ(seated.motion, "sit");
	ASSERT_TRUE(seated.point.has_value());
	EXPECT_NEAR(metersFromLanding(*seated.point).x, 5.0F, 1e-4F);
	EXPECT_NEAR(metersFromLanding(*seated.point).y, 5.25F, 1e-4F);
	EXPECT_EQ(seated.facing, CardinalDirection::Down);
	EXPECT_FLOAT_EQ(seated.rotation, 0.0F);

	walkedTo(kChair, {8.0F, 5.0F}, kQuarterTurn);
	const CreaturePose turned = pose();
	ASSERT_TRUE(turned.point.has_value());
	EXPECT_NEAR(metersFromLanding(*turned.point).x, 7.75F, 1e-4F) << "a quarter turn puts its front on the -x side";
	EXPECT_NEAR(metersFromLanding(*turned.point).y, 5.0F, 1e-4F);
	EXPECT_EQ(turned.facing, CardinalDirection::Left);
	EXPECT_FLOAT_EQ(turned.rotation, 0.0F) << "he stays upright";
}

TEST(FacingOfFrontTest, ReadsTheNearestOfTheFourDirections) {
	const float degree = std::numbers::pi_v<float> / 180.0F;
	EXPECT_EQ(facingOfFront(0.0F), CardinalDirection::Down);
	EXPECT_EQ(facingOfFront(40.0F * degree), CardinalDirection::Down);
	EXPECT_EQ(facingOfFront(50.0F * degree), CardinalDirection::Left);
	EXPECT_EQ(facingOfFront(180.0F * degree), CardinalDirection::Up);
	EXPECT_EQ(facingOfFront(270.0F * degree), CardinalDirection::Right);
	EXPECT_EQ(facingOfFront(-40.0F * degree), CardinalDirection::Down);
}

// A bed lays him at its point and its height, turned as it is, drawn facing down.
TEST_F(CreaturePoseTest, ABedTurnsHimWithIt) {
	walkedTo(kBed, {5.0F, 5.0F}, kQuarterTurn);
	doing(working, TaskState::Arrived);
	const CreaturePose lying = pose();
	EXPECT_EQ(lying.motion, "sleep") << "the item's motion, over the action's";
	ASSERT_TRUE(lying.point.has_value());
	EXPECT_NEAR(metersFromLanding(*lying.point).x, 5.0F, 1e-4F);
	EXPECT_NEAR(metersFromLanding(*lying.point).y, 5.5F, 1e-4F);
	EXPECT_EQ(lying.facing, CardinalDirection::Down);
	EXPECT_FLOAT_EQ(lying.rotation, kQuarterTurn);
	EXPECT_FLOAT_EQ(lying.height, 0.36F);
	ASSERT_TRUE(lying.restsOn.has_value());
	EXPECT_NEAR(metersFromLanding(lying.restsOn->position).y, 5.0F, 1e-4F);
	EXPECT_FLOAT_EQ(lying.restsOn->turnRadians, kQuarterTurn);
}
