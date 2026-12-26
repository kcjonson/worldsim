// The crafting dialog's model and the station panel: what they say of a recipe's time and materials.

#include "CraftingDialogModel.h"

#include "scenes/game/ui/adapters/CraftingAdapter.h"

#include <ecs/EntityPosition.h>
#include <ecs/GoalTaskRegistry.h>
#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/InventoryMass.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Needs.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Task.h>
#include <ecs/components/Transform.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/ChainWiring.test.h>

#include <ecs/ItemCounts.test.h>

#include <gtest/gtest.h>

#include <glm/vec2.hpp>

#include <string>
#include <utility>
#include <variant>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <world/coordinates/WorldPointTestSupport.h>

namespace world_sim {
	namespace {

		constexpr const char* kStation = "Test_CraftStation";
		constexpr const char* kRecipe = "Test_CraftRecipe";
		constexpr const char* kWood = "Test_CraftWood";
		constexpr const char* kTree = "Test_CraftTree";
		constexpr const char* kAxe = "Test_CraftAxe";
		constexpr const char* kAxeToolType = "Axe";
		constexpr const char* kStorageContainer = "Test_CraftStorageContainer";
		constexpr uint32_t	  kWoodNeeded = 6;
		constexpr glm::vec2	  kTreeAt{5.0F, 5.0F};
		constexpr glm::vec2	  kStorageAt{-4.0F, 2.0F};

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

				assets::AssetDefinition containerDef;
				containerDef.defName = kStorageContainer;
				containerDef.label = kStorageContainer;
				containerDef.capabilities.storage = assets::StorageCapability{};
				registry.registerTestDefinition(std::move(containerDef));

				station = world.createEntity();
				colonist = addHuman();
				ecs::joinColony(world, colonist);
			}

			void TearDown() override {
				ecs::GoalTaskRegistry::Get().clear();
				assets::RecipeRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
			}

			/// A human with a memory and a pack, not yet of the colony.
			[[nodiscard]] ecs::EntityID addHuman() {
				const ecs::EntityID human = world.createEntity();
				world.addComponent<ecs::Memory>(human);
				world.addComponent<ecs::Inventory>(human, ecs::Inventory::createForColonist());
				world.addComponent<ecs::Task>(human);
				return human;
			}

			/// A recipe of `workAmount` at the station that takes kWoodNeeded Wood, queued there once.
			void queueWoodRecipe(float workAmount) {
				assets::RecipeDef recipe;
				recipe.defName = kRecipe;
				recipe.label = kRecipe;
				recipe.stationDefName = kStation;
				recipe.inputs.push_back({kWood, kWoodNeeded});
				recipe.workAmount = workAmount;
				assets::RecipeRegistry::Get().registerTestRecipe(recipe);
				ecs::WorkQueue queue;
				queue.addJob(kRecipe, 1);
				world.addComponent<ecs::WorkQueue>(station, std::move(queue));
			}

			[[nodiscard]] CraftingDialogModel::UpdateType refresh() { return model.refresh(world, assets::RecipeRegistry::Get()); }

			/// The dialog's details of the queued recipe, as a dialog just opened reads them.
			[[nodiscard]] const SelectedRecipeDetails& details() {
				model.setStation(station, kStation);
				EXPECT_EQ(refresh(), CraftingDialogModel::UpdateType::Full);
				return model.selectedDetails();
			}

			void remember(ecs::EntityID who, const char* defName, glm::vec2 position) {
				const auto&	   registry = assets::AssetRegistry::Get();
				const uint32_t id = registry.getDefNameId(defName);
				world.getComponent<ecs::Memory>(who)->rememberWorldEntity(ecs::test::pointFromLanding(position), id, registry.getCapabilityMask(id));
			}

