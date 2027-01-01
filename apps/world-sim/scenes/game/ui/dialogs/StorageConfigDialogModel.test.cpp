// The storage container dialog's Configuration rows and Contents, and that its edits reach the storage container list
// colonists' chains read.

#include "StorageConfigDialogModel.h"
#include "storage/StorageContents.h"

#include "scenes/game/ui/adapters/ItemLabel.h"
#include "scenes/game/ui/adapters/ResourcesAdapter.h"
#include "scenes/game/ui/adapters/StorageAdapter.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/GoalTaskRegistry.h>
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
#include <ecs/components/Task.h>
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
#include <string>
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

				world.registerSystem<ecs::AIDecisionSystem>(registry, assets::RecipeRegistry::Get());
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
				ASSERT_TRUE(refresh());
			}

			void TearDown() override {
				ecs::GoalTaskRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
			}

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

			/// Wood, a tree that yields it to an axe, and the axe; the dialog settled with the tree remembered or not.
			void addWood(bool treeKnown) {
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
				model.setContainer(container, kStorageContainer); // test definitions are listed as it opens
				if (treeKnown) {
					remember(kTree);
				}
				(void)refresh();
				ASSERT_FALSE(refresh()) << "nothing has changed";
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

			bool refresh() { return model.refresh(world, assets::AssetRegistry::Get(), nowMs); }

			[[nodiscard]] static ConfigurationKey key(const std::string& defName) {
				return {.category = defName == kAxe ? assets::ItemCategory::Tool : assets::ItemCategory::RawMaterial, .defName = defName};
			}
			static inline const ConfigurationKey kRawMaterials{.category = assets::ItemCategory::RawMaterial};

			/// As of the last refresh.
			[[nodiscard]] ConfigurationRow row(const ConfigurationKey& of) const {
				const auto found = std::ranges::find(model.rows(), of, &ConfigurationRow::key);
				if (found == model.rows().end()) {
					ADD_FAILURE() << "no row for " << of.defName;
					return {};
				}
				return *found;
			}
			[[nodiscard]] ConfigurationRow row(const char* defName) const { return row(key(defName)); }
			[[nodiscard]] std::string	   problem(const char* defName) const { return problemText(row(defName).source); }

			[[nodiscard]] ecs::StorageConfiguration& config() { return *world.getComponent<ecs::StorageConfiguration>(container); }

			ecs::World				 world;
			ecs::EntityID			 container = ecs::kInvalidEntity;
			ecs::EntityID			 colonist = ecs::kInvalidEntity;
			StorageConfigDialogModel model;
			double					 nowMs = 0.0;
		};

		TEST_F(StorageConfigDialogModelTest, EveryEditReachesTheStorageContainerList) {
			ASSERT_EQ(listedPriority(), ecs::StoragePriority::Medium);
			model.setPriority(world, key(kStone), ecs::StoragePriority::High);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::High) << "the item's own";
			model.setPriority(world, key(kStone), ecs::StoragePriority::Medium);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Medium) << "its category's again";
			model.setPriority(world, kRawMaterials, ecs::StoragePriority::Critical);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Critical) << "with its category's";
			model.take(world, key(kStone), false);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Low) << "unticked";
			model.take(world, kRawMaterials, true);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Critical) << "ticked with its category, which kept its priority";
			model.takeEverything(world, false);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Low);
			model.takeEverything(world, true);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Critical);
		}

		// An item follows its category's priority until it has its own, and again once it is set back to the same.
		TEST_F(StorageConfigDialogModelTest, AnItemFollowsItsCategorysPriorityUntilItHasItsOwn) {
			using enum ecs::StoragePriority;
			addWood(/*treeKnown=*/false);
			const auto priorities = [this] {
				(void)refresh();
				return std::vector{row(kRawMaterials).priority, row(kStone).priority, row(kWood).priority};
			};
			using Levels = std::vector<ecs::StoragePriority>;
			model.setPriority(world, key(kWood), High);
			EXPECT_EQ(priorities(), (Levels{Medium, Medium, High})) << "no other item's changes";
			model.setPriority(world, kRawMaterials, Low);
			EXPECT_EQ(priorities(), (Levels{Low, Low, High})) << "Wood keeps its own";
			model.setPriority(world, key(kWood), Low);
			model.setPriority(world, kRawMaterials, Critical);
			EXPECT_EQ(priorities(), (Levels{Critical, Critical, Critical})) << "Wood follows again";
			EXPECT_EQ(config().getRuleCount(), 1U) << "with no rule of its own";
			model.setMinimum(world, key(kWood), 5);
			model.setPriority(world, kRawMaterials, Medium);
			EXPECT_EQ(priorities(), (Levels{Medium, Medium, Medium})) << "an item with a number and its category's priority too";
			EXPECT_EQ(row(kWood).minimum, 5U);
		}

		TEST_F(StorageConfigDialogModelTest, ARowsNumbersAreItsOwn) {
			addWood(/*treeKnown=*/false);
			model.setMinimum(world, kRawMaterials, 10);
			model.setMaximum(world, kRawMaterials, 50);
			model.setMinimum(world, key(kWood), 4);
			(void)refresh();
			EXPECT_EQ(row(kRawMaterials).minimum, 10U);
			EXPECT_EQ(row(kRawMaterials).maximum, 50U);
			EXPECT_EQ(row(kWood).minimum, 4U);
			EXPECT_EQ(row(kWood).maximum, 0U) << "no limit: a category's numbers are totals, and no item copies them";
			EXPECT_EQ(row(kStone).minimum, 0U);
			EXPECT_TRUE(refresh() == false);

			model.setMaximum(world, key(kWood), 8);
			model.setPriority(world, key(kWood), ecs::StoragePriority::High);
			(void)refresh();
			EXPECT_EQ(row(kWood).minimum, 4U) << "changing one leaves the others";
			EXPECT_EQ(row(kWood).maximum, 8U);
			model.setPriority(world, key(kWood), ecs::StoragePriority::Medium);
			model.setMinimum(world, key(kWood), 0);
			model.setMaximum(world, key(kWood), 0);
			EXPECT_EQ(config().getRuleCount(), 1U) << "with nothing of its own it has no rule";
		}

		TEST_F(StorageConfigDialogModelTest, TicksTakeAnItemACategoryOrTheWholeTable) {
			addWood(/*treeKnown=*/false);
			const auto ticks = [this] {
				(void)refresh();
				return std::vector{model.takenOfAll(), row(kRawMaterials).taken, row(kStone).taken, row(kWood).taken};
			};
			using enum Taken;
			using Ticks = std::vector<Taken>;
			EXPECT_EQ(ticks(), (Ticks{Some, All, All, All})) << "only raw materials are taken";
			model.takeEverything(world, true);
			EXPECT_EQ(ticks(), (Ticks{All, All, All, All}));
			model.take(world, key(kWood), false);
			EXPECT_EQ(ticks(), (Ticks{Some, Some, All, None}));
			model.setMinimum(world, key(kWood), 7);
			EXPECT_EQ(ticks(), (Ticks{Some, Some, All, None})) << "an unticked row has no numbers to set";
			model.take(world, key(kWood), true);
			EXPECT_EQ(ticks(), (Ticks{All, All, All, All}));
			EXPECT_EQ(row(kWood).minimum, 0U);

			// One by one is the same as all at once.
			model.take(world, key(kWood), false);
			model.take(world, key(kStone), false);
			EXPECT_EQ(ticks(), (Ticks{Some, None, None, None}));
			EXPECT_EQ(config().categoryRule(assets::ItemCategory::RawMaterial), nullptr);
			model.take(world, key(kWood), true);
			EXPECT_EQ(ticks(), (Ticks{Some, Some, None, All}));
			model.take(world, key(kStone), true);
			EXPECT_EQ(ticks(), (Ticks{All, All, All, All}));
			EXPECT_NE(config().categoryRule(assets::ItemCategory::RawMaterial), nullptr);
			model.takeEverything(world, false);
			EXPECT_EQ(ticks(), (Ticks{None, None, None, None}));
		}

		TEST_F(StorageConfigDialogModelTest, ACategoryTickedAgainHasWhatItHad) {
			model.setPriority(world, kRawMaterials, ecs::StoragePriority::High);
			model.setMinimum(world, kRawMaterials, 10);
			model.setMaximum(world, kRawMaterials, 50);
			(void)refresh();
			const ConfigurationRow before = row(kRawMaterials);
			model.take(world, kRawMaterials, false);
			(void)refresh();
			EXPECT_EQ(row(kRawMaterials).taken, Taken::None);
			EXPECT_FALSE(row(kRawMaterials).isShort) << "it takes none";
			model.take(world, kRawMaterials, true);
			(void)refresh();
			EXPECT_EQ(row(kRawMaterials), before);
			EXPECT_EQ(row(kStone).priority, ecs::StoragePriority::High);
		}

		TEST_F(StorageConfigDialogModelTest, AnItemTickedAgainHasWhatItHad) {
			addWood(/*treeKnown=*/false);
			model.setPriority(world, key(kWood), ecs::StoragePriority::High);
			model.setMinimum(world, key(kWood), 50);
			model.setMaximum(world, key(kWood), 60);
			(void)refresh();
			const ConfigurationRow before = row(kWood);
			ASSERT_TRUE(before.isShort);
			const auto expectUnticked = [&] {
				(void)refresh();
				EXPECT_EQ(row(kWood).taken, Taken::None);
				EXPECT_EQ(row(kWood).minimum, 0U);
				EXPECT_FALSE(row(kWood).isShort);
				EXPECT_EQ(problem(kWood), "");
				EXPECT_FALSE(row(kRawMaterials).isShort);
			};
			const auto expectBack = [&](const char* how) {
				SCOPED_TRACE(how);
				(void)refresh();
				EXPECT_EQ(row(kWood), before);
			};
			model.take(world, key(kWood), false);
			expectUnticked();
			model.setPriority(world, kRawMaterials, ecs::StoragePriority::Critical);
			model.take(world, key(kWood), true);
			expectBack("by its own tick");

			// The last one unticked unticks the category.
			model.take(world, key(kStone), false);
			model.take(world, key(kWood), false);
			expectUnticked();
			EXPECT_EQ(config().categoryRule(assets::ItemCategory::RawMaterial), nullptr);
			model.take(world, key(kWood), true);
			expectBack("with its category unticked");
			model.take(world, key(kStone), true);
			expectBack("as the last one ticks the category");
			EXPECT_EQ(row(kStone).priority, ecs::StoragePriority::Critical) << "its category's, with none of its own";

			model.takeEverything(world, false);
			expectUnticked();
			model.takeEverything(world, true);
			expectBack("with the whole table");
		}

		// The crafting dialog's answer for the same colony: a tree is a source of Wood once a colonist who knows it could have an axe.
		TEST_F(StorageConfigDialogModelTest, AWoodMinimumWithNoAxeInTheColonyIsBlockedOnTheTool) {
			addWood(/*treeKnown=*/false);
			model.setMinimum(world, key(kWood), 10);
			(void)refresh();
			EXPECT_EQ(problem(kWood), "No known source");
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U);
			EXPECT_TRUE(model.newlyUnobtainableItems().front().missingTool.empty());

			remember(kTree);
			EXPECT_TRUE(refresh()) << "an open dialog follows it";
			EXPECT_EQ(problem(kWood), "Needs an Axe");
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U) << "another reason, another toast";
			EXPECT_EQ(missingToolText(model.newlyUnobtainableItems().front()), "Wood: Axe");
			EXPECT_FALSE(isMaterialObtainable(collectObtainableMaterials(world, ecs::kInvalidEntity), kWood, 1)) << "crafting says the same";

			EXPECT_FALSE(refresh());
			EXPECT_TRUE(model.newlyUnobtainableItems().empty()) << "one toast for one reason";

			addItem(world, *world.getComponent<ecs::Inventory>(colonist), kAxe, 1);
			EXPECT_TRUE(refresh());
			EXPECT_EQ(problem(kWood), "");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());
			EXPECT_TRUE(isMaterialObtainable(collectObtainableMaterials(world, ecs::kInvalidEntity), kWood, 1)) << "crafting says the same";
		}

		// A category's minimum is short, met, and sourced as a whole, and an item under it is told by its own alone.
		TEST_F(StorageConfigDialogModelTest, ACategoryAndAnItemUnderItAreEachToldByTheirOwnMinimum) {
			addWood(/*treeKnown=*/false);
			const auto categoryProblem = [this] { return problemText(row(kRawMaterials).source); };
			model.setPriority(world, key(kWood), ecs::StoragePriority::High);
			(void)refresh();
			EXPECT_EQ(categoryProblem(), "") << "it has no minimum";

			model.setMinimum(world, kRawMaterials, 10);
			(void)refresh();
			EXPECT_EQ(categoryProblem(), "No known source");
			EXPECT_EQ(problem(kWood), "") << "Wood has no minimum of its own";
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U);
			EXPECT_EQ(model.newlyUnobtainableItems().front().label, "Raw Materials");

			remember(kTree);
			(void)refresh();
			EXPECT_EQ(categoryProblem(), "Needs an Axe");
			EXPECT_EQ(problem(kWood), "");
			ASSERT_EQ(model.newlyUnobtainableItems().size(), 1U);
			EXPECT_EQ(missingToolText(model.newlyUnobtainableItems().front()), "Raw Materials: Axe");

			addItem(*world.getComponent<ecs::Inventory>(container), kStone, 6);
			(void)refresh();
			EXPECT_EQ(categoryProblem(), "") << "ten Stone are its minimum";
			EXPECT_FALSE(row(kRawMaterials).isShort);
			EXPECT_EQ(row(kRawMaterials).current, 10U);
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());
		}

		// An item and its category short together are one shortage to the player, told by the item.
		TEST_F(StorageConfigDialogModelTest, AnItemAndItsCategoryShortTogetherRaiseOneToast) {
			addWood(/*treeKnown=*/false);
			const auto toasts = [&] {
				(void)refresh();
				std::vector<std::string> texts;
				for (const UnobtainableItem& item : model.newlyUnobtainableItems()) {
					texts.push_back(item.missingTool.empty() ? item.label : missingToolText(item));
				}
				return texts;
			};
			using Toasts = std::vector<std::string>;
			model.setMinimum(world, kRawMaterials, 10);
			model.setMinimum(world, key(kWood), 5);
			EXPECT_EQ(toasts(), Toasts{"Wood"});
			EXPECT_EQ(problem(kWood), "No known source");
			EXPECT_EQ(problemText(row(kRawMaterials).source), "No known source");
			remember(kTree);
			EXPECT_EQ(toasts(), Toasts{"Wood: Axe"});
			EXPECT_EQ(toasts(), Toasts{});

			model.setMinimum(world, key(kWood), 0);
			EXPECT_EQ(toasts(), Toasts{"Raw Materials: Axe"}) << "the category is short by itself now";
			EXPECT_EQ(toasts(), Toasts{});
		}

		// Learning of a source that takes another tool may change which one a category names, whichever is learned of first.
		TEST_F(StorageConfigDialogModelTest, ACategoryThatNeedsAToolToastsOnceWhicheverIsNamed) {
			addWood(/*treeKnown=*/false);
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
			model.setContainer(container, kStorageContainer); // test definitions are listed as it opens
			model.setMinimum(world, kRawMaterials, 10);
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

		TEST_F(StorageConfigDialogModelTest, ARuleWithNoMinimumWarnsOfNothing) {
			addWood(/*treeKnown=*/true);
			model.setPriority(world, key(kWood), ecs::StoragePriority::High);
			(void)refresh();
			EXPECT_EQ(problem(kWood), "") << "a known tree and no axe";
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());
		}

		TEST_F(StorageConfigDialogModelTest, AMetMinimumWarnsOfNothingUntilItIsShortAgain) {
			addWood(/*treeKnown=*/true);
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			ASSERT_EQ(addItem(stored, kWood, 3), 3U);
			model.setMinimum(world, key(kWood), 3);
			(void)refresh();
			EXPECT_EQ(problem(kWood), "");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());

			removeItem(stored, kWood, 1);
			(void)refresh();
			EXPECT_EQ(problem(kWood), "Needs an Axe");
			EXPECT_EQ(model.newlyUnobtainableItems().size(), 1U);
		}

		// Short of its minimum a container takes from one of any level.
		TEST_F(StorageConfigDialogModelTest, AHigherContainerIsASourceWhileTheMinimumIsShort) {
			const ecs::EntityID full = storageContainerAt({8.0F, 0.0F});
			world.getComponent<ecs::StorageConfiguration>(full)->rules[0].priority = ecs::StoragePriority::Critical;

			model.setMinimum(world, key(kStone), 10);
			(void)refresh();
			EXPECT_EQ(problem(kStone), "No known source");
			addItem(*world.getComponent<ecs::Inventory>(full), kStone, 50);
			ecs::storageChanged(world);
			(void)refresh();
			EXPECT_TRUE(row(kStone).isShort);
			EXPECT_EQ(problem(kStone), "");
		}

		// Goods somebody remembers and another colonist knows are gone are no source.
		TEST_F(StorageConfigDialogModelTest, GoodsAColonistKnowsAreGoneAreNoSource) {
			model.setMinimum(world, key(kStone), 10);
			remember(kStone);
			world.getComponent<ecs::Inventory>(container)->items.clear();
			(void)refresh();
			EXPECT_TRUE(row(kStone).isShort);
			EXPECT_EQ(problem(kStone), "");
			EXPECT_TRUE(isMaterialObtainable(collectObtainableMaterials(world, ecs::kInvalidEntity), kStone, 1)) << "crafting says the same";
			const ecs::EntityID taker = world.createEntity();
			world.addComponent<ecs::Memory>(taker);
			ecs::joinColony(world, taker);
			ecs::forgetGone(
				world, *world.getComponent<ecs::Memory>(taker), ecs::test::pointFromLanding(glm::vec2{5.0F, 5.0F}),
				assets::AssetRegistry::Get().getDefNameId(kStone)
			);
			(void)refresh();
			EXPECT_EQ(problem(kStone), "No known source");
			EXPECT_FALSE(isMaterialObtainable(collectObtainableMaterials(world, ecs::kInvalidEntity), kStone, 1)) << "crafting says the same";
		}

		// Nobody cuts or hauls for a container that takes no more, so with no axe about it neither asks for one nor warns.
		TEST_F(StorageConfigDialogModelTest, AFullContainerSaysNoRoomAndWarnsOfNothing) {
			addWood(/*treeKnown=*/true);
			model.setMinimum(world, key(kWood), 10);
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			const uint32_t	slots = stored.maxCapacity;
			stored.maxCapacity = 1; // the stones' own slot
			(void)refresh();
			EXPECT_EQ(problem(kWood), "No room for more");
			EXPECT_TRUE(row(kWood).isShort);
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());
			model.setMinimum(world, key(kWood), 0);
			ASSERT_EQ(addItem(stored, kStone, 46), 46U);
			model.setMinimum(world, kRawMaterials, 60);
			(void)refresh();
			EXPECT_EQ(problem(kWood), "") << "short of nothing itself";
			EXPECT_EQ(problemText(row(kRawMaterials).source), "No room for more");
			model.setMinimum(world, kRawMaterials, 0);
			model.setMinimum(world, key(kWood), 10);

			stored.maxCapacity = slots;
			(void)refresh();
			EXPECT_EQ(problem(kWood), "Needs an Axe") << "short of the minimum with room for more";
			EXPECT_EQ(model.newlyUnobtainableItems().size(), 1U);
		}

		TEST_F(StorageConfigDialogModelTest, ACratedContainerWarnsOfNothing) {
			addWood(/*treeKnown=*/true);
			model.setMinimum(world, key(kWood), 10);
			world.addComponent<ecs::Packaged>(container, ecs::Packaged{});
			(void)refresh();
			EXPECT_EQ(problem(kWood), "");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());
		}

		TEST_F(StorageConfigDialogModelTest, AMinimumAboveTheMaximumCountsAsTheMaximum) {
			addWood(/*treeKnown=*/true);
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			ASSERT_EQ(addItem(stored, kWood, 2), 2U);
			model.setMinimum(world, key(kWood), 10);
			model.setMaximum(world, key(kWood), 3);
			(void)refresh();
			EXPECT_EQ(row(kWood).minimum, 3U);
			EXPECT_EQ(problem(kWood), "Needs an Axe") << "one short of the maximum";

			ASSERT_EQ(addItem(stored, kWood, 1), 1U);
			(void)refresh();
			EXPECT_EQ(problem(kWood), "") << "at the maximum, though the minimum typed is higher";
			EXPECT_FALSE(row(kWood).isShort);
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());
		}

		TEST_F(StorageConfigDialogModelTest, ARowCountsEveryStackAndACategoryEverythingUnderIt) {
			addWood(/*treeKnown=*/false);
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			ASSERT_EQ(addItem(stored, kStone, 56), 56U);
			ASSERT_EQ(stored.items.size(), 2U) << "a stack of 50 and one of 10";
			ASSERT_EQ(addItem(stored, kWood, 3), 3U);
			EXPECT_TRUE(refresh());
			EXPECT_EQ(row(kStone).current, 60U);
			EXPECT_EQ(row(kRawMaterials).current, 63U);
		}

		// The tab and the panel over it say the same of what is short and what is on its way, in every frame.
		TEST_F(StorageConfigDialogModelTest, TheRowsAgreeWithThePanel) {
			addWood(/*treeKnown=*/false);
			const auto&					  registry = assets::AssetRegistry::Get();
			adapters::StorageSummaryModel panel;
			// The rows short of a minimum, as the panel's Calling for has them.
			const auto agree = [&](const char* when) {
				SCOPED_TRACE(when);
				(void)refresh();
				const std::vector<StorageSlot::Wanted> wanted = panel.refresh(world, registry, container, nowMs).callingFor;
				std::size_t							   isShort = 0;
				for (const ConfigurationRow& each : model.rows()) {
					isShort += each.isShort ? 1U : 0U;
				}
				EXPECT_EQ(isShort, wanted.size());
				for (const StorageSlot::Wanted& item : wanted) {
					const ConfigurationRow shown = row(item.defName.empty() ? ConfigurationKey{.category = item.category} : key(item.defName));
					EXPECT_TRUE(shown.isShort) << item.label;
					EXPECT_EQ(shown.current, item.held) << item.label;
					EXPECT_EQ(shown.minimum, item.minimum) << item.label;
					EXPECT_EQ(shown.onTheWay, item.onTheWay) << item.label;
				}
				return wanted.size();
			};
			EXPECT_EQ(agree("no minimum"), 0U);
			model.setMinimum(world, key(kWood), 10);
			model.setMinimum(world, kRawMaterials, 20);
			EXPECT_EQ(agree("both short"), 2U);

			ecs::GoalTask goal;
			goal.type = ecs::GoalType::Haul;
			goal.owner = ecs::GoalOwner::StorageGoalSystem;
			goal.destinationEntity = container;
			goal.destinationPosition = ecs::test::pointFromLanding({0.0F, 0.0F});
			const std::uint64_t root = ecs::GoalTaskRegistry::Get().createGoal(std::move(goal));
			ecs::Task			carrying;
			ASSERT_TRUE(carrying.claims.push(ecs::Claim::inFlight(root, registry.getDefNameId(kWood), 4)));
			ASSERT_TRUE(carrying.claims.push(ecs::Claim::inFlight(root, registry.getDefNameId(kStone), 2)));
			world.addComponent<ecs::Task>(colonist, std::move(carrying));
			for (int frame = 0; frame < 20; ++frame) {
				nowMs += 16.0;
				EXPECT_EQ(agree("things on their way"), 2U);
			}
			EXPECT_EQ(row(kWood).onTheWay, 4U);
			EXPECT_EQ(row(kStone).onTheWay, 2U) << "short of nothing itself";
			EXPECT_EQ(row(kRawMaterials).onTheWay, 6U);

			world.getComponent<ecs::Task>(colonist)->claims.clear();
			ASSERT_EQ(addItem(*world.getComponent<ecs::Inventory>(container), kWood, 4), 4U);
			EXPECT_EQ(agree("delivered"), 2U);
			EXPECT_EQ(row(kWood).current, 4U);
			EXPECT_EQ(row(kWood).onTheWay, 0U);
			model.setMaximum(world, kRawMaterials, 8);
			EXPECT_EQ(agree("the category at its maximum"), 0U);
			model.setMaximum(world, kRawMaterials, 0);

			model.setMinimum(world, key(kWood), 0);
			model.setMinimum(world, kRawMaterials, 0);
			ASSERT_TRUE(world.getComponent<ecs::Task>(colonist)->claims.push(ecs::Claim::inFlight(root, registry.getDefNameId(kWood), 20)));
			nowMs += 200.0;
			EXPECT_EQ(agree("no minimum, and wood on its way"), 0U) << "the panel calls for nothing";
			EXPECT_EQ(row(kWood).onTheWay, 20U) << "the tab shows what comes all the same";
			EXPECT_EQ(row(kRawMaterials).onTheWay, 20U);

			const ecs::EntityID bo = world.createEntity();
			world.addComponent<ecs::Colonist>(bo, ecs::Colonist{"Bo"});
			ecs::setOwner(world, container, bo);
			EXPECT_EQ(agree("somebody's"), 0U);
			EXPECT_EQ(row(kWood).onTheWay, 0U) << "nothing shared is brought to it";
		}

		TEST_F(StorageConfigDialogModelTest, ARowCountsWhatSomebodyOwns) {
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition axe;
			axe.defName = kAxe;
			axe.label = kAxe;
			axe.category = assets::ItemCategory::Tool;
			axe.capabilities.carryable = assets::CarryableCapability{1};
			axe.itemProperties = assets::ItemProperties{};
			axe.itemProperties->stackSize = 1;
			registry.registerTestDefinition(std::move(axe));
			model.setContainer(container, kStorageContainer); // test definitions are listed as it opens
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			ASSERT_EQ(addItem(world, stored, kAxe, 2), 2U);
			const ecs::EntityID ana = world.createEntity();
			world.addComponent<ecs::Colonist>(ana, ecs::Colonist{"Ana"});
			ecs::setOwner(world, stored.items.back().uniqueItem, ana);
			(void)refresh();
			EXPECT_EQ(row(kAxe).current, 2U);
			EXPECT_EQ(row(kAxe).taken, Taken::None) << "counted though it is not taken";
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
			model.setContainer(container, kStorageContainer); // test definitions are listed as it opens
			(void)refresh();
			ASSERT_EQ(contents.categories().size(), 2U);
			EXPECT_EQ(contents.categories().front().count(), 60U);
			EXPECT_EQ(contents.categories().back().count(), 5U) << "both rows of axes";
			for (const ContentsCategory& category : contents.categories()) {
				EXPECT_EQ(category.count(), row(ConfigurationKey{.category = category.category}).current) << "as Configuration has it";
			}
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
		TEST_F(StorageConfigDialogModelTest, AnOwnedContainerIsShortOfNothingUntilItIsSharedAgain) {
			addWood(/*treeKnown=*/false);
			const ecs::EntityID bo = world.createEntity();
			world.addComponent<ecs::Colonist>(bo, ecs::Colonist{"Bo"});
			ecs::setOwner(world, container, bo);
			model.setMinimum(world, key(kWood), 10);
			(void)refresh();
			EXPECT_TRUE(model.isOwned());
			EXPECT_FALSE(row(kWood).isShort);
			EXPECT_EQ(problem(kWood), "");
			EXPECT_TRUE(model.newlyUnobtainableItems().empty());

			ecs::setOwner(world, container, ecs::kInvalidEntity);
			EXPECT_TRUE(refresh());
			EXPECT_FALSE(model.isOwned());
			EXPECT_TRUE(row(kWood).isShort);
			EXPECT_EQ(problem(kWood), "No known source");
			EXPECT_EQ(model.newlyUnobtainableItems().size(), 1U);
		}

		// Every axe the colony knows of is Ana's: the source line, the toast and a recipe's reason say so.
		TEST_F(StorageConfigDialogModelTest, AToolThatIsAllSomebodysSaysWhose) {
			addWood(/*treeKnown=*/true);
			model.setMinimum(world, key(kWood), 10);
			(void)refresh();
			EXPECT_EQ(problem(kWood), "Needs an Axe");

			const ecs::EntityID ana = world.createEntity();
			world.addComponent<ecs::Colonist>(ana, ecs::Colonist{"Ana"});
			ecs::Inventory& stored = *world.getComponent<ecs::Inventory>(container);
			ASSERT_EQ(addItem(world, stored, kAxe, 1), 1U);
			ecs::setOwner(world, stored.items.back().uniqueItem, ana);
			EXPECT_TRUE(refresh());
			EXPECT_EQ(problem(kWood), "The only Axe is Ana's");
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
			EXPECT_EQ(problem(kWood), "Every Axe is Ana's");
			const ecs::EntityID bo = world.createEntity();
			world.addComponent<ecs::Colonist>(bo, ecs::Colonist{"Bo"});
			ecs::setOwner(world, stored.items.back().uniqueItem, bo);
			(void)refresh();
			EXPECT_EQ(problem(kWood), "Every Axe is somebody's");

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
			model.setContainer(container, kStorageContainer); // test definitions are listed as it opens
			const auto named = [this](const char* name) {
				const ecs::EntityID entity = world.createEntity();
				world.addComponent<ecs::Colonist>(entity, ecs::Colonist{name});
				world.addComponent<ecs::Inventory>(entity, ecs::Inventory::createForColonist());
				ecs::joinColony(world, entity);
				return entity;
			};
			auto&				piles = world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions()).loosePiles();
			const ecs::EntityID ana = named("Ana");
			const ecs::EntityID bo = named("Bo");
			(void)refresh();
			model.take(world, {.category = assets::ItemCategory::Tool}, true);
			model.setMinimum(world, key(kAxe), 1);
			(void)refresh();
			EXPECT_EQ(problem(kAxe), "No known source");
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
			EXPECT_EQ(problem(kAxe), "No known source");
			remember(kAxe);
			EXPECT_TRUE(refresh()) << "an open dialog follows it";
			EXPECT_EQ(problem(kAxe), "");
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
			EXPECT_EQ(problem(kAxe), "") << "it doesn't belong there";
			world.getComponent<ecs::StorageConfiguration>(other)->setRule({.defName = kAxe, .category = assets::ItemCategory::Tool, .minAmount = 1});
			ecs::storageChanged(world);
			(void)refresh();
			EXPECT_EQ(problem(kAxe), "The only Axe is Ana's") << "the other's minimum keeps it";
			ecs::setOwner(world, other, ana);
			ecs::storageChanged(world);
			(void)refresh();
			EXPECT_EQ(problem(kAxe), "The only Axe is Ana's");
			moveTo(ana);
			EXPECT_EQ(problem(kAxe), "The only Axe is Ana's");

			// Another of hers in the storage container itself, which counts toward a minimum that wants two, then one on Bo.
			ecs::Goods second = ecs::makeGoods(world, kAxe, 1);
			ecs::setOwner(world, second.uniqueItems().front(), ana);
			ASSERT_TRUE(world.getComponent<ecs::Inventory>(container)->addItem(std::move(second)).empty());
			model.setMinimum(world, key(kAxe), 2);
			(void)refresh();
			EXPECT_EQ(problem(kAxe), "Every Axe is Ana's");
			ecs::Goods third = ecs::makeGoods(world, kAxe, 1);
			ecs::setOwner(world, third.uniqueItems().front(), bo);
			ASSERT_TRUE(world.getComponent<ecs::Inventory>(bo)->addItem(std::move(third)).empty());
			(void)refresh();
			EXPECT_EQ(problem(kAxe), "Every Axe is somebody's");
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
		TEST_F(StorageConfigDialogModelTest, OffersTheCategoriesTheDefinitionListsAndWasteUnticked) {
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
			ASSERT_TRUE(refresh());
			ASSERT_EQ(model.rows().size(), 3U);
			EXPECT_EQ(model.rows()[0].key, (ConfigurationKey{.category = assets::ItemCategory::Tool}));
			EXPECT_EQ(model.rows()[1].key, key(kAxe));
			EXPECT_EQ(model.rows()[2].key, (ConfigurationKey{.category = assets::ItemCategory::Waste}));
			EXPECT_FALSE(world.getComponent<ecs::StorageConfiguration>(shelf)->acceptsItem("Misc_BioPile", assets::ItemCategory::Waste));

			model.takeEverything(world, false);
			model.takeEverything(world, true);
			const ecs::StorageConfiguration* rules = world.getComponent<ecs::StorageConfiguration>(shelf);
			EXPECT_TRUE(rules->acceptsItem(kAxe, assets::ItemCategory::Tool));
			EXPECT_FALSE(rules->acceptsItem(kStone, assets::ItemCategory::RawMaterial))
				<< "every category the shelf holds, not every category";
		}

	} // namespace
} // namespace world_sim
