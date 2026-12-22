// The storage dialog's rule edits reach the storage container list colonists' chains read.

#include "StorageConfigDialogModel.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/AIDecisionSystem.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <utility>
#include <vector>

namespace world_sim {
	namespace {

		constexpr const char* kStone = "Test_DialogStone";
		constexpr const char* kStorageContainer = "Test_DialogStorageContainer";
		constexpr const char* kAxe = "Test_DialogAxe";
		constexpr const char* kToolShelf = "Test_DialogToolShelf";
		constexpr const char* kWood = "Test_DialogWood";
		constexpr const char* kTree = "Test_DialogTree";

		class StorageConfigDialogModelTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				auto&					registry = assets::AssetRegistry::Get();
				assets::AssetDefinition stone;
				stone.defName = kStone;
				stone.label = kStone;
				stone.category = assets::ItemCategory::RawMaterial;
				stone.capabilities.carryable = assets::CarryableCapability{1};
				stone.itemProperties = assets::ItemProperties{};
				stone.itemProperties->stackSize = 50;
				registry.registerTestDefinition(std::move(stone));
				assets::AssetDefinition containerDef;
				containerDef.defName = kStorageContainer;
				containerDef.label = kStorageContainer;
				containerDef.capabilities.storage = assets::StorageCapability{};
				registry.registerTestDefinition(std::move(containerDef));

				world.registerSystem<ecs::AIDecisionSystem>(registry, assets::RecipeRegistry::Get(), 7U);
				container = world.createEntity();
				ecs::setPosition(world, container, ecs::test::pointFromLanding(glm::vec2{0.0F, 0.0F}));
				world.addComponent<ecs::Appearance>(container, ecs::Appearance{kStorageContainer});
				ecs::Inventory inventory = ecs::Inventory::createForStorage();
				inventory.addItem(kStone, 4);
				world.addComponent<ecs::Inventory>(container, std::move(inventory));
				world.addComponent<ecs::StorageConfiguration>(container, ecs::StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));