			/// A storage container holding `quantity` of `defName`, which nobody has seen yet.
			ecs::EntityID storeUnseen(const char* defName, uint32_t quantity) {
				const ecs::EntityID container = world.createEntity();
				ecs::setPosition(world, container, ecs::test::pointFromLanding(kStorageAt));
				world.addComponent<ecs::Appearance>(container, ecs::Appearance{kStorageContainer});
				ecs::Inventory stored = ecs::Inventory::createForStorage();
				addItem(world, stored, defName, quantity);
				world.addComponent<ecs::Inventory>(container, std::move(stored));
				world.addComponent<ecs::StorageConfiguration>(container);
				return container;
			}

			/// One the colonist has seen.
			ecs::EntityID store(const char* defName, uint32_t quantity) {
				remember(colonist, kStorageContainer, kStorageAt);
				return storeUnseen(defName, quantity);
			}

			/// `who`'s task claims `quantity` of the `defName` he holds for `crafter`'s craft, and nothing else.
			void claimToward(ecs::EntityID who, ecs::EntityID crafter, const char* defName, uint32_t quantity) {
				auto& goals = ecs::GoalTaskRegistry::Get();
				if (goals.getGoalByDestination(crafter) == nullptr) {
					ecs::GoalTask craft;
					craft.destinationPosition = world::test::origin();
					craft.type = ecs::GoalType::Craft;
					craft.owner = ecs::GoalOwner::CraftingGoalSystem;
					craft.destinationEntity = crafter;
					craft.destinationPosition = ecs::test::fromLanding(0.0F, 0.0F);
					goals.createGoal(std::move(craft));
				}
				const uint32_t item = assets::AssetRegistry::Get().getDefNameId(defName);
				ecs::ClaimList& claims = world.getComponent<ecs::Task>(who)->claims;
				claims.clear();
				ASSERT_TRUE(claims.push(ecs::Claim::inbound(static_cast<uint64_t>(crafter), item, quantity)));
				ASSERT_TRUE(claims.push(ecs::Claim::inFlight(goals.getGoalByDestination(crafter)->id, item, quantity)));
			}

			void giveAxe(ecs::EntityID who) { addItem(world, *world.getComponent<ecs::Inventory>(who), kAxe, 1); }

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

			/// Why the dialog's queue says the current job waits; empty when it does not.
			[[nodiscard]] std::string queueBlocked() const {
				return model.queue().empty() ? std::string{} : model.queue().front().blockedReason;
			}

