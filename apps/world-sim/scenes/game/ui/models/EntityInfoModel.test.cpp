#include "scenes/game/ui/models/EntityInfoModel.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/World.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

using world_sim::EntityInfoModel;

// GameScene hands the model a live selection (LiveSelection.h), so a thing that went reaches it as no selection.
TEST(EntityInfoModelTest, TheEndOfASelectionHidesThePanelOnce) {
	ecs::World		world;
	EntityInfoModel model;
	const worldview::DrawnMovers movers;
	const auto		refresh = [&](const world_sim::Selection& selection) {
		 return model.refresh(
			 selection, world, movers, assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), EntityInfoModel::Callbacks{}, 0.0
		 );
	};
	EXPECT_EQ(refresh(world_sim::NoSelection{}), EntityInfoModel::UpdateType::None);
	EXPECT_EQ(
		refresh(world_sim::WorldEntitySelection{.defName = "Test_InfoModelTree", .point = world::test::origin()}), EntityInfoModel::UpdateType::Show
	);
	EXPECT_TRUE(model.isVisible());
	EXPECT_EQ(refresh(world_sim::NoSelection{}), EntityInfoModel::UpdateType::Hide);
	EXPECT_FALSE(model.isVisible());
	EXPECT_EQ(refresh(world_sim::NoSelection{}), EntityInfoModel::UpdateType::None);
}