				colonist = world.createEntity();
				ecs::Memory			memory;
				memory.rememberWorldEntity(ecs::test::pointFromLanding(glm::vec2{0.0F, 0.0F}), registry.getDefNameId(kStorageContainer), static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Storage)));
				world.addComponent<ecs::Memory>(colonist, std::move(memory));
				world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
				ecs::joinColony(world, colonist);

				model.setContainer(container, kStorageContainer);
				ASSERT_EQ(model.refresh(world, registry), StorageConfigDialogModel::UpdateType::Full);
				model.selectItem(kStone);
			}

			void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

			/// The priority the storage container list gives the storage container's stones.
			[[nodiscard]] ecs::StoragePriority listedPriority() {
				uint64_t stamp = 0;
				for (const queries::KnownStorageContainer& known : world.getSystem<ecs::AIDecisionSystem>().storageContainers(stamp)) {
					if (known.storageContainer == container) {
						return static_cast<ecs::StoragePriority>(known.priority);
					}
				}
				ADD_FAILURE() << "the storage container list has no entry for the storage container";
				return ecs::StoragePriority::Low;
			}

			ecs::World				 world;
			ecs::EntityID			 container = ecs::kInvalidEntity;
			ecs::EntityID			 colonist = ecs::kInvalidEntity;
			StorageConfigDialogModel model;
		};

		TEST_F(StorageConfigDialogModelTest, EveryRuleEditReachesTheStorageContainerList) {
			ASSERT_EQ(listedPriority(), ecs::StoragePriority::Medium);

			model.setPriority(ecs::StoragePriority::High);
			ASSERT_TRUE(model.addRule(world));
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::High) << "a rule naming the item";

			model.removeRule(world, 0);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Low) << "a rule removed";

			ASSERT_TRUE(model.addCategoryWildcard(world));
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Medium) << "a category wildcard";

			model.removeAllRules(world);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Low) << "every rule removed";

			model.addAllCategories(world);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Medium) << "every category accepted";
		}

		TEST_F(StorageConfigDialogModelTest, AddRuleTwiceForOneItemReplacesItsRule) {
			const auto& config = *world.getComponent<ecs::StorageConfiguration>(container);
			model.setMinAmount(200);
			ASSERT_TRUE(model.addRule(world));
			model.setPriority(ecs::StoragePriority::High);
			model.setMinAmount(800);
			model.setUnlimited(false);
			model.setMaxAmount(900);
			ASSERT_TRUE(model.addRule(world));

			ASSERT_EQ(config.getRuleCount(), 1U);
			EXPECT_EQ(config.getMinAmountFor(kStone, assets::ItemCategory::RawMaterial), 800U) << "the second minimum, not the sum";
			EXPECT_EQ(config.getMaxAmountFor(kStone, assets::ItemCategory::RawMaterial), 900U);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::High);
			(void)model.refresh(world, assets::AssetRegistry::Get());
			EXPECT_EQ(model.rulesForSelectedItem().size(), 1U);
		}

		TEST_F(StorageConfigDialogModelTest, AddAllTwiceKeepsOneRuleForTheCategory) {
			const auto& config = *world.getComponent<ecs::StorageConfiguration>(container);
			model.setUnlimited(false);
			model.setMaxAmount(10);
			ASSERT_TRUE(model.addRule(world));
			ASSERT_TRUE(model.addCategoryWildcard(world));
			ASSERT_TRUE(model.addCategoryWildcard(world));
			EXPECT_EQ(config.getRuleCount(), 2U) << "the item's own rule and one for its category";
			ASSERT_EQ(model.refresh(world, assets::AssetRegistry::Get()), StorageConfigDialogModel::UpdateType::Rules);
			EXPECT_EQ(model.rulesForSelectedItem().size(), 2U);
			ASSERT_NE(model.selectedItemData(), nullptr);
			EXPECT_EQ(model.selectedItemData()->requestedCount, 10U) << "its own rule's maximum, not the category's unlimited";
		}

		// The crafting dialog's answer for the same colony: a tree is a source of Wood once a colonist who knows it holds an axe.
		TEST_F(StorageConfigDialogModelTest, AWoodMinimumWithNoAxeInTheColonyIsBlockedOnTheTool) {
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition wood;
			wood.defName = kWood;
			wood.label = "Wood";
			wood.category = assets::ItemCategory::RawMaterial;
			wood.capabilities.carryable = assets::CarryableCapability{1};
			wood.itemProperties = assets::ItemProperties{};
			registry.registerTestDefinition(std::move(wood));
			assets::AssetDefinition tree;
			tree.defName = kTree;
			tree.capabilities.harvestable = assets::HarvestableCapability{};
			tree.capabilities.harvestable->yieldDefName = kWood;
			tree.capabilities.harvestable->requiredToolType = "Axe";
			registry.registerTestDefinition(std::move(tree));
			assets::AssetDefinition axe;
			axe.defName = kAxe;
			axe.category = assets::ItemCategory::Tool;
			axe.toolType = "Axe";
			axe.itemProperties = assets::ItemProperties{};
			registry.registerTestDefinition(std::move(axe));

			const auto refresh = [&] { return model.refresh(world, registry); };
			const auto sourceLine = [&] {
				return model.rulesForSelectedItem().size() == 1U ? sourceLineText(model.rulesForSelectedItem().front().source) : std::string{};
			};
			while (refresh() != StorageConfigDialogModel::UpdateType::None) {
			}
			model.selectItem(kWood);
			model.setMinAmount(10);
			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			EXPECT_EQ(sourceLine(), "No known source [X]");
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U);
			EXPECT_TRUE(model.newlyUnobtainableItems().front().missingTool.empty());

			const uint32_t treeId = registry.getDefNameId(kTree);
			world.getComponent<ecs::Memory>(colonist)->rememberWorldEntity(
				ecs::test::pointFromLanding(glm::vec2{5.0F, 5.0F}), treeId, registry.getCapabilityMask(treeId)
			);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Rules) << "an open dialog follows it";
			EXPECT_EQ(sourceLine(), "Needs a tool [no Axe]");
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U) << "another reason, another toast";
			EXPECT_EQ(missingToolText(model.newlyUnobtainableItems().front()), "Wood: Axe");
			EXPECT_FALSE(isMaterialObtainable(collectObtainableMaterials(world), kWood)) << "crafting says the same";

			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::None);
			EXPECT_TRUE(model.newlyUnobtainableItems().empty()) << "one toast for one reason";

			world.getComponent<ecs::Inventory>(colonist)->addItem(kAxe, 1);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Rules);
			EXPECT_EQ(sourceLine(), "Source known [OK]");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());
			EXPECT_TRUE(isMaterialObtainable(collectObtainableMaterials(world), kWood)) << "crafting says the same";
		}

		// The dialog offers the categories the storage container's definition lists and no others, so nothing the
		// player does in it puts a raw material on a shelf for tools.
		TEST_F(StorageConfigDialogModelTest, OffersOnlyTheCategoriesTheDefinitionLists) {
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition axe;
			axe.defName = kAxe;
			axe.label = kAxe;
			axe.category = assets::ItemCategory::Tool;
			axe.capabilities.carryable = assets::CarryableCapability{1};
			axe.itemProperties = assets::ItemProperties{};
			registry.registerTestDefinition(std::move(axe));
			assets::AssetDefinition shelfDef;
			shelfDef.defName = kToolShelf;
			shelfDef.label = kToolShelf;
			shelfDef.capabilities.storage = assets::StorageCapability{.acceptedCategories = {assets::ItemCategory::Tool}};
			registry.registerTestDefinition(shelfDef);

			const ecs::EntityID shelf = world.createEntity();
			ecs::setPosition(world, shelf, ecs::test::pointFromLanding(glm::vec2{6.0F, 0.0F}));
			world.addComponent<ecs::Appearance>(shelf, ecs::Appearance{kToolShelf});
			world.addComponent<ecs::Inventory>(shelf, ecs::Inventory::createForStorage());
			world.addComponent<ecs::StorageConfiguration>(shelf, ecs::StorageConfiguration::createDefault(*shelfDef.capabilities.storage));

			model.setContainer(shelf, kToolShelf);
			ASSERT_EQ(model.refresh(world, registry), StorageConfigDialogModel::UpdateType::Full);
			EXPECT_EQ(model.acceptedCategories(), std::vector<assets::ItemCategory>{assets::ItemCategory::Tool});
			ASSERT_EQ(model.availableItems().size(), 1U);
			EXPECT_EQ(model.availableItems().front().defName, kAxe);

			model.removeAllRules(world);
			model.addAllCategories(world);
			const ecs::StorageConfiguration* rules = world.getComponent<ecs::StorageConfiguration>(shelf);
			EXPECT_TRUE(rules->acceptsItem(kAxe, assets::ItemCategory::Tool));
			EXPECT_FALSE(rules->acceptsItem(kStone, assets::ItemCategory::RawMaterial))
				<< "every category the shelf holds, not every category";
		}

	} // namespace
} // namespace world_sim
