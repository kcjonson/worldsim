#include "scenes/game/ui/models/EntityInfoModel.h"
#include <construction/ConstructionPoints.test.h>

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <construction/ConstructionWorld.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/World.h>

#include <gtest/gtest.h>

#include <vector>

namespace {

	using world_sim::EntityInfoModel;

	class EntityInfoModelVanishTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			const auto foundation = topology.commitFoundation(
				construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}, {0.0F, 10.0F}}), "Wood"
			);
			ASSERT_TRUE(foundation.ok());
			foundationId = foundation.id;
			const auto wall = topology.commitSegment(construction::test::at({1000, 1000}), construction::test::at({9000, 1000}), "Wood", "Standard", foundationId, topology.version());
			ASSERT_TRUE(wall.ok());
			wallId = wall.id;
			openingId = topology.addOpening(wallId, 0.5F, "Door", "Wood", "Regular");
			ASSERT_NE(openingId, construction::kInvalidOpening);
		}
		void TearDown() override { ecs::GoalTaskRegistry::Get().clear(); }

		EntityInfoModel::UpdateType refresh(const world_sim::Selection& selection) {
			return model.refresh(
				selection, world, assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), EntityInfoModel::Callbacks{}, &topology
			);
		}

		ecs::World						world;
		construction::ConstructionWorld topology;
		construction::FoundationId		foundationId = construction::kInvalidFoundation;
		construction::SegmentId			wallId = construction::kInvalidSegment;
		construction::OpeningId			openingId = construction::kInvalidOpening;
		EntityInfoModel					model;
	};

} // namespace

// A wall shown in the panel and then removed (demolished, cancelled, or taken by a cut) hides the panel
// rather than leaving the removed wall's content and its Demolish button on screen.
TEST_F(EntityInfoModelVanishTest, ARemovedWallHidesThePanel) {
	const world_sim::Selection selection = world_sim::WallSegmentSelection{wallId};
	ASSERT_EQ(refresh(selection), EntityInfoModel::UpdateType::Show);
	ASSERT_TRUE(topology.removeSegment(wallId));
	EXPECT_EQ(refresh(selection), EntityInfoModel::UpdateType::Hide);
	EXPECT_EQ(refresh(selection), EntityInfoModel::UpdateType::None) << "hidden once";
}

TEST_F(EntityInfoModelVanishTest, ARemovedOpeningHidesThePanel) {
	const world_sim::Selection selection = world_sim::OpeningSelection{openingId};
	ASSERT_EQ(refresh(selection), EntityInfoModel::UpdateType::Show);
	ASSERT_TRUE(topology.removeOpening(openingId));
	EXPECT_EQ(refresh(selection), EntityInfoModel::UpdateType::Hide);
}

TEST_F(EntityInfoModelVanishTest, ARemovedFoundationHidesThePanel) {
	const world_sim::Selection selection = world_sim::FoundationSelection{foundationId};
	ASSERT_EQ(refresh(selection), EntityInfoModel::UpdateType::Show);
	ASSERT_TRUE(topology.removeSegment(wallId));
	ASSERT_TRUE(topology.removeFoundation(foundationId));
	EXPECT_EQ(refresh(selection), EntityInfoModel::UpdateType::Hide);
}
