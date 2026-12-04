// The crafting dialog's model and the station panel: what they say of a recipe's time and materials.

#include "CraftingDialogModel.h"

#include "scenes/game/ui/adapters/CraftingAdapter.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/WorkSources.h>

#include <gtest/gtest.h>

#include <glm/vec2.hpp>

#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace world_sim {
	namespace {

		constexpr const char* kStation = "Test_CraftStation";
		constexpr const char* kRecipe = "Test_CraftRecipe";
		constexpr const char* kWood = "Test_CraftWood";
		constexpr const char* kTree = "Test_CraftTree";
		constexpr const char* kAxe = "Test_CraftAxe";
		constexpr const char* kAxeToolType = "Axe";
		constexpr uint32_t	  kWoodNeeded = 6;

		class CraftingDialogModelTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				auto& registry = assets::AssetRegistry::Get();

				assets::AssetDefinition stationDef;
				stationDef.defName = kStation;
				stationDef.label = kStation;
				registry.registerTestDefinition(std::move(stationDef));

				assets::AssetDefinition wood;
				wood.defName = kWood;
				wood.label = "Wood";
				wood.category = assets::ItemCategory::RawMaterial;
				wood.capabilities.carryable = assets::CarryableCapability{1};
				wood.itemProperties = assets::ItemProperties{};
				wood.itemProperties->stackSize = 40;
				registry.registerTestDefinition(std::move(wood));

				assets::AssetDefinition tree;
				tree.defName = kTree;
				tree.label = kTree;
				tree.capabilities.harvestable = assets::HarvestableCapability{};
				tree.capabilities.harvestable->yieldDefName = kWood;
				tree.capabilities.harvestable->requiredToolType = kAxeToolType;
				registry.registerTestDefinition(std::move(tree));

				assets::AssetDefinition axe;
				axe.defName = kAxe;
				axe.label = kAxe;
				axe.category = assets::ItemCategory::Tool;
				axe.toolType = kAxeToolType;
				axe.capabilities.carryable = assets::CarryableCapability{1};
				axe.itemProperties = assets::ItemProperties{};
				registry.registerTestDefinition(std::move(axe));

				station = world.createEntity();
				colonist = world.createEntity();
				world.addComponent<ecs::Memory>(colonist);
				world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
				ecs::joinColony(world, colonist);
			}

			void TearDown() override {
				assets::RecipeRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
			}

			/// A recipe of `workAmount` at the station that takes kWoodNeeded Wood, queued there once.
			void queueWoodRecipe(float workAmount) {
				assets::RecipeDef recipe;
				recipe.defName = kRecipe;
				recipe.label = kRecipe;
				recipe.stationDefName = kStation;
				recipe.inputs.push_back({kWood, 0, kWoodNeeded});
				recipe.workAmount = workAmount;
				assets::RecipeRegistry::Get().registerTestRecipe(recipe);
				ecs::WorkQueue queue;
				queue.addJob(kRecipe, 1);
				world.addComponent<ecs::WorkQueue>(station, std::move(queue));
			}

			/// The dialog's details of the queued recipe, read fresh.
			[[nodiscard]] const SelectedRecipeDetails& details() {
				model.setStation(station, kStation);
				EXPECT_EQ(model.refresh(world, assets::RecipeRegistry::Get()), CraftingDialogModel::UpdateType::Full);
				return model.selectedDetails();
			}

			void remember(ecs::EntityID who, const char* defName, glm::vec2 position) {
				const auto&	   registry = assets::AssetRegistry::Get();
				const uint32_t id = registry.getDefNameId(defName);
				world.getComponent<ecs::Memory>(who)->rememberWorldEntity(position, id, registry.getCapabilityMask(id));
			}

			/// Whether the work system offers the colonist a tree to cut for Wood.
			[[nodiscard]] bool offeredACut() {
				const auto&		 registry = assets::AssetRegistry::Get();
				ecs::WorkSources sources;
				sources.begin(
					*world.getComponent<ecs::Memory>(colonist), registry, *world.getComponent<ecs::Inventory>(colonist), {0.0F, 0.0F}
				);
				return !sources.harvestablesYielding(registry.getDefNameId(kWood)).empty();
			}

			/// The station panel's "Blocked" value; empty when it shows none.
			[[nodiscard]] std::string panelBlocked() {
				for (const InfoSlot& slot : adaptCraftingStatus(world, station, kStation).slots) {
					if (const auto* text = std::get_if<TextSlot>(&slot); text != nullptr && text->label == "Blocked") {
						return text->value;
					}
				}
				return {};
			}

			/// The items the station panel lists under `header`; empty when it has no such list.
			[[nodiscard]] std::vector<std::string> panelList(const std::string& header) {
				for (const InfoSlot& slot : adaptCraftingStatus(world, station, kStation).slots) {
					if (const auto* list = std::get_if<TextListSlot>(&slot); list != nullptr && list->header == header) {
						return list->items;
					}
				}
				return {};
			}

			ecs::World			world;
			ecs::EntityID		station = ecs::kInvalidEntity;
			ecs::EntityID		colonist = ecs::kInvalidEntity;
			CraftingDialogModel model;
		};

		TEST_F(CraftingDialogModelTest, WorkTimeIsTheCraftActionsDuration) {
			constexpr float	  kWorkAmount = 90.0F;
			const ecs::Action craft = ecs::Action::Craft(
				ecs::testing::shippedActions(), kRecipe, static_cast<uint64_t>(station), {0.0F, 0.0F}, kWorkAmount, {}, {}
			);
			queueWoodRecipe(kWorkAmount);
			const SelectedRecipeDetails& recipe = details();
			EXPECT_FLOAT_EQ(recipe.workSeconds, craft.duration);
			EXPECT_FLOAT_EQ(recipe.workSeconds, 0.9F);
			EXPECT_EQ(workTimeText(recipe.workSeconds), "0.9 seconds");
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

		TEST_F(CraftingDialogModelTest, WoodFromATreeIsBlockedWhileNoColonistHoldsAnAxe) {
			queueWoodRecipe(90.0F);
			remember(colonist, kTree, {5.0F, 5.0F});
			ASSERT_FALSE(offeredACut()) << "the work system offers no cut without the tool";

			const SelectedRecipeDetails& recipe = details();
			EXPECT_FALSE(recipe.canCraft);
			ASSERT_EQ(recipe.materials.size(), 1U);
			EXPECT_FALSE(recipe.materials[0].obtainable);
			EXPECT_EQ(recipe.materials[0].missingTool, kAxeToolType);
			EXPECT_EQ(materialLineText(recipe.materials[0]), "6x Wood [no Axe]");
			ASSERT_EQ(model.recipes().size(), 1U);
			EXPECT_FALSE(model.recipes()[0].canCraft);

			EXPECT_EQ(panelBlocked(), "Missing a tool");
			EXPECT_EQ(panelList("Needs a tool no colonist holds"), std::vector<std::string>{"Wood: Axe"});
			EXPECT_TRUE(panelList("No known source for").empty());
		}

		TEST_F(CraftingDialogModelTest, AnAxeAColonistHoldsUnblocksTheWood) {
			queueWoodRecipe(90.0F);
			remember(colonist, kTree, {5.0F, 5.0F});
			world.getComponent<ecs::Inventory>(colonist)->addItem(kAxe, 1);
			ASSERT_TRUE(offeredACut()) << "the work system offers the cut to a colonist with the tool in the pack";

			const SelectedRecipeDetails& recipe = details();
			EXPECT_TRUE(recipe.canCraft);
			ASSERT_EQ(recipe.materials.size(), 1U);
			EXPECT_TRUE(recipe.materials[0].obtainable);
			EXPECT_TRUE(recipe.materials[0].missingTool.empty());
			EXPECT_EQ(materialLineText(recipe.materials[0]), "6x Wood [OK]");
			EXPECT_TRUE(panelBlocked().empty());
		}

		// Colonists never fetch a tool, and colony work is offered to colonists only.
		TEST_F(CraftingDialogModelTest, AnAxeNoColonistHoldsCutsNothing) {
			queueWoodRecipe(90.0F);
			remember(colonist, kTree, {5.0F, 5.0F});
			const ecs::EntityID container = world.createEntity();
			ecs::Inventory		stored = ecs::Inventory::createForStorage();
			stored.addItem(kAxe, 1);
			world.addComponent<ecs::Inventory>(container, std::move(stored));
			const ecs::EntityID stranger = world.createEntity();
			ecs::Inventory		pack = ecs::Inventory::createForColonist();
			pack.addItem(kAxe, 1);
			world.addComponent<ecs::Inventory>(stranger, std::move(pack));
			ASSERT_FALSE(offeredACut());

			const SelectedRecipeDetails& recipe = details();
			EXPECT_FALSE(recipe.canCraft);
			EXPECT_EQ(recipe.materials[0].missingTool, kAxeToolType);
			EXPECT_EQ(panelBlocked(), "Missing a tool");
		}

		TEST_F(CraftingDialogModelTest, LooseOrStoredWoodNeedsNoTool) {
			queueWoodRecipe(90.0F);
			remember(colonist, kTree, {5.0F, 5.0F});
			remember(colonist, kWood, {2.0F, 0.0F});
			EXPECT_TRUE(details().canCraft) << "a pile a colonist has seen";
			EXPECT_TRUE(details().materials[0].missingTool.empty());
			EXPECT_TRUE(panelBlocked().empty());

			world.getComponent<ecs::Memory>(colonist)->clear();
			remember(colonist, kTree, {5.0F, 5.0F});
			ASSERT_FALSE(details().canCraft);
			const ecs::EntityID container = world.createEntity();
			ecs::Inventory		stored = ecs::Inventory::createForStorage();
			stored.addItem(kWood, kWoodNeeded);
			world.addComponent<ecs::Inventory>(container, std::move(stored));
			EXPECT_TRUE(details().canCraft) << "Wood in a storage container";
			EXPECT_TRUE(panelBlocked().empty());
		}

		TEST_F(CraftingDialogModelTest, WoodNobodyHasSeenASourceOfNamesNoTool) {
			queueWoodRecipe(90.0F);

			const SelectedRecipeDetails& recipe = details();
			EXPECT_FALSE(recipe.canCraft);
			ASSERT_EQ(recipe.materials.size(), 1U);
			EXPECT_TRUE(recipe.materials[0].missingTool.empty());
			EXPECT_EQ(materialLineText(recipe.materials[0]), "6x Wood [X]");
			EXPECT_EQ(panelBlocked(), "No materials found nearby");
			EXPECT_EQ(panelList("No known source for"), std::vector<std::string>{"Wood"});
			EXPECT_TRUE(panelList("Needs a tool no colonist holds").empty());
		}

	} // namespace
} // namespace world_sim