			/// The craft action the shipped craft's `do` starts on a crafter standing at the station, its store holding the
			/// queued recipe's wood, as it is the update the crafter starts it.
			[[nodiscard]] ecs::Action startedCraft() {
				world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
				world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions(), 7U);
				chains = ecs::testing::WiredChains::of(
					ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
				);
				ecs::testing::wireChains(world, ecs::testing::shippedEntries(), chains);
				ecs::setPosition(world, station, ecs::test::pointFromLanding(glm::vec2{0.0F, 0.0F}));
				ecs::Inventory store = ecs::Inventory::createForStorage();
				addItem(store, kWood, kWoodNeeded);
				world.addComponent<ecs::Inventory>(station, std::move(store));
				const ecs::EntityID crafter = world.createEntity();
				ecs::setPosition(world, crafter, ecs::test::pointFromLanding(glm::vec2{0.0F, 0.0F}));
				world.addComponent<ecs::NeedsComponent>(crafter, ecs::testing::shippedNeeds());
				world.addComponent<ecs::Memory>(crafter);
				world.addComponent<ecs::Inventory>(crafter, ecs::Inventory::createForColonist());
				world.addComponent<ecs::Task>(crafter);
				world.addComponent<ecs::Action>(crafter);
				ecs::ChainTarget at;
				at.identity = ecs::EntityKey{station};
				at.position = ecs::test::kLanding;
				at.goal = ecs::test::kLanding;
				EXPECT_EQ(
					ecs::testing::startChainAt(world, ecs::testing::shippedEntries(), crafter, "craft_at_station", 0, {.destination = at}),
					ecs::ChainRun::Running
				);
				world.update(0.0F);
				return *world.getComponent<ecs::Action>(crafter);
			}

			/// The shipped chains wired into the actions by startedCraft; kept past the world.
			ecs::testing::WiredChains chains;
			ecs::World				  world;
			ecs::EntityID		station = ecs::kInvalidEntity;
			ecs::EntityID		colonist = ecs::kInvalidEntity;
			CraftingDialogModel model;
		};

		TEST_F(CraftingDialogModelTest, WorkTimeIsTheCraftActionsDuration) {
			constexpr float kWorkAmount = 90.0F;
			queueWoodRecipe(kWorkAmount);
			const ecs::Action			 craft = startedCraft();
			const SelectedRecipeDetails& recipe = details();
			EXPECT_FLOAT_EQ(recipe.workSeconds, craft.duration);
			EXPECT_FLOAT_EQ(recipe.workSeconds, 54.0F) << "90 work ticks at 100 a game minute";
			EXPECT_EQ(workTimeText(recipe.workSeconds), "1 min");
		}

		// An action's seconds are game seconds.
		TEST(CraftingWorkTimeText, GameTimeAndNeverUnderAMinuteOfWork) {
			EXPECT_EQ(workTimeText(1.0F), "1 min");
			EXPECT_EQ(workTimeText(54.0F), "1 min");
			EXPECT_EQ(workTimeText(72.0F), "1 min");
			EXPECT_EQ(workTimeText(90.0F), "2 min");
			EXPECT_EQ(workTimeText(108.0F), "2 min");
			EXPECT_EQ(workTimeText(300.0F), "5 min");
			EXPECT_EQ(workTimeText(4500.0F), "1 hour 15 min");
			EXPECT_EQ(workTimeText(172800.0F), "2 days");
			EXPECT_EQ(workTimeText(0.0F), "0 min") << "a recipe with no work";
			EXPECT_EQ(workTimeText(-5.0F), "0 min") << "the loader refuses a negative work amount; the text never shows one";
		}

		TEST_F(CraftingDialogModelTest, WoodFromATreeIsBlockedWhileNoColonistCouldHaveAnAxe) {
			queueWoodRecipe(90.0F);
			remember(colonist, kTree, kTreeAt);

			const SelectedRecipeDetails& recipe = details();
			EXPECT_FALSE(recipe.canCraft);
			ASSERT_EQ(recipe.materials.size(), 1U);
			EXPECT_FALSE(recipe.materials[0].obtainable);
			EXPECT_EQ(recipe.materials[0].missingTool, kAxeToolType);
			EXPECT_EQ(materialLineText(recipe.materials[0]), "6x Wood [no Axe]");
			ASSERT_EQ(model.recipes().size(), 1U);
			EXPECT_FALSE(model.recipes()[0].canCraft);
			EXPECT_EQ(queueBlocked(), "needs a tool");

			EXPECT_EQ(panelBlocked(), "needs a tool");
			EXPECT_EQ(panelList("Needs a tool"), std::vector<std::string>{"Wood: Axe"});
			EXPECT_TRUE(panelList("No known source for").empty());
		}

		TEST_F(CraftingDialogModelTest, AnAxeAColonistHoldsUnblocksTheWood) {
			queueWoodRecipe(90.0F);
			remember(colonist, kTree, kTreeAt);
			giveAxe(colonist);

			const SelectedRecipeDetails& recipe = details();
			EXPECT_TRUE(recipe.canCraft);
			ASSERT_EQ(recipe.materials.size(), 1U);
			EXPECT_TRUE(recipe.materials[0].obtainable);
			EXPECT_TRUE(recipe.materials[0].missingTool.empty());
			EXPECT_EQ(materialLineText(recipe.materials[0]), "6x Wood [OK]");
			EXPECT_TRUE(queueBlocked().empty());
			EXPECT_TRUE(panelBlocked().empty());
		}

		// An axe is its holder's: it cuts the trees he knows, and nobody else's.
		TEST_F(CraftingDialogModelTest, AnAxeAFellowColonistHoldsCutsOnlyTheTreesHeKnows) {
			queueWoodRecipe(90.0F);
			remember(colonist, kTree, kTreeAt);
			const ecs::EntityID holder = addHuman();
			giveAxe(holder);

			EXPECT_FALSE(details().canCraft);
			EXPECT_EQ(materialLineText(details().materials[0]), "6x Wood [no Axe]");
			EXPECT_EQ(panelBlocked(), "needs a tool");

			ecs::joinColony(world, holder);
			EXPECT_FALSE(details().canCraft);
			EXPECT_EQ(panelBlocked(), "needs a tool");

			remember(holder, kTree, kTreeAt);
			EXPECT_TRUE(details().canCraft);
			EXPECT_TRUE(panelBlocked().empty());
		}

		// He would go and get it. An axe only another has seen lying is none of his.
		TEST_F(CraftingDialogModelTest, AnAxeAColonistCouldGetUnblocksTheWood) {
			queueWoodRecipe(90.0F);
			remember(colonist, kTree, kTreeAt);
			const ecs::EntityID other = addHuman();
			ecs::joinColony(world, other);
			remember(other, kAxe, {2.0F, 0.0F});
			EXPECT_EQ(materialLineText(details().materials[0]), "6x Wood [no Axe]");
			EXPECT_EQ(panelBlocked(), "needs a tool");

			remember(colonist, kAxe, {2.0F, 0.0F});
			EXPECT_TRUE(details().canCraft) << "lying where he has seen it";
			EXPECT_TRUE(panelBlocked().empty());

			world.getComponent<ecs::Memory>(colonist)->clear();
			remember(colonist, kTree, kTreeAt);
			ASSERT_FALSE(details().canCraft);
			store(kAxe, 1);
			EXPECT_TRUE(details().canCraft) << "in storage";
			EXPECT_TRUE(panelBlocked().empty());
		}

		// Colony work is offered to colonists only, so what a human outside the colony knows and holds is no source.
		TEST_F(CraftingDialogModelTest, AHumanOutsideTheColonyUnblocksNothing) {
			queueWoodRecipe(90.0F);
			const ecs::EntityID stranger = addHuman();
			remember(stranger, kTree, kTreeAt);
			remember(stranger, kWood, {2.0F, 0.0F});
			giveAxe(stranger);

			const SelectedRecipeDetails& recipe = details();
			EXPECT_FALSE(recipe.canCraft);
			EXPECT_TRUE(recipe.materials[0].missingTool.empty());
			EXPECT_EQ(materialLineText(recipe.materials[0]), "6x Wood [X]") << "the colony knows no source of Wood";
			EXPECT_EQ(panelBlocked(), "no materials found nearby");

			remember(colonist, kTree, kTreeAt);
			EXPECT_EQ(materialLineText(details().materials[0]), "6x Wood [no Axe]") << "the stranger's axe is not the colony's";
		}

		TEST_F(CraftingDialogModelTest, LooseOrStoredWoodNeedsNoTool) {
			queueWoodRecipe(90.0F);
			remember(colonist, kTree, kTreeAt);
			remember(colonist, kWood, {2.0F, 0.0F});
			EXPECT_TRUE(details().canCraft) << "a pile a colonist has seen";
			EXPECT_TRUE(details().materials[0].missingTool.empty());
			EXPECT_TRUE(panelBlocked().empty());

			world.getComponent<ecs::Memory>(colonist)->clear();
			remember(colonist, kTree, kTreeAt);
			ASSERT_FALSE(details().canCraft);
			store(kWood, kWoodNeeded);
			EXPECT_TRUE(details().canCraft) << "Wood in a storage container";
			EXPECT_TRUE(details().materials[0].missingTool.empty());
			EXPECT_TRUE(panelBlocked().empty());
		}

		// The dialog and the panel say a material is there only where a colonist would go and get it.
		TEST_F(CraftingDialogModelTest, StoredWoodCountsOnlyWhereAColonistMayTakeIt) {
			queueWoodRecipe(90.0F);
			const ecs::EntityID container = storeUnseen(kWood, kWoodNeeded);
			EXPECT_FALSE(details().canCraft) << "a storage container nobody has seen";
			EXPECT_EQ(panelBlocked(), "no materials found nearby");

			remember(colonist, kStorageContainer, kStorageAt);
			EXPECT_TRUE(details().canCraft);
			EXPECT_TRUE(panelBlocked().empty());

			world.getComponent<ecs::StorageConfiguration>(container)->setRule(
				{.defName = kWood, .category = assets::ItemCategory::RawMaterial, .minAmount = kWoodNeeded}
			);
			EXPECT_TRUE(details().canCraft) << "a craft takes from a storage container at its minimum";
			EXPECT_TRUE(panelBlocked().empty());
		}

		// A station's store is its own.
		TEST_F(CraftingDialogModelTest, WoodInAnotherStationsStoreIsNoStock) {
			queueWoodRecipe(90.0F);
			const ecs::EntityID other = world.createEntity();
			world.addComponent<ecs::WorkQueue>(other);
			addItem(world.addComponent<ecs::Inventory>(other, ecs::Inventory::createForStorage()), kWood, kWoodNeeded);
			EXPECT_FALSE(details().canCraft);
			EXPECT_EQ(panelBlocked(), "no materials found nearby");

			ecs::Inventory& own = world.addComponent<ecs::Inventory>(station, ecs::Inventory::createForStorage());
			addItem(own, kWood, kWoodNeeded - 1);
			EXPECT_FALSE(details().canCraft) << "one short, and no more to be had";
			addItem(own, kWood, 1);
			EXPECT_TRUE(details().canCraft);
			EXPECT_TRUE(panelBlocked().empty());
		}

		// Stock is also what the colony's members carry.
		TEST_F(CraftingDialogModelTest, WoodCarriedOutsideTheColonyIsNoStock) {
			queueWoodRecipe(90.0F);
			const ecs::EntityID stranger = addHuman();
			addItem(*world.getComponent<ecs::Inventory>(stranger), kWood, kWoodNeeded);
			const ecs::EntityID animal = world.createEntity();
			addItem(world.addComponent<ecs::Inventory>(animal, ecs::Inventory{}), kWood, 1);
			EXPECT_FALSE(details().canCraft);
			EXPECT_EQ(materialLineText(details().materials[0]), "6x Wood [X]");
			EXPECT_EQ(panelBlocked(), "no materials found nearby");

			ecs::joinColony(world, stranger);
			EXPECT_TRUE(details().canCraft) << "a member's pack";
			ecs::leaveColony(world, stranger);
			EXPECT_FALSE(details().canCraft) << "he took it with him";
		}

		// He would bring what he carries, unless it is on its way somewhere else.
		TEST_F(CraftingDialogModelTest, CarriedWoodIsStockUnlessClaimedForElsewhere) {
			queueWoodRecipe(90.0F);
			auto& pack = *world.getComponent<ecs::Inventory>(colonist);
			addItem(pack, kWood, kWoodNeeded);
			EXPECT_TRUE(details().canCraft) << "unclaimed";
			EXPECT_TRUE(panelBlocked().empty());

			claimToward(colonist, station, kWood, kWoodNeeded);
			EXPECT_TRUE(details().canCraft) << "claimed for here";
			EXPECT_TRUE(panelBlocked().empty());

			claimToward(colonist, world.createEntity(), kWood, kWoodNeeded);
			EXPECT_FALSE(details().canCraft) << "claimed for elsewhere";
			EXPECT_EQ(panelBlocked(), "no materials found nearby");

			addItem(pack, kWood, 1);
			EXPECT_TRUE(details().canCraft) << "one more than is claimed for elsewhere";
		}

		TEST_F(CraftingDialogModelTest, WoodNobodyHasSeenASourceOfNamesNoTool) {
			queueWoodRecipe(90.0F);

			const SelectedRecipeDetails& recipe = details();
			EXPECT_FALSE(recipe.canCraft);
			ASSERT_EQ(recipe.materials.size(), 1U);
			EXPECT_TRUE(recipe.materials[0].missingTool.empty());
			EXPECT_EQ(materialLineText(recipe.materials[0]), "6x Wood [X]");
			EXPECT_EQ(queueBlocked(), "no materials found nearby");
			EXPECT_EQ(panelBlocked(), "no materials found nearby");
			EXPECT_EQ(panelList("No known source for"), std::vector<std::string>{"Wood"});
			EXPECT_TRUE(panelList("Needs a tool").empty());
		}

		// The dialog redraws its recipes and materials on a Full refresh only.
		TEST_F(CraftingDialogModelTest, AnOpenDialogFollowsAnAxePickedUpAndPutDown) {
			queueWoodRecipe(90.0F);
			remember(colonist, kTree, kTreeAt);
			model.setStation(station, kStation);
			ASSERT_EQ(refresh(), CraftingDialogModel::UpdateType::Full);
			(void)refresh();
			ASSERT_EQ(refresh(), CraftingDialogModel::UpdateType::None) << "nothing moves while nothing changes";
			ASSERT_FALSE(model.selectedDetails().canCraft);

			giveAxe(colonist);
			EXPECT_EQ(refresh(), CraftingDialogModel::UpdateType::Full);
			EXPECT_TRUE(model.recipes()[0].canCraft);
			EXPECT_EQ(materialLineText(model.selectedDetails().materials[0]), "6x Wood [OK]");
			EXPECT_TRUE(queueBlocked().empty());
			EXPECT_EQ(refresh(), CraftingDialogModel::UpdateType::None);

			removeItem(*world.getComponent<ecs::Inventory>(colonist), kAxe, 1);
			EXPECT_EQ(refresh(), CraftingDialogModel::UpdateType::Full);
			EXPECT_EQ(materialLineText(model.selectedDetails().materials[0]), "6x Wood [no Axe]");
			EXPECT_EQ(queueBlocked(), "needs a tool");

			// The only axe known turns out to be somebody's: the line says whose, on a Full refresh.
			const ecs::EntityID ana = world.createEntity();
			world.addComponent<ecs::Colonist>(ana, ecs::Colonist{.name = "Ana"});
			const ecs::EntityID storage = store(kAxe, 1);
			ecs::setOwner(world, world.getComponent<ecs::Inventory>(storage)->items.back().uniqueItem, ana);
			EXPECT_EQ(refresh(), CraftingDialogModel::UpdateType::Full);
			EXPECT_EQ(materialLineText(model.selectedDetails().materials[0]), "6x Wood [the only Axe is Ana's]");
		}

		/// A shirt takes six of any one cloth: Reed Cloth and Wool Cloth here.
		class CraftingChoiceTest : public CraftingDialogModelTest {
		  protected:
			void SetUp() override {
				CraftingDialogModelTest::SetUp();
				for (const auto& [name, label] : {std::pair{kWool, "Wool Cloth"}, std::pair{kReed, "Reed Cloth"}}) {
					assets::AssetDefinition cloth;
					cloth.defName = name;
					cloth.label = label;
					cloth.category = assets::ItemCategory::RawMaterial;
					cloth.placement.groups = {"cloth"};
					cloth.capabilities.carryable = assets::CarryableCapability{1};
					cloth.itemProperties = assets::ItemProperties{};
					cloth.itemProperties->stackSize = 40;
					cloth.itemProperties->color.emplace();
					assets::AssetRegistry::Get().registerTestDefinition(std::move(cloth));
				}
				assets::RecipeDef recipe;
				recipe.defName = kRecipe;
				recipe.label = "Shirt";
				recipe.stationDefName = kStation;
				recipe.inputs = {{.count = 6, .group = "cloth"}};
				assets::RecipeRegistry::Get().registerTestRecipe(recipe);
				world.addComponent<ecs::WorkQueue>(station);
				ecs::setPosition(world, station, ecs::test::pointFromLanding(glm::vec2{0.0F, 0.0F}));
			}

			[[nodiscard]] static uint32_t id(const char* item) { return assets::AssetRegistry::Get().getDefNameId(item); }

			static constexpr const char* kReed = "Test_ReedCloth";
			static constexpr const char* kWool = "Test_WoolCloth";
		};

		TEST_F(CraftingChoiceTest, SaysWhetherThereIsEnoughOfOneCloth) {
			world.getComponent<ecs::WorkQueue>(station)->addJob(kRecipe, 1);
			EXPECT_EQ(materialLineText(details().materials.at(0)), "6x Any Cloth [X]");
			EXPECT_EQ(panelBlocked(), "no materials found nearby");
			EXPECT_EQ(panelList(kUnknownSourceHeading), std::vector<std::string>{"Any Cloth"});

			const ecs::EntityID container = store(kReed, 5);
			auto&				stored = *world.getComponent<ecs::Inventory>(container);
			addItem(stored, kWool, 5);
			EXPECT_EQ(materialLineText(details().materials.at(0)), "6x Any Cloth [too few]");
			EXPECT_FALSE(details().canCraft);
			EXPECT_EQ(queueBlocked(), "not enough of one cloth");
			EXPECT_EQ(panelBlocked(), "not enough of one cloth");
			EXPECT_TRUE(panelList(kUnknownSourceHeading).empty());

			addItem(stored, kWool, 1);
			EXPECT_EQ(materialLineText(details().materials.at(0)), "6x Any Cloth [OK]");
			EXPECT_TRUE(details().canCraft);
			EXPECT_TRUE(queueBlocked().empty());
			EXPECT_TRUE(panelBlocked().empty());
		}

		// A chosen cloth is what the lines, the order, and its reason are about, and choosing another recipe forgets it.
		TEST_F(CraftingChoiceTest, AnOrderInOneClothIsNamedAndBlockedByIt) {
			store(kWool, 6);
			ASSERT_EQ(details().choices.size(), 3U);
			EXPECT_EQ(details().choices[0], (MaterialChoice{.defName = "", .label = "Any Cloth"}));
			EXPECT_EQ(details().choices[1], (MaterialChoice{.defName = kReed, .label = "Reed Cloth"}));
			EXPECT_EQ(details().choices[2], (MaterialChoice{.defName = kWool, .label = "Wool Cloth"}));
			EXPECT_EQ(model.onlyMaterial(), 0U);

			model.chooseMaterial(kReed);
			EXPECT_EQ(refresh(), CraftingDialogModel::UpdateType::Full);
			EXPECT_EQ(model.onlyMaterial(), id(kReed));
			EXPECT_EQ(materialLineText(model.selectedDetails().materials.at(0)), "6x Reed Cloth [X]");
			EXPECT_FALSE(model.selectedDetails().canCraft);

			auto& queue = *world.getComponent<ecs::WorkQueue>(station);
			queue.addJob(kRecipe, 1, id(kReed));
			queue.addJob(kRecipe, 2);
			(void)refresh();
			ASSERT_EQ(model.queue().size(), 2U) << "an order in any cloth is another order";
			EXPECT_EQ(model.queue()[0].label, "Shirt in Reed Cloth");
			EXPECT_EQ(model.queue()[0].onlyMaterial, id(kReed));
			EXPECT_EQ(model.queue()[0].blockedReason, "no materials found nearby");
			EXPECT_EQ(model.queue()[1].label, "Shirt");
			EXPECT_EQ(panelList("Work Orders"), (std::vector<std::string>{"Shirt in Reed Cloth x1", "Shirt x2"}));

			model.selectRecipe("another");
			EXPECT_EQ(model.onlyMaterial(), 0U);
		}

	} // namespace
} // namespace world_sim
