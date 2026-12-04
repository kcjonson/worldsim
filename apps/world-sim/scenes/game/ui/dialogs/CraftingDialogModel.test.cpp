// The crafting dialog's model: what it says of a recipe before the order is given.

#include "CraftingDialogModel.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>

#include <gtest/gtest.h>

#include <string>
#include <utility>

namespace world_sim {
	namespace {

		constexpr const char* kStation = "Test_CraftStation";
		constexpr const char* kRecipe = "Test_CraftRecipe";

		class CraftingDialogModelTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				assets::AssetDefinition stationDef;
				stationDef.defName = kStation;
				stationDef.label = kStation;
				assets::AssetRegistry::Get().registerTestDefinition(std::move(stationDef));
				station = world.createEntity();
			}

			void TearDown() override {
				assets::RecipeRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
			}

			/// The dialog's details of a recipe of `workAmount` at the station.
			[[nodiscard]] const SelectedRecipeDetails& detailsOf(float workAmount) {
				assets::RecipeDef recipe;
				recipe.defName = kRecipe;
				recipe.label = kRecipe;
				recipe.stationDefName = kStation;
				recipe.workAmount = workAmount;
				assets::RecipeRegistry::Get().registerTestRecipe(recipe);
				model.setStation(station, kStation);
				EXPECT_EQ(model.refresh(world, assets::RecipeRegistry::Get()), CraftingDialogModel::UpdateType::Full);
				return model.selectedDetails();
			}

			ecs::World			world;
			ecs::EntityID		station = ecs::kInvalidEntity;
			CraftingDialogModel model;
		};

		TEST_F(CraftingDialogModelTest, WorkTimeIsTheCraftActionsDuration) {
			constexpr float	  kWorkAmount = 90.0F;
			const ecs::Action craft = ecs::Action::Craft(
				ecs::testing::shippedActions(), kRecipe, static_cast<uint64_t>(station), {0.0F, 0.0F}, kWorkAmount, {}, {}
			);
			const SelectedRecipeDetails& details = detailsOf(kWorkAmount);
			EXPECT_FLOAT_EQ(details.workSeconds, craft.duration);
			EXPECT_FLOAT_EQ(details.workSeconds, 0.9F);
			EXPECT_EQ(workTimeText(details.workSeconds), "0.9 seconds");
		}

		TEST(CraftingWorkTimeText, TenthsUnderTenSecondsThenWholeSeconds) {
			EXPECT_EQ(workTimeText(0.0F), "0 seconds");
			EXPECT_EQ(workTimeText(1.0F), "1 second");
			EXPECT_EQ(workTimeText(1.2F), "1.2 seconds");
			EXPECT_EQ(workTimeText(1.5F), "1.5 seconds");
			EXPECT_EQ(workTimeText(1.96F), "2 seconds");
			EXPECT_EQ(workTimeText(5.0F), "5 seconds");
			EXPECT_EQ(workTimeText(9.96F), "10 seconds");
			EXPECT_EQ(workTimeText(12.34F), "12 seconds");
		}

	} // namespace
} // namespace world_sim
