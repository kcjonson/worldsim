// The storage dialog's rule edits reach the storage container list colonists' chains read.

#include "StorageConfigDialogModel.h"
#include "storage/StorageContents.h"

#include "scenes/game/ui/adapters/ResourcesAdapter.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/StorageChanges.h>
#include <ecs/UniqueItems.h>
#include <ecs/Wearing.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/ColonyStock.h>

#include <ecs/ItemCounts.test.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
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
				addItem(inventory, kStone, 4);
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

			/// Wood, a tree that yields it to an axe, and the axe; the dialog settled on Wood with the tree remembered or not.
			void selectWood(bool treeKnown) {
				auto&					registry = assets::AssetRegistry::Get();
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
				if (treeKnown) {
					remember(kTree);
				}
				while (refresh() != StorageConfigDialogModel::UpdateType::None) {
				}
				model.selectItem(kWood);
			}

			void remember(const char* defName) {
				const auto&	   registry = assets::AssetRegistry::Get();
				const uint32_t id = registry.getDefNameId(defName);
				world.getComponent<ecs::Memory>(colonist)->rememberWorldEntity(
					ecs::test::pointFromLanding(glm::vec2{5.0F, 5.0F}), id, registry.getCapabilityMask(id)
				);
			}

			/// Another storage container for raw materials, empty, that the colonist remembers.
			ecs::EntityID storageContainerAt(glm::vec2 position) {
				const ecs::EntityID		 other = world.createEntity();
				const world::WorldPoint at = ecs::test::pointFromLanding(position);
				ecs::setPosition(world, other, at);
				world.addComponent<ecs::Appearance>(other, ecs::Appearance{kStorageContainer});
				world.addComponent<ecs::Inventory>(other, ecs::Inventory::createForStorage());
				world.addComponent<ecs::StorageConfiguration>(other, ecs::StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));
				const auto&	   registry = assets::AssetRegistry::Get();
				const uint32_t id = registry.getDefNameId(kStorageContainer);
				world.getComponent<ecs::Memory>(colonist)->rememberWorldEntity(at, id, registry.getCapabilityMask(id));
				return other;
			}

			StorageConfigDialogModel::UpdateType refresh() { return model.refresh(world, assets::AssetRegistry::Get()); }

			/// The rule naming the selected item; null when only its category's takes it.
			[[nodiscard]] const DisplayRule* ownRule() const {
				const std::vector<DisplayRule>& rules = model.rulesForSelectedItem();
				const auto						found = std::ranges::find(rules, false, &DisplayRule::isWildcard);
				return found != rules.end() ? &*found : nullptr;
			}

			/// The source line of the selected item's own rule; empty when it has none.
			[[nodiscard]] std::string sourceLine() const {
				const DisplayRule* rule = ownRule();
				return rule != nullptr && rule->hasSourceLine ? sourceLineText(rule->source) : std::string{};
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

			model.removeRule(world, 1);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Medium) << "the item's rule removed, its category's governs it again";

			model.removeRule(world, 0);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Low) << "the category's rule removed";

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

			ASSERT_EQ(config.getRuleCount(), 2U) << "its own, and its category's as it was";
			EXPECT_EQ(config.getPriorityFor(kWood, assets::ItemCategory::RawMaterial), ecs::StoragePriority::Medium);
			EXPECT_EQ(config.governingRule(kStone, assets::ItemCategory::RawMaterial)->minAmount, 800U) << "the second minimum, not the sum";
			EXPECT_EQ(config.governingRule(kStone, assets::ItemCategory::RawMaterial)->maxAmount, 900U);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::High);
			(void)model.refresh(world, assets::AssetRegistry::Get());
			EXPECT_EQ(model.rulesForSelectedItem().size(), 2U);
		}

		TEST_F(StorageConfigDialogModelTest, ARuledOutItemIsListedWithNoRuleThatTakesIt) {
			auto& config = *world.getComponent<ecs::StorageConfiguration>(container);
			(void)refresh();
			ASSERT_EQ(model.rulesForSelectedItem().size(), 1U) << "its category's";
			config.refuseItem(kStone, assets::ItemCategory::RawMaterial);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Rules);
			EXPECT_TRUE(model.rulesForSelectedItem().empty());
			ASSERT_NE(model.selectedItemData(), nullptr);
			EXPECT_FALSE(model.selectedItemData()->hasRules);

			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			EXPECT_EQ(model.rulesForSelectedItem().size(), 1U) << "taken again";

			config.refuseItem(kStone, assets::ItemCategory::RawMaterial);
			ASSERT_TRUE(model.addCategoryWildcard(world));
			EXPECT_TRUE(config.acceptsItem(kStone, assets::ItemCategory::RawMaterial)) << "with all of its category";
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

		// The crafting dialog's answer for the same colony: a tree is a source of Wood once a colonist who knows it could have an axe.
		TEST_F(StorageConfigDialogModelTest, AWoodMinimumWithNoAxeInTheColonyIsBlockedOnTheTool) {
			selectWood(/*treeKnown=*/false);
			model.setMinAmount(10);
			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			EXPECT_EQ(sourceLine(), "No known source [X]");
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U);
			EXPECT_TRUE(model.newlyUnobtainableItems().front().missingTool.empty());

			remember(kTree);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Rules) << "an open dialog follows it";
			EXPECT_EQ(sourceLine(), "Needs a tool [no Axe]");
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U) << "another reason, another toast";
			EXPECT_EQ(missingToolText(model.newlyUnobtainableItems().front()), "Wood: Axe");
			EXPECT_FALSE(isMaterialObtainable(collectObtainableMaterials(world, ecs::kInvalidEntity), kWood, 1)) << "crafting says the same";

			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::None);
			EXPECT_TRUE(model.newlyUnobtainableItems().empty()) << "one toast for one reason";

			addItem(world, *world.getComponent<ecs::Inventory>(colonist), kAxe, 1);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Rules);
			EXPECT_EQ(sourceLine(), "Source known [OK]");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());
			EXPECT_TRUE(isMaterialObtainable(collectObtainableMaterials(world, ecs::kInvalidEntity), kWood, 1)) << "crafting says the same";
		}

		// A category's minimum is short, met, and sourced as a whole, and an item under it is told by its own alone.
		TEST_F(StorageConfigDialogModelTest, ACategoryAndAnItemUnderItAreEachToldByTheirOwnMinimum) {
			selectWood(/*treeKnown=*/false);
			const auto categoryLine = [&] {
				const std::vector<DisplayRule>& rules = model.rulesForSelectedItem();
				const auto						found = std::ranges::find(rules, true, &DisplayRule::isWildcard);
				return found != rules.end() && found->hasSourceLine ? sourceLineText(found->source) : std::string{};
			};
			model.setPriority(ecs::StoragePriority::High);
			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			EXPECT_EQ(categoryLine(), "") << "it has no minimum";

			world.getComponent<ecs::StorageConfiguration>(container)->setRule(
				{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}
			);
			(void)refresh();
			EXPECT_EQ(categoryLine(), "No known source [X]");
			EXPECT_EQ(sourceLine(), "None to haul yet") << "Wood has no minimum of its own";
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U);
			EXPECT_EQ(model.newlyUnobtainableItems().front().label, "Raw Materials");

			remember(kTree);
			(void)refresh();
			EXPECT_EQ(categoryLine(), "Needs a tool [no Axe]");
			EXPECT_EQ(sourceLine(), "None to haul yet");
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U);
			EXPECT_EQ(missingToolText(model.newlyUnobtainableItems().front()), "Raw Materials: Axe");

			addItem(*world.getComponent<ecs::Inventory>(container), kStone, 6);
			(void)refresh();
			EXPECT_EQ(categoryLine(), "None to haul yet") << "ten Stone are its minimum";
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());
		}

		// An item and its category short together are one shortage to the player, told by the item.
		TEST_F(StorageConfigDialogModelTest, AnItemAndItsCategoryShortTogetherRaiseOneToast) {
			selectWood(/*treeKnown=*/false);
			auto&	   config = *world.getComponent<ecs::StorageConfiguration>(container);
			const auto keepWood = [&](uint32_t minimum) {
				config.setRule({.defName = kWood, .category = assets::ItemCategory::RawMaterial, .minAmount = minimum});
			};
			const auto toasts = [&] {
				(void)refresh();
				std::vector<std::string> texts;
				for (const UnobtainableItem& item : model.newlyUnobtainableItems()) {
					texts.push_back(item.missingTool.empty() ? item.label : missingToolText(item));
				}
				return texts;
			};
			using Toasts = std::vector<std::string>;
			config.setRule({.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10});
			keepWood(5);
			EXPECT_EQ(toasts(), Toasts{"Wood"});
			const std::vector<DisplayRule>& rules = model.rulesForSelectedItem();
			ASSERT_EQ(rules.size(), 2U);
			for (const DisplayRule& rule : rules) {
				EXPECT_EQ(sourceLineText(rule.source), "No known source [X]") << rule.label;
			}
			remember(kTree);
			EXPECT_EQ(toasts(), Toasts{"Wood: Axe"});
			EXPECT_EQ(toasts(), Toasts{});

			keepWood(0);
			EXPECT_EQ(toasts(), Toasts{"Raw Materials: Axe"}) << "the category is short by itself now";
			EXPECT_EQ(toasts(), Toasts{});
		}

		// Learning of a source that takes another tool may change which one a category names, whichever is learned of first.
		TEST_F(StorageConfigDialogModelTest, ACategoryThatNeedsAToolToastsOnceWhicheverIsNamed) {
			selectWood(/*treeKnown=*/false);
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition reed = *registry.getDefinition(kWood);
			reed.defName = "Test_DialogReed";
			reed.label = "Reed";
			registry.registerTestDefinition(std::move(reed));
			assets::AssetDefinition bed;
			bed.defName = "Test_DialogReedBed";
			bed.capabilities.harvestable = assets::HarvestableCapability{};
			bed.capabilities.harvestable->yieldDefName = "Test_DialogReed";
			bed.capabilities.harvestable->requiredToolType = "Sickle";
			registry.registerTestDefinition(std::move(bed));
			world.getComponent<ecs::StorageConfiguration>(container)->setRule(
				{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}
			);
			for (const auto& [first, second] : {std::pair{kTree, "Test_DialogReedBed"}, std::pair{"Test_DialogReedBed", kTree}}) {
				SCOPED_TRACE(first);
				world.getComponent<ecs::Memory>(colonist)->clear();
				(void)refresh();
				remember(first);
				(void)refresh();
				ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U);
				EXPECT_FALSE(model.newlyUnobtainableItems().front().missingTool.empty());
				remember(second);
				(void)refresh();
				EXPECT_TRUE(model.newlyUnobtainableItems().empty());
			}
		}

		// Nobody cuts for a rule with no minimum, so a tree, with an axe or without, is neither its source nor a warning.
		TEST_F(StorageConfigDialogModelTest, ARuleWithNoMinimumWaitsForLooseItemsWhateverCanBeCut) {
			selectWood(/*treeKnown=*/true);
			model.setPriority(ecs::StoragePriority::High);
			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			EXPECT_EQ(sourceLine(), "None to haul yet") << "a known tree and no axe";
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());

			addItem(world, *world.getComponent<ecs::Inventory>(colonist), kAxe, 1);
			(void)refresh();
			EXPECT_EQ(sourceLine(), "None to haul yet") << "an axe nobody will swing for it";
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());

			remember(kWood);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Rules);
			EXPECT_EQ(sourceLine(), "Source known [OK]") << "a loose pile";
		}

		TEST_F(StorageConfigDialogModelTest, AMetMinimumWarnsOfNothingUntilItIsShortAgain) {
			selectWood(/*treeKnown=*/true);
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			ASSERT_EQ(addItem(stored, kWood, 3), 3U);
			model.setMinAmount(3);
			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			EXPECT_EQ(sourceLine(), "None to haul yet");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());

			removeItem(stored, kWood, 1);
			(void)refresh();
			EXPECT_EQ(sourceLine(), "Needs a tool [no Axe]");
			EXPECT_EQ(model.newlyUnobtainableItems().size(), 1U);
		}

		// Short of its minimum a container takes from one of a higher level, and says so; at its minimum it does not.
		TEST_F(StorageConfigDialogModelTest, AHigherContainerIsASourceUntilTheMinimumIsMet) {
			const ecs::EntityID full = storageContainerAt({8.0F, 0.0F});
			addItem(*world.getComponent<ecs::Inventory>(full), kStone, 50);
			world.getComponent<ecs::StorageConfiguration>(full)->rules[0].priority = ecs::StoragePriority::Critical;

			model.setMinAmount(10);
			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			EXPECT_EQ(sourceLine(), "Source known [OK]");
			addItem(*world.getComponent<ecs::Inventory>(container), kStone, 6);
			(void)refresh();
			EXPECT_EQ(sourceLine(), "None to haul yet") << "no longer short, and the other is above it";

			// Shared goods don't belong in an owned container, so they are hauled out of it whatever the levels.
			const ecs::EntityID bo = world.createEntity();
			world.addComponent<ecs::Colonist>(bo, ecs::Colonist{"Bo"});
			ecs::setOwner(world, full, bo);
			(void)refresh();
			EXPECT_EQ(sourceLine(), "Source known [OK]");
		}

		// Goods somebody remembers and another colonist knows are gone are no source.
		TEST_F(StorageConfigDialogModelTest, GoodsAColonistKnowsAreGoneAreNoSource) {
			model.setMinAmount(10);
			ASSERT_TRUE(model.addRule(world));
			remember(kStone);
			world.getComponent<ecs::Inventory>(container)->items.clear();
			(void)refresh();
			EXPECT_EQ(sourceLine(), "Source known [OK]");
			EXPECT_TRUE(isMaterialObtainable(collectObtainableMaterials(world, ecs::kInvalidEntity), kStone, 1)) << "crafting says the same";
			const ecs::EntityID taker = world.createEntity();
			world.addComponent<ecs::Memory>(taker);
			ecs::joinColony(world, taker);
			ecs::forgetGone(
				world, *world.getComponent<ecs::Memory>(taker), ecs::test::pointFromLanding(glm::vec2{5.0F, 5.0F}),
				assets::AssetRegistry::Get().getDefNameId(kStone)
			);
			(void)refresh();
			EXPECT_NE(sourceLine(), "Source known [OK]");
			EXPECT_FALSE(isMaterialObtainable(collectObtainableMaterials(world, ecs::kInvalidEntity), kStone, 1)) << "crafting says the same";
		}

		// Nobody cuts or hauls for a container that takes no more, so with no axe about it neither asks for one nor warns.
		TEST_F(StorageConfigDialogModelTest, AFullContainerSaysNoRoomAndWarnsOfNothing) {
			selectWood(/*treeKnown=*/true);
			model.setMinAmount(10);
			ASSERT_TRUE(model.addRule(world));
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			const uint32_t	slots = stored.maxCapacity;
			stored.maxCapacity = 1; // the stones' own slot
			(void)refresh();
			EXPECT_EQ(sourceLine(), "No room for more");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());

			stored.maxCapacity = slots;
			(void)refresh();
			EXPECT_EQ(sourceLine(), "Needs a tool [no Axe]") << "short of the minimum with room for more";
			EXPECT_EQ(model.newlyUnobtainableItems().size(), 1U);
		}

		TEST_F(StorageConfigDialogModelTest, ACratedContainerWarnsOfNothing) {
			selectWood(/*treeKnown=*/true);
			model.setMinAmount(10);
			ASSERT_TRUE(model.addRule(world));
			world.addComponent<ecs::Packaged>(container, ecs::Packaged{});
			(void)refresh();
			EXPECT_EQ(sourceLine(), "No room for more");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());
		}

		TEST_F(StorageConfigDialogModelTest, AMinimumAboveTheMaximumCountsAsTheMaximum) {
			selectWood(/*treeKnown=*/true);
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			ASSERT_EQ(addItem(stored, kWood, 2), 2U);
			model.setMinAmount(10);
			model.setUnlimited(false);
			model.setMaxAmount(3);
			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			ASSERT_NE(ownRule(), nullptr);
			EXPECT_EQ(ownRule()->minAmount, 3U);
			EXPECT_EQ(sourceLine(), "Needs a tool [no Axe]") << "one short of the maximum";

			ASSERT_EQ(addItem(stored, kWood, 1), 1U);
			(void)refresh();
			EXPECT_EQ(sourceLine(), "No room for more") << "at the maximum, though the minimum typed is higher";
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());
		}

		TEST_F(StorageConfigDialogModelTest, TheItemListCountsEveryStack) {
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			ASSERT_EQ(addItem(stored, kStone, 56), 56U);
			ASSERT_EQ(stored.items.size(), 2U) << "a stack of 50 and one of 10";
			(void)refresh();
			ASSERT_NE(model.selectedItemData(), nullptr);
			EXPECT_EQ(model.selectedItemData()->currentCount, 60U);
		}

		// What somebody owns counts toward a shared container's rules, and in the player's count, and is named under it too.
		TEST_F(StorageConfigDialogModelTest, TheItemListCountsWhatSomebodyOwns) {
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition axe;
			axe.defName = kAxe;
			axe.label = kAxe;
			axe.category = assets::ItemCategory::Tool;
			axe.capabilities.carryable = assets::CarryableCapability{1};
			axe.itemProperties = assets::ItemProperties{};
			axe.itemProperties->stackSize = 1;
			registry.registerTestDefinition(std::move(axe));
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			ASSERT_EQ(addItem(world, stored, kAxe, 2), 2U);
			model.selectItem(kAxe);
			(void)refresh();
			ASSERT_NE(model.selectedItemData(), nullptr);
			EXPECT_EQ(model.selectedItemData()->currentCount, 2U);
			const ecs::EntityID ana = world.createEntity();
			world.addComponent<ecs::Colonist>(ana, ecs::Colonist{"Ana"});
			while (refresh() != StorageConfigDialogModel::UpdateType::None) {
			}
			ecs::setOwner(world, stored.items.back().uniqueItem, ana);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Inventory) << "the open dialog shows it";
			EXPECT_EQ(model.selectedItemData()->currentCount, 2U);
			const std::vector<OwnedItem> hers{{.defName = kAxe, .name = {.kind = kAxe, .owner = "(Ana's)"}, .count = 1}};
			EXPECT_EQ(model.ownedItems(), hers);
			ecs::setOwner(world, stored.items[stored.items.size() - 2].uniqueItem, ana);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Inventory);
			ASSERT_EQ(model.ownedItems().size(), 1U) << "one row for the two alike";
			EXPECT_EQ(model.ownedItems().front().count, 2U);

			// One that is hers already comes and goes.
			ecs::Goods another = ecs::makeGoods(world, kAxe, 1);
			ecs::setOwner(world, another.uniqueItems().front(), ana);
			ASSERT_TRUE(stored.addItem(std::move(another)).empty());
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Inventory);
			ASSERT_EQ(model.ownedItems().size(), 1U);
			EXPECT_EQ(model.ownedItems().front().count, 3U);
			EXPECT_EQ(model.selectedItemData()->currentCount, 3U);
			removeItem(stored, kAxe, 1);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Inventory);
			ASSERT_EQ(model.ownedItems().size(), 1U);
			EXPECT_EQ(model.ownedItems().front().count, 2U);
			EXPECT_EQ(model.selectedItemData()->currentCount, 2U);

			for (const ecs::ItemStack& stack : stored.items) {
				ecs::setOwner(world, stack.uniqueItem, ecs::kInvalidEntity);
			}
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Inventory);
			EXPECT_TRUE(model.ownedItems().empty());
		}

		// The Contents tab's rows: categories in the container's order with any it doesn't hold last, one row for all that is
		// alike however many slots it fills, and one of its own for each owner, two of the same name included.
		TEST_F(StorageConfigDialogModelTest, TheContentsHaveARowForEachStackOfThingsAlike) {
			auto&		registry = assets::AssetRegistry::Get();
			const auto	define = [&registry](const char* defName, const char* label, assets::ItemCategory category, uint32_t stackSize) {
				 assets::AssetDefinition definition;
				 definition.defName = defName;
				 definition.label = label;
				 definition.category = category;
				 definition.capabilities.carryable = assets::CarryableCapability{1};
				 definition.itemProperties = assets::ItemProperties{};
				 definition.itemProperties->stackSize = stackSize;
				 definition.toolType = category == assets::ItemCategory::Tool ? defName : "";
				 registry.registerTestDefinition(std::move(definition));
			};
			define(kAxe, "Axe", assets::ItemCategory::Tool, 1);
			define(kWood, "Wood", assets::ItemCategory::RawMaterial, 50);
			assets::AssetDefinition shelf;
			shelf.defName = kToolShelf;
			shelf.capabilities.storage = assets::StorageCapability{.acceptedCategories = {assets::ItemCategory::Tool}};
			registry.registerTestDefinition(std::move(shelf));

			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			StorageContents contents;
			const auto		reread = [&](const char* defName = kStorageContainer) { return contents.refresh(world, registry, container, defName); };
			// "Tools: Axe 2 of Wood (Ana)", a row a string.
			const auto listed = [&contents] {
				std::vector<std::string> rows;
				for (const ContentsCategory& category : contents.categories()) {
					for (const ContentsRow& row : category.rows) {
						rows.push_back(
							std::string(assets::itemCategoryLabel(category.category)) + ": " + row.label + " " + std::to_string(row.count) +
							(row.material.empty() ? "" : " of " + row.material) + (row.owner.empty() ? "" : " (" + row.owner + ")")
						);
					}
				}
				return rows;
			};
			const auto headings = [&contents] {
				std::vector<std::string> shown;
				for (const ContentsColumn& column : contents.columns()) {
					shown.emplace_back(column.heading);
				}
				return shown;
			};
			using Words = std::vector<std::string>;

			ASSERT_EQ(addItem(stored, kStone, 56), 56U);
			ASSERT_EQ(addItem(world, stored, kAxe, 4), 4U);
			ASSERT_TRUE(stored.addItem(ecs::makeGoods(world, kAxe, 1, kWood)).empty());
			EXPECT_TRUE(reread());
			EXPECT_EQ(listed(), (Words{std::string("Raw Materials: ") + kStone + " 60", "Tools: Axe 4", "Tools: Axe 1 of Wood"}));
			EXPECT_EQ(headings(), Words{"Material"}) << "no Owner while nothing is anybody's";
			EXPECT_FALSE(reread()) << "nothing has changed";

			// A press on a tool's row opens the first of its stack, and the next once that one has gone.
			EXPECT_EQ(contents.categories().front().rows.front().opens, ecs::kInvalidEntity) << "goods open nothing";
			const auto opened = [&contents] { return contents.categories().back().rows.front().opens; };
			const auto firstAxe = [&] { return std::ranges::find(stored.items, std::string(kAxe), &ecs::ItemStack::defName); };
			const ecs::EntityID first = firstAxe()->uniqueItem;
			EXPECT_EQ(opened(), first);
			ecs::spend(world, stored.takeFromSlot(static_cast<std::size_t>(firstAxe() - stored.items.begin()), 1));
			EXPECT_TRUE(reread());
			EXPECT_NE(opened(), first);
			EXPECT_EQ(opened(), firstAxe()->uniqueItem);
			ASSERT_EQ(addItem(world, stored, kAxe, 1), 1U);
			(void)reread();

			std::vector<ecs::EntityID> axes;
			for (const ecs::ItemStack& stack : stored.items) {
				if (stack.defName == kAxe && materialOf(world, stack.uniqueItem).empty()) {
					axes.push_back(stack.uniqueItem);
				}
			}
			ASSERT_EQ(axes.size(), 4U);
			for (std::size_t each = 0; each < 2; ++each) {
				const ecs::EntityID ana = world.createEntity();
				world.addComponent<ecs::Colonist>(ana, ecs::Colonist{"Ana"});
				ecs::setOwner(world, axes[each], ana);
			}
			EXPECT_TRUE(reread());
			EXPECT_EQ(
				listed(),
				(Words{std::string("Raw Materials: ") + kStone + " 60", "Tools: Axe 2", "Tools: Axe 1 (Ana)", "Tools: Axe 1 (Ana)", "Tools: Axe 1 of Wood"})
			);
			EXPECT_EQ(headings(), (Words{"Material", "Owner"}));

			StorageContents onShelf;
			EXPECT_TRUE(onShelf.refresh(world, registry, container, kToolShelf));
			ASSERT_EQ(onShelf.categories().size(), 2U);
			EXPECT_EQ(onShelf.categories().front().category, assets::ItemCategory::Tool);
			EXPECT_EQ(onShelf.categories().back().category, assets::ItemCategory::RawMaterial) << "what it doesn't hold comes last";
			stored.items.clear();
			EXPECT_TRUE(reread());
			EXPECT_TRUE(contents.categories().empty());
			EXPECT_TRUE(contents.columns().empty());
		}

		TEST_F(StorageConfigDialogModelTest, AnOwnedContainerIsNamedForItsOwner) {
			EXPECT_EQ(model.containerName(), kStorageContainer);
			const ecs::EntityID bo = world.createEntity();
			world.addComponent<ecs::Colonist>(bo, ecs::Colonist{"Bo"});
			ecs::setOwner(world, container, bo);
			(void)refresh();
			EXPECT_EQ(model.containerName(), std::string(kStorageContainer) + " (Bo's)");
			ecs::setOwner(world, container, ecs::kInvalidEntity);
			(void)refresh();
			EXPECT_EQ(model.containerName(), kStorageContainer);
		}

		// Only its owner stocks an owned container, so an unmet minimum there says and toasts nothing.
		TEST_F(StorageConfigDialogModelTest, AnOwnedContainerHasNoSourceLineUntilItIsSharedAgain) {
			selectWood(/*treeKnown=*/false);
			const ecs::EntityID bo = world.createEntity();
			world.addComponent<ecs::Colonist>(bo, ecs::Colonist{"Bo"});
			ecs::setOwner(world, container, bo);
			model.setMinAmount(10);
			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			ASSERT_NE(ownRule(), nullptr);
			EXPECT_EQ(sourceLine(), "");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());

			ecs::setOwner(world, container, ecs::kInvalidEntity);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Rules);
			EXPECT_EQ(sourceLine(), "No known source [X]");
			EXPECT_EQ(model.newlyUnobtainableItems().size(), 1U);
		}

		// Every axe the colony knows of is Ana's: the source line, the toast and a recipe's reason say so.
		TEST_F(StorageConfigDialogModelTest, AToolThatIsAllSomebodysSaysWhose) {
			selectWood(/*treeKnown=*/true);
			model.setMinAmount(10);
			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			EXPECT_EQ(sourceLine(), "Needs a tool [no Axe]");

			const ecs::EntityID ana = world.createEntity();
			world.addComponent<ecs::Colonist>(ana, ecs::Colonist{"Ana"});
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			ASSERT_EQ(addItem(world, stored, kAxe, 1), 1U);
			ecs::setOwner(world, stored.items.back().uniqueItem, ana);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Rules);
			EXPECT_EQ(sourceLine(), "The only Axe is Ana's");
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U) << "another reason, another toast";
			EXPECT_EQ(missingToolText(model.newlyUnobtainableItems().front()), "Wood: the only Axe is Ana's");

			const auto&			registry = assets::AssetRegistry::Get();
			ObtainableMaterials materials = collectObtainableMaterials(world, ecs::kInvalidEntity);
			assets::RecipeDef	recipe;
			recipe.inputs = {{.defName = kWood, .count = 1, .group = {}, .items = {registry.getDefNameId(kWood)}}};
			std::vector<UnobtainableItem> missing = unobtainableInputs(materials, recipe, 0);
			EXPECT_EQ(blockedReason(missing), "the only Axe is Ana's");
			missing.push_back(missing.front());
			missing.push_back({.label = kStone, .missingTool = "Pickaxe", .tooFewOfOne = {}});
			EXPECT_EQ(blockedReason(missing), "the only Axe is Ana's, needs a tool") << "both waits, each once";

			ASSERT_EQ(addItem(world, stored, kAxe, 1), 1U);
			ecs::setOwner(world, stored.items.back().uniqueItem, ana);
			(void)refresh();
			EXPECT_EQ(sourceLine(), "Every Axe is Ana's");
			const ecs::EntityID bo = world.createEntity();
			world.addComponent<ecs::Colonist>(bo, ecs::Colonist{"Bo"});
			ecs::setOwner(world, stored.items.back().uniqueItem, bo);
			(void)refresh();
			EXPECT_EQ(sourceLine(), "Every Axe is somebody's");

			// A shared one, and no one owns every axe.
			ASSERT_EQ(addItem(world, stored, kAxe, 1), 1U);
			EXPECT_EQ(toolOwnedText(world, registry, "Axe"), "");
		}

		// Ana's axe can be brought while it lies about, or in another shared container that gives it up. On her, or in one of her
		// own, it is no source: the rule says whose it is, and nobody is told no colonist has seen one.
		TEST_F(StorageConfigDialogModelTest, AMinimumOnlySomebodysToolCouldMeetSaysWhoseItIs) {
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition axe;
			axe.defName = kAxe;
			axe.label = "Axe";
			axe.category = assets::ItemCategory::Tool;
			axe.toolType = "Axe";
			axe.capabilities.carryable = assets::CarryableCapability{1};
			axe.itemProperties = assets::ItemProperties{};
			axe.itemProperties->stackSize = 1;
			registry.registerTestDefinition(std::move(axe));
			const auto named = [this](const char* name) {
				const ecs::EntityID entity = world.createEntity();
				world.addComponent<ecs::Colonist>(entity, ecs::Colonist{name});
				world.addComponent<ecs::Inventory>(entity, ecs::Inventory::createForColonist());
				ecs::joinColony(world, entity);
				return entity;
			};
			auto&				piles = world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions(), 7U).loosePiles();
			const ecs::EntityID ana = named("Ana");
			const ecs::EntityID bo = named("Bo");
			(void)refresh();
			model.selectItem(kAxe);
			model.setMinAmount(1);
			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			EXPECT_EQ(sourceLine(), "No known source [X]");
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U);

			// Lying where nobody has looked, it is as unknown as before.
			const auto			layAxe = [&](glm::vec2 at, ecs::EntityID owner) {
				 const ecs::EntityID pile = world.createEntity();
				 ecs::setPosition(world, pile, ecs::test::pointFromLanding(at));
				 world.addComponent<ecs::Appearance>(pile, ecs::Appearance{kAxe});
				 ecs::layOnPile(world.addComponent<ecs::ResourceStack>(pile), ecs::makeGoods(world, kAxe, 1));
				 ecs::setOwner(world, pile, owner);
				 piles.add(pile, registry.getDefNameId(kAxe), ecs::test::pointFromLanding(at));
			};
			layAxe({5.0F, 5.0F}, ana);
			(void)refresh();
			EXPECT_EQ(sourceLine(), "No known source [X]");
			remember(kAxe);
			EXPECT_EQ(refresh(), StorageConfigDialogModel::UpdateType::Rules) << "an open dialog follows it";
			EXPECT_EQ(sourceLine(), "Source known [OK]");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());

			const auto moveTo = [&](ecs::EntityID holder) {
				ecs::EntityID item = ecs::kInvalidEntity;
				ecs::forEachPlacedStack(world, [&](const ecs::PlacedStack& stack) { item = stack.defName == kAxe ? stack.uniqueItem : item; });
				const std::optional<ecs::ItemWhere> from = ecs::findItem(world, item);
				ASSERT_TRUE(from.has_value());
				ecs::Goods axes;
				if (from->place == ecs::ItemPlace::Pile) {
					axes = ecs::liftFromPile(*world.getComponent<ecs::ResourceStack>(from->holder), kAxe, 1);
					piles.remove(from->holder);
					world.destroyEntity(from->holder);
					world.getComponent<ecs::Memory>(colonist)->forgetWorldEntity(ecs::test::pointFromLanding({5.0F, 5.0F}), registry.getDefNameId(kAxe));
				} else {
					axes = ecs::takeItem(*world.getComponent<ecs::Inventory>(from->holder), item);
				}
				EXPECT_EQ(axes.quantity(), 1U);
				EXPECT_TRUE(world.getComponent<ecs::Inventory>(holder)->addItem(std::move(axes)).empty());
				ecs::storageChanged(world);
				(void)refresh();
			};
			const ecs::EntityID other = storageContainerAt({10.0F, 0.0F});
			moveTo(other);
			EXPECT_EQ(sourceLine(), "Source known [OK]") << "it doesn't belong there";
			world.getComponent<ecs::StorageConfiguration>(other)->setRule({.defName = kAxe, .category = assets::ItemCategory::Tool, .minAmount = 1});
			ecs::storageChanged(world);
			(void)refresh();
			EXPECT_EQ(sourceLine(), "The only Axe is Ana's") << "the other's minimum keeps it";
			ecs::setOwner(world, other, ana);
			ecs::storageChanged(world);
			(void)refresh();
			EXPECT_EQ(sourceLine(), "The only Axe is Ana's");
			moveTo(ana);
			EXPECT_EQ(sourceLine(), "The only Axe is Ana's");

			// Another of hers in the storage container itself, which counts toward a minimum that wants two, then one on Bo.
			ecs::Goods second = ecs::makeGoods(world, kAxe, 1);
			ecs::setOwner(world, second.uniqueItems().front(), ana);
			ASSERT_TRUE(world.getComponent<ecs::Inventory>(container)->addItem(std::move(second)).empty());
			model.setMinAmount(2);
			ASSERT_TRUE(model.addRule(world));
			(void)refresh();
			EXPECT_EQ(sourceLine(), "Every Axe is Ana's");
			ecs::Goods third = ecs::makeGoods(world, kAxe, 1);
			ecs::setOwner(world, third.uniqueItems().front(), bo);
			ASSERT_TRUE(world.getComponent<ecs::Inventory>(bo)->addItem(std::move(third)).empty());
			(void)refresh();
			EXPECT_EQ(sourceLine(), "Every Axe is somebody's");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());

			// A shared one that no hauler may take, on Bo's belt, and it is no longer true of every one.
			ecs::Goods fourth = ecs::makeGoods(world, kAxe, 1);
			ASSERT_TRUE(world.getComponent<ecs::Inventory>(bo)->stowToBelt(std::move(fourth)).empty());
			EXPECT_TRUE(ecs::ownersOfEveryKnown(world, registry, registry.getDefNameId(kAxe)).empty());
		}

		/// StorageConfigDialogModelTest with the shipped Shirt, loaded before SetUp remembers any id: a folder load gives every
		/// definition a new one.
		class StorageConfigDialogShirtTest : public StorageConfigDialogModelTest {
		  protected:
			void SetUp() override {
				auto& registry = assets::AssetRegistry::Get();
				registry.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / "garments" / "Shirt").string(), assets::AssetChecks::Authoring);
				ASSERT_NE(registry.getDefinition("Shirt"), nullptr);
				StorageConfigDialogModelTest::SetUp();
			}
		};

		// The only shirt anybody knows of is the one on Ana's back.
		TEST_F(StorageConfigDialogShirtTest, AGarmentSomebodyWearsIsKnownAndTheirs) {
			auto&				registry = assets::AssetRegistry::Get();
			const ecs::EntityID ana = world.createEntity();
			world.addComponent<ecs::Colonist>(ana, ecs::Colonist{"Ana"});
			world.addComponent<ecs::Inventory>(ana, ecs::Inventory::createForColonist());
			ecs::joinColony(world, ana);
			const uint32_t shirt = registry.getDefNameId("Shirt");
			EXPECT_TRUE(ecs::ownersOfEveryKnown(world, registry, shirt).empty());
			ASSERT_TRUE(ecs::putOn(world, ana, ecs::makeGoods(world, "Shirt", 1)).empty());
			EXPECT_EQ(ecs::ownersOfEveryKnown(world, registry, shirt), std::vector<ecs::EntityID>{ana});
		}

		// The Storage panel and the crafting panel leave Ana's axe out too: in a storage container, and staged at a station.
		TEST_F(StorageConfigDialogModelTest, TheStorageAndCraftingPanelsLeaveOutWhatSomebodyOwns) {
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition axe;
			axe.defName = kAxe;
			axe.label = "Axe";
			axe.category = assets::ItemCategory::Tool;
			axe.toolType = "Axe";
			axe.capabilities.carryable = assets::CarryableCapability{1};
			axe.itemProperties = assets::ItemProperties{};
			axe.itemProperties->stackSize = 1;
			registry.registerTestDefinition(std::move(axe));
			const ecs::EntityID ana = world.createEntity();
			world.addComponent<ecs::Colonist>(ana, ecs::Colonist{"Ana"});
			const ecs::EntityID station = world.createEntity();
			world.addComponent<ecs::Inventory>(station, ecs::Inventory::createForStorage());
			for (const ecs::EntityID holder : {container, station}) {
				ASSERT_EQ(addItem(world, *world.getComponent<ecs::Inventory>(holder), kAxe, 1), 1U);
			}
			const auto listed = [&] {
				return std::ranges::any_of(adapters::getStorageResources(world, registry).rows, [](const adapters::ResourceRowData& row) { return row.key == kAxe; });
			};
			EXPECT_TRUE(listed());
			const ecs::EntityID stored = world.getComponent<ecs::Inventory>(container)->items.back().uniqueItem;
			ecs::setOwner(world, stored, ana);
			EXPECT_FALSE(listed());
			EXPECT_TRUE(isMaterialObtainable(collectObtainableMaterials(world, station), kAxe, 1)) << "the shared one waiting at the station";
			ecs::setOwner(world, world.getComponent<ecs::Inventory>(station)->items.back().uniqueItem, ana);
			EXPECT_FALSE(isMaterialObtainable(collectObtainableMaterials(world, station), kAxe, 1));
			ecs::setOwner(world, stored, ecs::kInvalidEntity);
			EXPECT_TRUE(isMaterialObtainable(collectObtainableMaterials(world, station), kAxe, 1)) << "the shared one in storage";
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
