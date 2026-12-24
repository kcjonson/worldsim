// A colonist's change of clothes (docs/technical/queries-and-chains.md, Changing clothes) through the shipped chains:
// what they fetch, put on, take off and put away, and what cuts in.

#include "../ClothesChange.h"
#include "../ColonyMembership.h"
#include "../EntityPosition.h"
#include "../GoalTaskRegistry.h"
#include "../Ownership.h"
#include "../ShippedConfig.test.h"
#include "../UniqueItems.h"
#include "../Wearing.h"
#include "../WhereItGoes.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Mood.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/Packaged.h"
#include "../components/PlayerOrder.h"
#include "../components/ResourceStack.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/Transform.h"
#include "../components/UniqueItem.h"
#include "../components/WorkPriorities.h"
#include "../components/WorkQueue.h"
#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "BuildGoalSystem.h"
#include "ChainWiring.test.h"
#include "ColonyStock.h"
#include "ConstructionSystem.h"
#include "CraftingGoalSystem.h"
#include "MarkSystem.h"
#include "NavigationSystem.h"
#include "NeedsDecaySystem.h"
#include "ObtainableTools.h"
#include "OpenLand.test.h"
#include "PlacedItemSystem.h"
#include "PlacedNothing.test.h"
#include "ShippedPriorityConfig.test.h"
#include "StorageGoalSystem.h"
#include "ThoughtSystem.h"
#include "TimeSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/MoodConfig.h>
#include <assets/PartsAsset.h>
#include <assets/RecipeRegistry.h>
#include <assets/figure/FigureDef.h>

#include "../ItemCounts.test.h"

#include <ecs/LandingPoints.test.h>
#include <ecs/TestPlanetClock.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

using ecs::test::kLanding;

namespace ecs {

	namespace {

		constexpr uint32_t kSeed = 42;
		constexpr float	   kFrame = 0.016F;

		class DressingTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				world = std::make_unique<World>();
				GoalTaskRegistry::Get().clear();
				ASSERT_TRUE(loadShippedPriorityConfig());
				followDestroyedHoldersAndOwners(*world);
				registerGarment("Shirt", {assets::ClothingSlot::Tops});
				registerGarment("Trousers", {assets::ClothingSlot::Bottoms});
				registerGarment("Coat", {assets::ClothingSlot::Outerwear});
				registerGarment("Breastplate", {assets::ClothingSlot::Outerwear}).armour = true;
				registerGarment("Backpack", {}).onBack = true;
				registerItem("Berry", assets::ItemCategory::Food, 20);
				registerItem("Stone", assets::ItemCategory::RawMaterial, 20);
				assets::AssetDefinition box;
				box.defName = "Wardrobe";
				box.capabilities.storage = assets::StorageCapability{};
				assets::AssetRegistry::Get().registerTestDefinition(std::move(box));

				ai = &world->registerSystem<AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), kSeed);
				world->registerSystem<TimeSystem>(testPlanetClock());
				actions = &world->registerSystem<ActionSystem>(testing::shippedActions(), kSeed);
				world->registerSystem<BuildGoalSystem>();
				world->registerSystem<MarkSystem>();
				// The drops land at the end of the frame, as the game's do.
				const auto drop = [this](Goods goods, world::WorldPoint at, world::WorldPoint) { drops.emplace_back(std::move(goods), at); };
				ai->setDropResourceCallback(drop);
				actions->setDropResourceCallback(drop);
				actions->setLayGearByCallback(drop);
				chains = testing::WiredChains::of(
					testing::shippedEntries(), testing::shippedActions(), &testing::shippedThoughtTypes(), testing::shippedVocabulary()
				);
				ASSERT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
				testing::wireChains(*world, testing::shippedEntries(), chains);
				ada = createColonist({0.0F, 0.0F});
			}

			void TearDown() override {
				for (auto& [goods, at] : drops) {
					spend(*world, std::move(goods));
				}
				assets::MoodConfig::Get().clear();
				assets::RecipeRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
				GoalTaskRegistry::Get().clear();
				world.reset();
			}

			static assets::AssetDefinition& registerItem(const std::string& name, assets::ItemCategory category, uint32_t stackSize) {
				assets::AssetDefinition definition;
				definition.defName = name;
				definition.label = name;
				definition.handsRequired = 1;
				definition.category = category;
				definition.capabilities.carryable = assets::CarryableCapability{5};
				definition.itemProperties = assets::ItemProperties{};
				definition.itemProperties->stackSize = stackSize;
				definition.itemProperties->massKg = 1.0F;
				if (category == assets::ItemCategory::Food) {
					definition.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
				}
				auto& registry = assets::AssetRegistry::Get();
				registry.registerTestDefinition(std::move(definition));
				return const_cast<assets::AssetDefinition&>(*registry.getDefinition(name));
			}

			static assets::GarmentDef& registerGarment(const std::string& name, std::vector<assets::ClothingSlot> wornIn) {
				auto garment = std::make_shared<assets::GarmentDef>();
				garment->wornIn = std::move(wornIn);
				registerItem(name, assets::ItemCategory::Clothing, 1).garment = garment;
				return *garment;
			}

			EntityID createColonist(glm::vec2 position) {
				const EntityID colonist = world->createEntity();
				setPosition(*world, colonist, kLanding + position);
				world->addComponent<Colonist>(colonist, Colonist{"Ada"});
				world->addComponent<AgentRadius>(colonist, AgentRadius{});
				world->addComponent<Velocity>(colonist, Velocity{{0.0F, 0.0F}});
				world->addComponent<MovementTarget>(colonist, MovementTarget{kLanding + position, 2.0F, false});
				world->addComponent<NeedsComponent>(colonist, testing::shippedNeeds());
				world->addComponent<Memory>(colonist, Memory{});
				world->addComponent<Inventory>(colonist, Inventory::createForColonist());
				world->addComponent<Task>(colonist, Task{});
				world->addComponent<Action>(colonist, Action{});
				world->addComponent<DecisionTrace>(colonist, DecisionTrace{});
				world->addComponent<SourceReachMemo>(colonist, SourceReachMemo{});
				world->addComponent<Appearance>(colonist, Appearance{"Human"});
				joinColony(*world, colonist);
				world->removeComponent<WorkPriorities>(colonist); // allowed every kind of work
				return colonist;
			}

			/// A storage container that takes clothes, which Ada has seen; `slots` stacks of room.
			EntityID wardrobe(glm::vec2 position, uint32_t slots = 8) {
				const EntityID container = world->createEntity();
				setPosition(*world, container, kLanding + position);
				world->addComponent<Appearance>(container, Appearance{"Wardrobe"});
				Inventory store = Inventory::createForStorage();
				store.maxCapacity = slots;
				world->addComponent<Inventory>(container, std::move(store));
				world->addComponent<StorageConfiguration>(container, StorageConfiguration::createAcceptAll({assets::ItemCategory::Clothing}));
				remember(ada, position, "Wardrobe", assets::CapabilityType::Storage);
				return container;
			}

			void remember(EntityID colonist, glm::vec2 position, const std::string& defName, assets::CapabilityType capability) {
				world->getComponent<Memory>(colonist)->rememberWorldEntity(
					kLanding + position, assets::AssetRegistry::Get().getDefNameId(defName), static_cast<uint16_t>(1U << static_cast<size_t>(capability))
				);
			}

			EntityID store(EntityID holder, const std::string& defName) {
				Goods		   goods = makeGoods(*world, defName, 1);
				const EntityID item = goods.uniqueItems().front();
				EXPECT_EQ(spend(*world, inventoryOf(holder).addItem(std::move(goods))), 0U);
				return item;
			}

			EntityID wearing(EntityID colonist, const std::string& defName) {
				Goods		   goods = makeGoods(*world, defName, 1);
				const EntityID item = goods.uniqueItems().front();
				EXPECT_TRUE(putOn(*world, colonist, std::move(goods)).empty());
				return item;
			}

			EntityID lying(const std::string& defName, glm::vec2 position) {
				Goods		   goods = makeGoods(*world, defName, 1);
				const EntityID item = goods.uniqueItems().front();
				land(std::move(goods), kLanding + position);
				return item;
			}

			void land(Goods goods, world::WorldPoint at) {
				const EntityID pile = world->createEntity();
				setPosition(*world, pile, at);
				world->addComponent<Appearance>(pile, Appearance{goods.defName()});
				makeLoosePile(*world, pile, at, std::move(goods));
			}

			/// A tree at `position`, cut with `tool`, marked for chopping and known to `colonist`: committed work.
			void treeToChop(EntityID colonist, glm::vec2 position, const std::string& tool = {}) {
				auto&			  registry = assets::AssetRegistry::Get();
				const std::string defName = tool + "Tree";
				if (registry.getDefinition(defName) == nullptr) {
					assets::AssetDefinition tree;
					tree.defName = defName;
					tree.capabilities.harvestable = assets::HarvestableCapability{};
					tree.capabilities.harvestable->orderKind = "chop";
					tree.capabilities.harvestable->yieldDefName = "Stone";
					tree.capabilities.harvestable->amountMin = 1;
					tree.capabilities.harvestable->amountMax = 1;
					tree.capabilities.harvestable->durability = 10.0F;
					tree.capabilities.harvestable->requiredToolType = tool;
					registry.registerTestDefinition(std::move(tree));
				}
				remember(colonist, position, defName, assets::CapabilityType::Harvestable);
				world->getSystem<MarkSystem>().registry().mark(
					testing::shippedEntries().findMark("chop"), registry.getDefNameId(defName), kLanding + position, 0.0
				);
			}

			/// Frames until `done` holds, everybody at the end of their walk at once and what was dropped on the ground.
			template <typename Done>
			bool runUntil(Done done, int mostFrames = 4000) {
				for (int frame = 0; frame < mostFrames; ++frame) {
					if (done()) {
						return true;
					}
					world->update(kFrame);
					for (auto& [goods, at] : std::exchange(drops, {})) {
						land(std::move(goods), at);
					}
					for (auto [entity, task, position] : world->view<Task, Location>()) {
						if (task.state == TaskState::Moving && !walking) {
							setPosition(*world, entity, task.targetPosition);
							task.state = TaskState::Arrived;
						}
					}
				}
				return done();
			}

			bool runUntilChanged(EntityID colonist) {
				return runUntil([&] { return !isChanging(*world, colonist); });
			}

			/// `colonist`'s hands, belt, and pack, each full of an axe of their own.
			std::vector<EntityID> fillWithAxes(EntityID colonist) {
				Inventory&			  inventory = inventoryOf(colonist);
				std::vector<EntityID> axes;
				const auto			  fill = [&](auto&& put) {
					   Goods axe = makeGoods(*world, "Axe", 1);
					   axes.push_back(axe.uniqueItems().front());
					   setOwner(*world, axes.back(), colonist);
					   ASSERT_TRUE(put(std::move(axe)).empty());
				};
				for (int hand = 0; hand < 2; ++hand) {
					fill([&](Goods axe) { return inventory.pickUp(std::move(axe)); });
				}
				for (int slot = 0; slot < 2; ++slot) {
					fill([&](Goods axe) { return inventory.stowToBelt(std::move(axe)); });
				}
				while (inventory.hasSpace()) {
					fill([&](Goods axe) { return inventory.addItem(std::move(axe)); });
				}
				return axes;
			}

			/// A crate to be set up at (6, 0), work for anybody: lying at `position`, or already in somebody's arms.
			EntityID crateToPlace(glm::vec2 position, bool beingCarried) {
				const EntityID crate = world->createEntity();
				setPosition(*world, crate, kLanding + position);
				world->addComponent<Appearance>(crate, Appearance{"Wardrobe"});
				world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + glm::vec2{6.0F, 0.0F}, .beingCarried = beingCarried});
				return crate;
			}

			void runFrames(int frames) {
				runUntil([] { return false; }, frames);
			}

			void tellAda(std::vector<ClothesStep> steps) { EXPECT_TRUE(changeClothes(*world, ada, steps).empty()); }

			static ClothesStep on(EntityID item, std::string putOnFor = {}) {
				return {.kind = ClothesStep::Kind::PutOn, .item = item, .putOnFor = std::move(putOnFor)};
			}
			static ClothesStep off(EntityID item) { return {.kind = ClothesStep::Kind::TakeOff, .item = item}; }

			[[nodiscard]] bool isRunning(EntityID colonist, std::string_view chain) {
				return testing::isRunning(testing::shippedEntries(), *world->getComponent<Task>(colonist), chain);
			}
			[[nodiscard]] bool performs(EntityID colonist, std::string_view action) {
				return testing::isPerforming(*world->getComponent<Action>(colonist), action);
			}

			Inventory&				   inventoryOf(EntityID holder) { return *world->getComponent<Inventory>(holder); }
			[[nodiscard]] ItemWhere	   whereIs(EntityID item) { return findItem(*world, item).value_or(ItemWhere{}); }
			[[nodiscard]] std::string  reasonOf(EntityID item) { return world->getComponent<UniqueItem>(item)->putOnFor; }
			[[nodiscard]] PutAwayPlace placeFor(EntityID item) { return whereItGoes(*world, ada, item, 30.0F); }
			void					   setNeed(EntityID colonist, const char* need, float value) {
				  world->getComponent<NeedsComponent>(colonist)->get(need).value = value;
			}

			std::unique_ptr<World>							 world;
			AIDecisionSystem*								 ai = nullptr;
			ActionSystem*									 actions = nullptr;
			testing::WiredChains							 chains;
			std::vector<std::pair<Goods, world::WorldPoint>> drops;
			EntityID										 ada = kInvalidEntity;
			bool											 walking = false; ///< nobody arrives while set
		};

		// ===== Putting on =====

		TEST_F(DressingTest, FetchesACoatFromAStorageContainerAndPutsItOn) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID coat = store(box, "Coat");
			tellAda({on(coat, "cold")});
			const auto label = [&] { return ai->changeLabelOf(*world->getComponent<Task>(ada)); };
			EXPECT_EQ(label(), nullptr);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "put_on_clothes"); }));
			ASSERT_NE(label(), nullptr);
			EXPECT_EQ(*label(), "Changing clothes");
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{coat});
			EXPECT_EQ(ownerOf(*world, coat), ada);
			EXPECT_EQ(reasonOf(coat), "cold");
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		TEST_F(DressingTest, PutsThemOnInTheOrderGivenFromWhereverTheyAre) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID coat = store(box, "Coat");
			const EntityID shirt = store(ada, "Shirt");
			const EntityID trousers = lying("Trousers", {3.0F, 0.0F});
			remember(ada, {3.0F, 0.0F}, "Trousers", assets::CapabilityType::Carryable);
			tellAda({on(coat), on(trousers), on(shirt)});
			ASSERT_TRUE(runUntil([&] { return !inventoryOf(ada).worn.empty(); }));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{coat}) << "the farthest, but the first asked for";
			ASSERT_TRUE(runUntil([&] { return inventoryOf(ada).worn.size() == 2U; }));
			EXPECT_EQ(whereIs(trousers).place, ItemPlace::Worn);
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(shirt).place, ItemPlace::Worn);
		}

		TEST_F(DressingTest, ArmourTakesLongerThanClothes) {
			const auto framesToPutOn = [this](const std::string& defName, std::string_view action) {
				const EntityID garment = store(ada, defName);
				tellAda({on(garment)});
				EXPECT_TRUE(runUntil([&] { return performs(ada, action); }));
				int frames = 0;
				EXPECT_TRUE(runUntil([&] { return ++frames > 1 && !performs(ada, action); }));
				return frames;
			};
			const int shirt = framesToPutOn("Shirt", "put_on_clothes");
			EXPECT_GT(framesToPutOn("Breastplate", "put_on_armour"), 3 * shirt);
		}

		// The one asked for is hers already, or on already: nothing to walk for.
		TEST_F(DressingTest, AGarmentAlreadyOnOnlyChangesItsReason) {
			const EntityID coat = wearing(ada, "Coat");
			tellAda({on(coat, "rain")});
			EXPECT_FALSE(isChanging(*world, ada));
			EXPECT_EQ(reasonOf(coat), "rain");
			tellAda({off(coat)});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(reasonOf(coat), "") << "the reason goes with the garment's coming off";
			EXPECT_EQ(whereIs(coat).place, ItemPlace::Pack);
		}

		TEST_F(DressingTest, RefusesWhatIsNotHersToPutOn) {
			const EntityID ben = createColonist({4.0F, 0.0F});
			const EntityID worn = wearing(ben, "Coat");
			const EntityID bens = lying("Shirt", {2.0F, 0.0F});
			setOwner(*world, bens, ben);
			const EntityID					  shared = store(ada, "Trousers");
			const std::vector<ClothesStep>	  steps{on(worn), on(bens), on(ben), on(shared)};
			EXPECT_EQ(changeClothes(*world, ada, steps), (std::vector<EntityID>{worn, bens, ben}));
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{shared});
			EXPECT_EQ(whereIs(worn).holder, ben);
		}

		// ===== What comes off =====

		TEST_F(DressingTest, ASwappedShirtGoesInStorageAndStaysHers) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID old = wearing(ada, "Shirt");
			const EntityID fresh = store(ada, "Shirt");
			tellAda({on(fresh)});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{fresh});
			EXPECT_EQ(whereIs(old).holder, box);
			EXPECT_EQ(ownerOf(*world, old), ada);
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		TEST_F(DressingTest, WhatComesOffGoesInHerOwnWardrobeFirst) {
			const EntityID shared = wardrobe({3.0F, 0.0F});
			const EntityID own = wardrobe({9.0F, 0.0F});
			setOwner(*world, own, ada);
			const EntityID old = wearing(ada, "Shirt");
			const EntityID fresh = store(shared, "Shirt");
			tellAda({on(fresh)});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{fresh});
			EXPECT_EQ(whereIs(old).holder, own);
			EXPECT_EQ(ownerOf(*world, old), ada);
		}

		TEST_F(DressingTest, WhereAThingGoesInOrder) {
			const EntityID shirt = store(ada, "Shirt");
			setOwner(*world, shirt, ada);
			EXPECT_EQ(placeFor(shirt).kind, PutAwayPlace::Kind::OnThem);

			// With another shirt on, storage: her own farther off before the shared one near by.
			wearing(ada, "Shirt");
			EXPECT_EQ(placeFor(shirt).kind, PutAwayPlace::Kind::OnThem) << "no box, so with her rather than on the ground";
			const EntityID shared = wardrobe({3.0F, 0.0F});
			EXPECT_EQ(placeFor(shirt), (PutAwayPlace{.kind = PutAwayPlace::Kind::Container, .container = shared}));
			const EntityID own = wardrobe({9.0F, 0.0F}, 1);
			setOwner(*world, own, ada);
			EXPECT_EQ(placeFor(shirt).container, own);
			store(own, "Trousers");
			EXPECT_EQ(placeFor(shirt).container, shared) << "hers is full";

			// Somebody else's never, nor one too far, nor a shared one she hasn't seen.
			setOwner(*world, shared, createColonist({1.0F, 0.0F}));
			wardrobe({31.0F, 0.0F});
			const EntityID unseen = wardrobe({5.0F, 0.0F});
			*world->getComponent<Memory>(ada) = Memory{};
			EXPECT_EQ(placeFor(shirt).kind, PutAwayPlace::Kind::OnThem);
			remember(ada, {5.0F, 0.0F}, "Wardrobe", assets::CapabilityType::Storage);
			EXPECT_EQ(placeFor(shirt).container, unseen);
			world->destroyEntity(unseen);

			// No box and no room: the ground.
			Goods garment = takeItem(inventoryOf(ada), shirt);
			inventoryOf(ada).maxCapacity = 0;
			EXPECT_EQ(placeFor(shirt).kind, PutAwayPlace::Kind::Ground);
			drops.emplace_back(std::move(garment), kLanding);
		}

		TEST_F(DressingTest, WithNoRoomAndNoBoxItLandsAtHerFeetStillHers) {
			const EntityID old = wearing(ada, "Coat");
			const EntityID fresh = lying("Coat", {3.0F, 0.0F});
			remember(ada, {3.0F, 0.0F}, "Coat", assets::CapabilityType::Carryable);
			inventoryOf(ada).maxCapacity = 0;
			tellAda({on(fresh)});
			ASSERT_TRUE(runUntil([&] { return !isChanging(*world, ada) && drops.empty(); }));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{fresh});
			EXPECT_EQ(whereIs(old).place, ItemPlace::Pile);
			EXPECT_EQ(ownerOf(*world, old), ada);
		}

		// The box she is walking to is emptied from the world: the shirt finds another place, and is never lost.
		TEST_F(DressingTest, ABoxGoneOnTheWayLeavesTheShirtWithHer) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID old = wearing(ada, "Shirt");
			tellAda({on(store(ada, "Shirt"))});
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "human/put_away"); }));
			walking = true;
			world->destroyEntity(box);
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(old).holder, ada);
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		// ===== What cuts in =====

		TEST_F(DressingTest, AnUrgentNeedCutsInOnTheWalkAndSheFinishesAfter) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID coat = store(box, "Coat");
			addItem(inventoryOf(ada), "Berry", 3);
			tellAda({on(coat, "cold")});
			walking = true;
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "human/put_on"); }));
			setNeed(ada, "hunger", 15.0F);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/eat"); }));
			EXPECT_TRUE(inventoryOf(ada).worn.empty()) << "they go as they are";
			EXPECT_TRUE(isChanging(*world, ada));
			walking = false;
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{coat});
			EXPECT_EQ(reasonOf(coat), "cold");
		}

		TEST_F(DressingTest, AnUrgentNeedCutsInHalfWayThroughPuttingItOn) {
			const EntityID armour = store(wardrobe({6.0F, 0.0F}), "Breastplate");
			addItem(inventoryOf(ada), "Berry", 3);
			tellAda({on(armour)});
			ASSERT_TRUE(runUntil([&] { return performs(ada, "put_on_armour"); }));
			setNeed(ada, "hunger", 15.0F);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/eat"); }));
			EXPECT_TRUE(inventoryOf(ada).worn.empty());
			EXPECT_EQ(whereIs(armour).holder, ada) << "it stays with her meanwhile";
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{armour});
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		TEST_F(DressingTest, WhatShePutsAwayIsPutAwayAfterTheMeal) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID old = wearing(ada, "Shirt");
			addItem(inventoryOf(ada), "Berry", 3);
			tellAda({on(store(ada, "Shirt"))});
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "human/put_away"); }));
			walking = true;
			setNeed(ada, "hunger", 15.0F);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/eat"); }));
			EXPECT_EQ(whereIs(old).holder, ada);
			walking = false;
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(old).holder, box);
		}

		// Told in the middle of a haul, she carries it in first.
		TEST_F(DressingTest, SheFinishesTheJobSheIsAt) {
			world->registerSystem<StorageGoalSystem>();
			const EntityID box = world->createEntity();
			setPosition(*world, box, kLanding + glm::vec2{9.0F, 0.0F});
			world->addComponent<Appearance>(box, Appearance{"Wardrobe"});
			world->addComponent<Inventory>(box, Inventory::createForStorage());
			StorageConfiguration config;
			config.setRule(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 5});
			world->addComponent<StorageConfiguration>(box, std::move(config));
			land(makeGoods(*world, "Stone", 5), kLanding + glm::vec2{4.0F, 0.0F});
			remember(ada, {4.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
			const EntityID coat = store(ada, "Coat");
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "haul_from_pile"); }));
			tellAda({on(coat)});
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "human/put_on"); }));
			EXPECT_EQ(inventoryOf(box).getQuantity("Stone"), 5U);
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{coat});
		}

		// ===== What goes wrong on the way =====

		TEST_F(DressingTest, AGarmentDestroyedOrGivenAwayOnTheWayIsPassedOver) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID burned = store(box, "Coat");
			const EntityID given = store(box, "Shirt");
			const EntityID trousers = store(box, "Trousers");
			tellAda({on(burned), on(given), on(trousers)});
			walking = true;
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "human/put_on"); }));
			spend(*world, takeItem(inventoryOf(box), burned));
			setOwner(*world, given, createColonist({20.0F, 0.0F}));
			walking = false;
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{trousers});
			EXPECT_EQ(whereIs(given).holder, box);
		}

		// A later word replaces what isn't done, and what already came off is still put away.
		TEST_F(DressingTest, ANewChangeReplacesTheOneBefore) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID old = wearing(ada, "Shirt");
			const EntityID coat = store(box, "Coat");
			const EntityID trousers = store(box, "Trousers");
			tellAda({on(store(ada, "Shirt")), on(coat)});
			ASSERT_TRUE(runUntil([&] { return clothesStepFor(*world, ada, ClothesStep::Kind::PutAway, old) != nullptr; }));
			tellAda({on(trousers)});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(old).holder, box);
			EXPECT_EQ(whereIs(trousers).place, ItemPlace::Worn);
			EXPECT_EQ(whereIs(coat).holder, box);
		}

		// Two told to put on the same coat: one gets it, and the other's change ends without it.
		TEST_F(DressingTest, TwoColonistsAfterOneCoat) {
			const EntityID ben = createColonist({4.0F, 0.0F});
			const EntityID coat = store(wardrobe({6.0F, 0.0F}), "Coat");
			remember(ben, {6.0F, 0.0F}, "Wardrobe", assets::CapabilityType::Storage);
			tellAda({on(coat)});
			EXPECT_TRUE(changeClothes(*world, ben, std::vector<ClothesStep>{on(coat)}).empty());
			ASSERT_TRUE(runUntil([&] { return !isChanging(*world, ada) && !isChanging(*world, ben); }));
			EXPECT_EQ(inventoryOf(ada).worn.size() + inventoryOf(ben).worn.size(), 1U);
			EXPECT_EQ(whereIs(coat).place, ItemPlace::Worn);
			EXPECT_EQ(whereIs(coat).holder, ownerOf(*world, coat));
		}

		TEST_F(DressingTest, SomebodyWornOutSleepsFirst) {
			const EntityID coat = store(ada, "Coat");
			setNeed(ada, "energy", 25.0F);
			tellAda({on(coat)});
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/sleep"); }));
			EXPECT_TRUE(inventoryOf(ada).worn.empty());
			setNeed(ada, "energy", 100.0F);
			world->getComponent<Task>(ada)->clear();
			world->getComponent<Action>(ada)->clear();
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{coat});
		}

		// ===== Changes of mind =====

		// Told to and then not to, on the way: they stop where they are.
		TEST_F(DressingTest, AChangeTakenBackOnTheWalkIsNotCarriedOut) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID coat = store(box, "Coat");
			tellAda({on(coat)});
			walking = true;
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "human/put_on"); }));
			tellAda({});
			ASSERT_TRUE(runUntil([&] { return !isRunning(ada, "human/put_on"); }, 60));
			walking = false;
			runFrames(1500);
			EXPECT_EQ(whereIs(coat).holder, box);
			EXPECT_EQ(ownerOf(*world, coat), kInvalidEntity);
		}

		TEST_F(DressingTest, ATakingOffTakenBackHalfWayLeavesItOn) {
			const EntityID coat = wearing(ada, "Coat");
			tellAda({off(coat)});
			ASSERT_TRUE(runUntil([&] { return performs(ada, "take_off_clothes"); }));
			tellAda({});
			runFrames(1500);
			EXPECT_EQ(whereIs(coat).place, ItemPlace::Worn);
		}

		// The coat she had fetched and was putting on goes back to the box, the colony's again; one that was hers stays hers.
		TEST_F(DressingTest, AFetchedGarmentNoLongerWantedIsPutBack) {
			for (const bool hers : {false, true}) {
				SCOPED_TRACE(hers);
				const EntityID box = wardrobe({6.0F, 0.0F});
				const EntityID coat = store(box, "Coat");
				if (hers) {
					setOwner(*world, coat, ada);
				}
				tellAda({on(coat)});
				ASSERT_TRUE(runUntil([&] { return performs(ada, "put_on_clothes"); }));
				tellAda({});
				ASSERT_TRUE(runUntilChanged(ada));
				EXPECT_TRUE(inventoryOf(ada).worn.empty());
				EXPECT_EQ(whereIs(coat).holder, hers ? ada : box);
				EXPECT_EQ(whereIs(coat).place, ItemPlace::Pack);
				EXPECT_EQ(ownerOf(*world, coat), hers ? ada : kInvalidEntity);
				world->destroyEntity(box);
			}
		}

		// Told not to after all while her hand is in the box, she has it out by then, and puts it back.
		TEST_F(DressingTest, AGarmentCalledOffWhileSheTakesItIsPutBack) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID coat = store(box, "Coat");
			tellAda({on(coat)});
			ASSERT_TRUE(runUntil([&] {
				const auto* action = world->getComponent<Action>(ada);
				return action != nullptr && action->isActive();
			}));
			tellAda({});
			runFrames(1500);
			EXPECT_EQ(whereIs(coat).holder, box);
			EXPECT_EQ(ownerOf(*world, coat), kInvalidEntity);
			EXPECT_FALSE(isChanging(*world, ada));
		}

		// The shirt she was putting away is to go on again, and then isn't: it goes away after all.
		TEST_F(DressingTest, AGarmentOnItsWayToStorageStillGoesThereWhenAskedForAndNot) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID old = wearing(ada, "Shirt");
			tellAda({on(store(ada, "Shirt"))});
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "human/put_away"); }));
			tellAda({on(old)});
			tellAda({});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(old).holder, box);
			EXPECT_EQ(ownerOf(*world, old), ada);
		}

		// So is a spare she set down to have a hand for the coat: told to put it on and then not to, she doesn't leave it lying.
		TEST_F(DressingTest, AGarmentSetDownForAHandIsNotLeftLyingWhenAskedForAndNot) {
			registerItem("Axe", assets::ItemCategory::Tool, 1);
			const EntityID coat = store(wardrobe({6.0F, 0.0F}), "Coat");
			for (const EntityID axe : fillWithAxes(ada)) {
				setOwner(*world, axe, kInvalidEntity);
			}
			spend(*world, inventoryOf(ada).takeFromSlot(0, 1));
			const EntityID trousers = store(ada, "Trousers");
			setOwner(*world, trousers, ada);
			tellAda({on(coat)});
			ASSERT_TRUE(runUntil([&] { return whereIs(trousers).place == ItemPlace::Pile; }));
			ASSERT_NE(clothesStepFor(*world, ada, ClothesStep::Kind::TakeBack, trousers), nullptr);
			tellAda({on(trousers)});
			tellAda({});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_NE(whereIs(trousers).place, ItemPlace::Pile);
		}

		// She has a crate in her arms, and sets it up before she changes.
		TEST_F(DressingTest, TheCrateInHerArmsIsSetUpFirst) {
			const EntityID crate = crateToPlace({0.0F, 0.0F}, true);
			inventoryOf(ada).carryingPackagedEntity = static_cast<uint64_t>(crate);
			const EntityID coat = store(ada, "Coat");
			tellAda({on(coat)});
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "human/put_on"); }));
			EXPECT_FALSE(world->hasComponent<Packaged>(crate)) << "still a crate";
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(coat).place, ItemPlace::Worn);
		}

		TEST_F(DressingTest, ASharedGarmentSheHasNeverSeenIsRefused) {
			const EntityID unseen = lying("Shirt", {3.0F, 0.0F});
			EXPECT_EQ(changeClothes(*world, ada, std::vector<ClothesStep>{on(unseen)}), std::vector<EntityID>{unseen});
			setOwner(*world, unseen, ada);
			EXPECT_TRUE(changeClothes(*world, ada, std::vector<ClothesStep>{on(unseen)}).empty()) << "her own she knows about";
		}

		/// Meshed open ground under a test's world.
		struct OpenGround {
			OpenGround() {
				assets::ConstructionRegistry::Get().clear();
				EXPECT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			}
			~OpenGround() { assets::ConstructionRegistry::Get().clear(); }
			OpenGround(const OpenGround&) = delete;
			OpenGround& operator=(const OpenGround&) = delete;

			void meshUnder(World& world, AIDecisionSystem& ai) {
				nav = &world.registerSystem<NavigationSystem>();
				nav->setChunkManager(testing::openLandChunks());
				nav->setPlacementData(&placement.executor);
				nav->setConstructionWorld(&construction);
				ai.setNavigationSystem(nav);
				nav->finishPendingBuilds();
			}

			construction::ConstructionWorld construction;
			EmptyPlacement					placement;
			NavigationSystem*				nav = nullptr;
		};

		/// DressingTest on meshed open ground, where a route may be known to fail.
		class DressingOnGroundTest : public DressingTest {
		  protected:
			void SetUp() override {
				DressingTest::SetUp();
				ground.meshUnder(*world, *ai);
			}

			OpenGround ground;
		};

		// No way there as she decides is no way there now: she waits, and goes once there is one.
		TEST_F(DressingOnGroundTest, WithNoWayToItNowSheWaitsForOne) {
			const EntityID coat = lying("Coat", {6.0F, 0.0F});
			remember(ada, {6.0F, 0.0F}, "Coat", assets::CapabilityType::Carryable);
			runFrames(5);
			auto& memory = *world->getComponent<Memory>(ada);
			world->getComponent<SourceReachMemo>(ada)->recordVerdict(
				placeKey(kLanding + glm::vec2{6.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId("Coat")),
				{.connectivityEpoch = ground.nav->connectivityEpoch(), .beliefVersion = memory.beliefVersion}, 0
			);
			tellAda({on(coat)});
			runFrames(10);
			EXPECT_TRUE(isChanging(*world, ada));
			EXPECT_FALSE(isRunning(ada, "human/put_on"));
			++memory.beliefVersion;
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(coat).place, ItemPlace::Worn);
		}

		// ===== No room =====

		// Hands, belt, and pack full of her own things: she sets one down for the coat and picks it up again after.
		TEST_F(DressingTest, WithNoRoomAGarmentGoesOnThroughHerHands) {
			registerItem("Axe", assets::ItemCategory::Tool, 1);
			const EntityID		  coat = store(wardrobe({6.0F, 0.0F}), "Coat");
			std::vector<EntityID> axes = fillWithAxes(ada);
			tellAda({on(coat)});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(coat).place, ItemPlace::Worn);
			for (const EntityID axe : axes) {
				EXPECT_EQ(whereIs(axe).holder, ada);
				EXPECT_EQ(ownerOf(*world, axe), ada);
			}
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		// The coat she takes off has no room on her: it lies beside her, then goes to the box like any other.
		TEST_F(DressingTest, WithNoRoomWhatComesOffStillGoesInStorage) {
			registerItem("Axe", assets::ItemCategory::Tool, 1);
			const EntityID		  box = wardrobe({6.0F, 0.0F});
			const EntityID		  coat = wearing(ada, "Coat");
			std::vector<EntityID> axes = fillWithAxes(ada);
			tellAda({off(coat)});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(coat).holder, box);
			EXPECT_EQ(ownerOf(*world, coat), ada);
			for (const EntityID axe : axes) {
				EXPECT_EQ(whereIs(axe).holder, ada);
			}
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		// A garment in each hand and no room for either anywhere on her: no crate is picked up at their cost.
		TEST_F(DressingTest, ACrateWaitsForHandsAGarmentCanLeave) {
			registerItem("Axe", assets::ItemCategory::Tool, 1);
			fillWithAxes(ada);
			std::vector<EntityID> shirts;
			for (auto* hand : {&inventoryOf(ada).leftHand, &inventoryOf(ada).rightHand}) {
				spend(*world, takeItem(inventoryOf(ada), (*hand)->uniqueItem));
				Goods shirt = makeGoods(*world, "Shirt", 1);
				shirts.push_back(shirt.uniqueItems().front());
				ASSERT_TRUE(inventoryOf(ada).pickUp(std::move(shirt)).empty());
			}
			const EntityID crate = crateToPlace({3.0F, 0.0F}, false);
			EXPECT_FALSE(runUntil([&] { return isRunning(ada, "place_packaged"); }, 600)) << "she sets out for it";
			EXPECT_TRUE(world->hasComponent<Packaged>(crate));
			EXPECT_FALSE(inventoryOf(ada).carryingPackagedEntity.has_value());
			EXPECT_TRUE(holdsItem(inventoryOf(ada), shirts[0]) && holdsItem(inventoryOf(ada), shirts[1]));
			// With one slot free one of them has a place, and with two both.
			for (int freed = 0; freed < 2; ++freed) {
				spend(*world, takeItem(inventoryOf(ada), inventoryOf(ada).items.back().uniqueItem));
			}
			ASSERT_TRUE(runUntil([&] { return !world->hasComponent<Packaged>(crate); }));
			EXPECT_TRUE(holdsItem(inventoryOf(ada), shirts[0]) && holdsItem(inventoryOf(ada), shirts[1]));
		}

		// What takes both hands to carry can't be put on, however long she waits.
		TEST_F(DressingTest, AStepThatCanNeverGoEnds) {
			registerGarment("Bearskin", {assets::ClothingSlot::Outerwear});
			const_cast<assets::AssetDefinition*>(assets::AssetRegistry::Get().getDefinition("Bearskin"))->handsRequired = 2;
			const EntityID skin = lying("Bearskin", {3.0F, 0.0F});
			remember(ada, {3.0F, 0.0F}, "Bearskin", assets::CapabilityType::Carryable);
			tellAda({on(skin)});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(skin).place, ItemPlace::Pile);
		}

		// Hands, belt, and pack full of the colony's axes, which she doesn't set down for a coat: the change ends without it. With a
		// shirt she has to put on after it, the coat waits, for the shirt may leave a hand free.
		TEST_F(DressingTest, TheLastStepEndsWhenThereIsNoRoomForIt) {
			registerItem("Axe", assets::ItemCategory::Tool, 1);
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID coat = store(box, "Coat");
			const std::vector<EntityID> axes = fillWithAxes(ada);
			for (const EntityID axe : axes) {
				setOwner(*world, axe, kInvalidEntity);
			}
			tellAda({on(coat)});
			ASSERT_TRUE(runUntil([&] { return !isChanging(*world, ada); }, 200));
			EXPECT_EQ(whereIs(coat).holder, box);

			spend(*world, takeItem(inventoryOf(ada), axes.front()));
			Goods		   goods = makeGoods(*world, "Shirt", 1);
			const EntityID shirt = goods.uniqueItems().front();
			ASSERT_TRUE(inventoryOf(ada).pickUp(std::move(goods)).empty());
			tellAda({on(coat), on(shirt)});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(shirt).place, ItemPlace::Worn);
			EXPECT_EQ(whereIs(coat).place, ItemPlace::Worn);
		}

		// She took one shirt off and kept it. Putting another on sends it to the box: she carries no two for one slot.
		TEST_F(DressingTest, TheShirtSheKeptIsPutAwayWhenAnotherGoesOn) {
			const EntityID first = wearing(ada, "Shirt");
			tellAda({off(first)});
			ASSERT_TRUE(runUntilChanged(ada));
			ASSERT_EQ(whereIs(first).place, ItemPlace::Pack);
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID second = store(box, "Shirt");
			const EntityID trousers = store(ada, "Trousers");
			setOwner(*world, trousers, ada);
			tellAda({on(second)});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{second});
			EXPECT_EQ(whereIs(first).holder, box);
			EXPECT_EQ(ownerOf(*world, first), ada);
			EXPECT_EQ(whereIs(trousers).holder, ada) << "they fill another slot";
		}

		// ===== To bed =====

		/// Ada with a pack and a breastplate on, berries and an axe of her own in the pack, too tired to stay up.
		class ToBedTest : public DressingTest {
		  public:
			enum class WantedFor : uint8_t { Craft, BuildSite };
			/// How full her pack is as she lies down: room for two stone, no slot for them, or none by weight.
			enum class PackIs : uint8_t { Roomy, FullOfThings, Heavy };

		  protected:
			void SetUp() override {
				DressingTest::SetUp();
				registerItem("Axe", assets::ItemCategory::Tool, 1);
				assets::AssetDefinition bed;
				bed.defName = "Bed";
				bed.assetType = assets::AssetType::Parts;
				assets::PartsAsset parts;
				parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-1.0F, -0.5F}, {1.0F, -0.5F}, {1.0F, 0.5F}, {-1.0F, 0.5F}}}}});
				bed.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
				bed.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
				assets::AssetRegistry::Get().registerTestDefinition(std::move(bed));
				shirt = wearing(ada, "Shirt");
				armour = wearing(ada, "Breastplate");
				pack = wearing(ada, "Backpack");
				world->getComponent<UniqueItem>(armour)->putOnFor = "guarding";
				addItem(inventoryOf(ada), "Berry", 7);
				addItem(inventoryOf(ada), "Stone", 4);
				axe = store(ada, "Axe");
				setOwner(*world, axe, ada);
				tire();
			}

			void tire() { setNeed(ada, "energy", 25.0F); }

			void fallAsleep() {
				ASSERT_TRUE(runUntil([&] { return performs(ada, "human/sleep"); }));
				ASSERT_TRUE(runUntil([&] { return drops.empty(); }));
			}

			void wake(float energy = 100.0F) {
				setNeed(ada, "energy", energy);
				world->getComponent<Task>(ada)->clear();
				world->getComponent<Action>(ada)->clear();
			}

			EntityID makeBed(glm::vec2 position) {
				const EntityID bed = world->createEntity();
				setPosition(*world, bed, kLanding + position);
				world->addComponent<Rotation>(bed, Rotation{0.0F});
				world->addComponent<Appearance>(bed, Appearance{"Bed"});
				remember(ada, position, "Bed", assets::CapabilityType::Sleepable);
				return bed;
			}

			/// Units of `defName` anywhere in the world: in an inventory, a pile, or a pack laid by.
			uint32_t everywhere(const std::string& defName) {
				uint32_t units = 0;
				forEachPlacedStack(*world, [&](const PlacedStack& stack) { units += stack.defName == defName ? stack.quantity : 0U; });
				for (const auto& [goods, at] : drops) {
					units += goods.defName() == defName ? goods.quantity() : 0U;
				}
				return units;
			}

			void expectNothingLostOrDoubled(const char* when) {
				SCOPED_TRACE(when);
				EXPECT_EQ(everywhere("Berry"), 7U);
				EXPECT_EQ(everywhere("Stone"), 4U);
				EXPECT_EQ(everywhere("Axe"), 1U);
				EXPECT_EQ(everywhere("Backpack"), 1U);
				EXPECT_EQ(everywhere("Breastplate"), 1U);
				std::vector<EntityID> onTheirWay;
				for (const auto& [goods, at] : drops) {
					onTheirWay.insert(onTheirWay.end(), goods.uniqueItems().begin(), goods.uniqueItems().end());
				}
				const std::vector<std::string> faults = uniqueItemFaults(*world, onTheirWay);
				EXPECT_TRUE(faults.empty()) << ::testing::PrintToString(faults);
			}

			void expectDressedWithEverything() {
				EXPECT_EQ(inventoryOf(ada).worn.size(), 3U);
				EXPECT_EQ(inventoryOf(ada).getQuantity("Berry"), 7U);
				EXPECT_EQ(inventoryOf(ada).getQuantity("Stone"), 4U);
				EXPECT_EQ(whereIs(axe).holder, ada);
				EXPECT_EQ(reasonOf(armour), "guarding");
			}

			/// Ada on her way to bed with four stone in her pack, which she was carrying to `box` when she had to lie down.
			void haulPutDownForSleep() {
				world->registerSystem<StorageGoalSystem>();
				spend(*world, inventoryOf(ada).removeItem("Stone", 4));
				setNeed(ada, "energy", 100.0F);
				box = wardrobe({12.0F, 0.0F});
				world->getComponent<StorageConfiguration>(box)->setRule(
					StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 4}
				);
				land(makeGoods(*world, "Stone", 4), kLanding + glm::vec2{2.0F, 0.0F});
				remember(ada, {2.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
				ASSERT_TRUE(runUntil([&] {
					const Task& task = *world->getComponent<Task>(ada);
					return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.state == TaskState::Arrived;
				}));
				walking = true;
				ASSERT_TRUE(runUntil([&] {
					return (inventoryOf(ada).isHolding("Stone") || inventoryOf(ada).hasItem("Stone")) &&
						   world->getComponent<Task>(ada)->state == TaskState::Moving;
				}));
				if (inventoryOf(ada).isHolding("Stone")) {
					ASSERT_TRUE(inventoryOf(ada).addItem(inventoryOf(ada).putDown("Stone")).empty());
				}
				ASSERT_EQ(inventoryOf(ada).getQuantity("Stone"), 4U);
				setNeed(ada, "energy", 5.0F);
				ASSERT_TRUE(runUntil([&] { return world->getComponent<Task>(ada)->boundForSleep; }));
			}

			/// Two stone at (9, 3), which she knows of, wanted for `wantedFor` at (12, 0).
			void stoneWanted(WantedFor wantedFor) {
				const glm::vec2 at{12.0F, 0.0F};
				const EntityID	place = world->createEntity();
				setPosition(*world, place, kLanding + at);
				if (wantedFor == WantedFor::Craft) {
					world->registerSystem<CraftingGoalSystem>();
					assets::RecipeDef recipe;
					recipe.defName = recipe.label = "Recipe_Statue";
					recipe.inputs.push_back({"Stone", 0, 2});
					recipe.workAmount = 100000.0F;
					assets::RecipeRegistry::Get().registerTestRecipe(recipe);
					world->addComponent<WorkQueue>(place).addJob(recipe.defName, 1);
					world->addComponent<Inventory>(place, Inventory::createForStorage());
				} else {
					world->registerSystem<ConstructionSystem>();
					world->addComponent<Structure>(place, Structure{.kind = StructureKind::Foundation});
					StructureBlueprint site;
					site.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
					site.required = {{"Stone", 2}};
					world->addComponent<StructureBlueprint>(place, std::move(site));
				}
				land(makeGoods(*world, "Stone", 2), kLanding + glm::vec2{9.0F, 3.0F});
				remember(ada, {9.0F, 3.0F}, "Stone", assets::CapabilityType::Carryable);
			}

			void fillPack(PackIs packIs) {
				Inventory& inventory = inventoryOf(ada);
				spend(*world, inventory.removeItem("Stone", 4));
				if (packIs == PackIs::FullOfThings) {
					while (inventory.hasSpace()) {
						setOwner(*world, store(ada, "Axe"), ada);
					}
				} else if (packIs == PackIs::Heavy) {
					registerItem("Lead", assets::ItemCategory::RawMaterial, 2).itemProperties->massKg = 28.0F;
					addItem(inventory, "Lead", 1); // 35 kg with the berries
				}
			}

			EntityID box = kInvalidEntity;
			EntityID shirt = kInvalidEntity;
			EntityID armour = kInvalidEntity;
			EntityID pack = kInvalidEntity;
			EntityID axe = kInvalidEntity;
		};

		TEST_F(ToBedTest, PackAndArmourWaitBesideTheBedAndGoBackOnInTheMorning) {
			makeBed({5.0F, 0.0F});
			fallAsleep();
			EXPECT_EQ(wornItems(inventoryOf(ada)), std::vector<EntityID>{shirt});
			EXPECT_TRUE(inventoryOf(ada).items.empty());
			for (const EntityID item : {pack, armour}) {
				const ItemWhere where = whereIs(item);
				EXPECT_EQ(where.place, ItemPlace::Pile);
				EXPECT_LT(world::distanceMeters(world->getComponent<Location>(where.holder)->point, world->getComponent<Location>(ada)->point), 2.0);
				EXPECT_EQ(ownerOf(*world, item), ada);
			}
			EXPECT_EQ(whereIs(axe).holder, pack) << "still in the pack";
			expectNothingLostOrDoubled("asleep");

			wake();
			ASSERT_TRUE(runUntil([&] { return !inventoryOf(ada).items.empty(); }));
			EXPECT_NE(whereIs(armour).place, ItemPlace::Worn) << "the pack goes on first";
			ASSERT_TRUE(runUntilChanged(ada));
			expectDressedWithEverything();
			expectNothingLostOrDoubled("in the morning");
		}

		// The whole night at once, from the choice of a bed 5 m off to getting up: the flag that keeps her set-aside work
		// from counting never drops on the way.
		TEST_F(ToBedTest, SheIsBoundForSleepUntilSheWakes) {
			makeBed({5.0F, 0.0F});
			walking = true;
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "human/sleep"); }));
			EXPECT_TRUE(world->getComponent<Task>(ada)->boundForSleep) << "on the walk";
			walking = false;
			bool laidBy = false;
			int	 awake = 0;
			ASSERT_TRUE(runUntil([&] {
				laidBy = laidBy || performs(ada, "lay_gear_by");
				awake += world->getComponent<Task>(ada)->boundForSleep ? 0 : 1;
				return performs(ada, "human/sleep");
			}));
			EXPECT_TRUE(laidBy);
			EXPECT_EQ(awake, 0) << "taking her gear off, and between that and sleep";
			world->getComponent<Action>(ada)->elapsed = 28799.0F;
			ASSERT_TRUE(runUntil([&] { return !performs(ada, "human/sleep"); }, 200));
			EXPECT_FALSE(world->getComponent<Task>(ada)->boundForSleep);
		}

		TEST_F(ToBedTest, WithNoGearOnSheGoesStraightToSleep) {
			for (const EntityID item : {pack, armour}) {
				spend(*world, takeOff(*world, ada, item));
			}
			bool laidBy = false;
			ASSERT_TRUE(runUntil([&] {
				laidBy = laidBy || performs(ada, "lay_gear_by");
				return performs(ada, "human/sleep");
			}));
			EXPECT_FALSE(laidBy);
			EXPECT_EQ(inventoryOf(ada).getQuantity("Berry"), 7U) << "what she carries stays with her";
		}

		// Thirsty at night she goes as she is; still tired she goes back to bed; and in the morning it all goes on.
		TEST_F(ToBedTest, AfterAnInterruptedNightToo) {
			fallAsleep();
			setNeed(ada, "thirst", 5.0F);
			world->getComponent<Memory>(ada)->rememberWorldEntity(
				kLanding + glm::vec2{8.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId("Pond"),
				static_cast<uint16_t>(1U << static_cast<size_t>(assets::CapabilityType::Drinkable))
			);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "common/drink"); }));
			EXPECT_EQ(inventoryOf(ada).worn.size(), 1U);
			setNeed(ada, "energy", 20.0F);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/sleep"); }));
			expectNothingLostOrDoubled("asleep again");
			wake();
			ASSERT_TRUE(runUntilChanged(ada));
			expectDressedWithEverything();
		}

		// All her food is in the pack beside her: she eats out of it where it lies and goes back to bed, and it goes on in the
		// morning like the rest.
		TEST_F(ToBedTest, HungryAtNightSheEatsOutOfThePackWhereItLies) {
			makeBed({5.0F, 0.0F});
			fallAsleep();
			setNeed(ada, "hunger", 5.0F);
			bool dressed = false;
			ASSERT_TRUE(runUntil([&] {
				dressed = dressed || isRunning(ada, "human/put_on");
				return performs(ada, "human/eat");
			}));
			ASSERT_TRUE(runUntil([&] {
				dressed = dressed || isRunning(ada, "human/put_on");
				return performs(ada, "human/sleep");
			}));
			EXPECT_FALSE(dressed);
			EXPECT_GT(world->getComponent<NeedsComponent>(ada)->get("hunger").value, 30.0F);
			EXPECT_LT(everywhere("Berry"), 7U);
			EXPECT_EQ(whereIs(pack).place, ItemPlace::Pile);
			EXPECT_EQ(whereIs(axe).holder, pack);
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		TEST_F(ToBedTest, FoodNearerThanThePackIsEatenFirst) {
			fallAsleep();
			const world::WorldPoint bedside = world->getComponent<Location>(ada)->point;
			setPosition(*world, whereIs(pack).holder, bedside + glm::vec2{12.0F, 0.0F});
			land(makeGoods(*world, "Berry", 20), bedside + glm::vec2{2.0F, 0.0F});
			world->getComponent<Memory>(ada)->rememberWorldEntity(
				bedside + glm::vec2{2.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId("Berry"),
				static_cast<uint16_t>(1U << static_cast<size_t>(assets::CapabilityType::Carryable))
			);
			setNeed(ada, "hunger", 5.0F);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/eat"); }));
			uint32_t inPack = 0;
			forEachPlacedStack(*world, [&](const PlacedStack& stack) { inPack += stack.holder == pack && stack.defName == "Berry" ? stack.quantity : 0U; });
			EXPECT_EQ(inPack, 7U);
		}

		// Up in the morning a little hungry, with a tree to fell: the pack and the armour first, all the same.
		TEST_F(ToBedTest, UpHungryWithWorkWaitingSheDressesFirst) {
			fallAsleep();
			treeToChop(ada, {8.0F, 0.0F});
			setNeed(ada, "hunger", 41.0F);
			wake();
			ASSERT_TRUE(runUntil([&] {
				const Task& task = *world->getComponent<Task>(ada);
				return task.chain.active() && (task.chain.entryKind == ChainEntryKind::Work || task.chain.entryKind == ChainEntryKind::Need);
			}));
			expectDressedWithEverything();
		}

		// So is one who wakes tired still, with work that goes before more sleep.
		TEST_F(ToBedTest, UpTiredForWorkSheDressesFirst) {
			fallAsleep();
			treeToChop(ada, {8.0F, 0.0F});
			wake(25.0F);
			ASSERT_TRUE(runUntil([&] {
				const Task& task = *world->getComponent<Task>(ada);
				return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work;
			}));
			expectDressedWithEverything();
		}

		/// A night with stone wanted somewhere, by what it is wanted for and how full her pack is.
		class StoneWantedAtNightTest : public ToBedTest, public ::testing::WithParamInterface<std::tuple<ToBedTest::WantedFor, ToBedTest::PackIs>> {};

		// Asleep but not too tired for work. Room for the stone once she is dressed gets her up, and none leaves her in bed, whatever
		// room she has with the pack beside her: or she would dress, find none, and lie down again all night.
		TEST_P(StoneWantedAtNightTest, GetsHerUpOnlyIfThereIsRoomForItWithThePackOn) {
			const auto [wantedFor, packIs] = GetParam();
			world->registerSystem<NeedsDecaySystem>().setRates(testing::shippedEntries(), testing::shippedRowConditions());
			fillPack(packIs);
			makeBed({5.0F, 0.0F});
			setNeed(ada, "energy", 22.0F);
			fallAsleep();
			stoneWanted(wantedFor);
			world->getSystem<TimeSystem>().setSpeed(GameSpeed::VeryFast);
			const auto energy = [this] { return world->getComponent<NeedsComponent>(ada)->get("energy").value; };
			int		   lyingDown = 0;
			bool	   dressing = false;
			bool	   asleep = true;
			bool	   hauled = false;
			runUntil([&] {
				const bool now = performs(ada, "human/sleep");
				lyingDown += now && !asleep ? 1 : 0;
				asleep = now;
				dressing = dressing || isRunning(ada, "human/put_on");
				hauled = hauled || inventoryOf(ada).hasItem("Stone") || inventoryOf(ada).isHolding("Stone");
				return energy() > 35.0F;
			}, 6000);
			EXPECT_GT(energy(), 35.0F);
			if (packIs == PackIs::Roomy) {
				EXPECT_TRUE(hauled);
				EXPECT_LE(lyingDown, 2) << "for the haul, and for the building once the stone is in";
			} else {
				EXPECT_FALSE(dressing);
				EXPECT_EQ(lyingDown, 0);
			}
		}

		INSTANTIATE_TEST_SUITE_P(
			PackAndWork, StoneWantedAtNightTest,
			::testing::Combine(
				::testing::Values(ToBedTest::WantedFor::Craft, ToBedTest::WantedFor::BuildSite),
				::testing::Values(ToBedTest::PackIs::Roomy, ToBedTest::PackIs::FullOfThings, ToBedTest::PackIs::Heavy)
			)
		);

		// Tired and a little hungry, all her food in the pack and the bed nearer than a chair to eat it on: one night's sleep, not one bout after another.
		TEST_F(ToBedTest, TiredAndALittleHungrySheStaysInBed) {
			assets::AssetDefinition chair;
			chair.defName = "Chair";
			chair.capabilities.sittable = assets::SittableCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(chair));
			remember(ada, {13.0F, 0.0F}, "Chair", assets::CapabilityType::Sittable);
			makeBed({5.0F, 0.0F});
			fallAsleep();
			setNeed(ada, "hunger", 45.0F);
			wake(25.0F);
			int	 lyingDown = 0;
			bool asleep = false;
			runUntil([&] {
				const bool now = performs(ada, "human/sleep");
				lyingDown += now && !asleep ? 1 : 0;
				asleep = now;
				return false;
			}, 6000);
			EXPECT_GE(lyingDown, 1);
			EXPECT_LE(lyingDown, 2);
		}

		// A player's order waits while she eats from the pack, and is carried out after.
		TEST_F(ToBedTest, AMealFromThePackPutsAnOrderDownAndKeepsIt) {
			fallAsleep();
			ChainTarget there;
			there.identity = PointPlace{};
			there.position = kLanding + glm::vec2{10.0F, 0.0F};
			there.goal = there.position;
			ASSERT_EQ(ai->issueOrder(ada, testing::shippedEntries().findOrder("relieve_here"), there), AIDecisionSystem::OrderRefusal::None);
			walking = true;
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "relieve_at_target"); }));
			setNeed(ada, "hunger", 5.0F);
			ASSERT_TRUE(runUntil([&] { return !isRunning(ada, "relieve_at_target"); }));
			walking = false;
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/eat"); }));
			EXPECT_NE(world->getComponent<PlayerOrder>(ada), nullptr);
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "relieve_at_target"); }));
		}

		// Ben wants clothes, an axe, and stone in store, and sees it all lie there.
		TEST_F(ToBedTest, NobodyElseTakesThemMeanwhile) {
			world->registerSystem<StorageGoalSystem>();
			const EntityID box = wardrobe({9.0F, 0.0F});
			world->getComponent<StorageConfiguration>(box)->setRule(
				StorageRule{.defName = "Backpack", .category = assets::ItemCategory::Clothing, .minAmount = 2}
			);
			world->getComponent<StorageConfiguration>(box)->setRule(
				StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 4}
			);
			const EntityID ben = createColonist({3.0F, 0.0F});
			remember(ben, {9.0F, 0.0F}, "Wardrobe", assets::CapabilityType::Storage);
			fallAsleep();
			for (const EntityID item : {pack, armour}) {
				const auto& at = *world->getComponent<Location>(whereIs(item).holder);
				world->getComponent<Memory>(ben)->rememberWorldEntity(
					at.point, assets::AssetRegistry::Get().getDefNameId(world->getComponent<UniqueItem>(item)->defName),
					static_cast<uint16_t>(1U << static_cast<size_t>(assets::CapabilityType::Carryable))
				);
			}
			land(makeGoods(*world, "Stone", 4), kLanding + glm::vec2{3.0F, 1.0F});
			remember(ben, {3.0F, 1.0F}, "Stone", assets::CapabilityType::Carryable);
			ASSERT_TRUE(runUntil([&] { return inventoryOf(box).getQuantity("Stone") == 4; })) << "Ben is hauling";
			runUntil([] { return false; }, 1500);
			EXPECT_EQ(whereIs(pack).place, ItemPlace::Pile);
			EXPECT_EQ(whereIs(armour).place, ItemPlace::Pile);
			EXPECT_EQ(inventoryOf(box).items.size(), 1U) << "only the loose stone";
			EXPECT_TRUE(performs(ada, "human/sleep"));
			EXPECT_EQ(everywhere("Berry"), 7U);
			EXPECT_EQ(everywhere("Stone"), 8U);
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		// Nobody but her finds what is in it: not the food, however hungry, nor the axe with a tree to fell. She has an axe, and
		// the storage panel and the item lists count it hers.
		TEST_F(ToBedTest, OnlySheIsFedAndEquippedFromIt) {
			const_cast<assets::AssetDefinition*>(assets::AssetRegistry::Get().getDefinition("Axe"))->toolType = "Axe";
			const EntityID ben = createColonist({3.0F, 0.0F});
			fallAsleep();
			const auto& at = *world->getComponent<Location>(whereIs(pack).holder);
			world->getComponent<Memory>(ben)->rememberWorldEntity(
				at.point, assets::AssetRegistry::Get().getDefNameId("Backpack"), static_cast<uint16_t>(1U << static_cast<size_t>(assets::CapabilityType::Carryable))
			);
			treeToChop(ben, {8.0F, 0.0F}, "Axe");
			setNeed(ben, "hunger", 5.0F);
			runFrames(1500);
			EXPECT_TRUE(performs(ada, "human/sleep"));
			EXPECT_EQ(whereIs(axe).holder, pack);
			EXPECT_EQ(everywhere("Berry"), 7U);
			EXPECT_LE(world->getComponent<NeedsComponent>(ben)->get("hunger").value, 5.0F);
			ObtainableTools tools(*world, assets::AssetRegistry::Get());
			EXPECT_TRUE(tools.hasOwn("Axe", ada));
			EXPECT_FALSE(tools.couldHave("Axe", ben, *world->getComponent<Memory>(ben)));
			EXPECT_EQ(
				ownersOfEveryKnown(*world, assets::AssetRegistry::Get(), assets::AssetRegistry::Get().getDefNameId("Axe")), std::vector<EntityID>{ada}
			);
		}

		// Sleeping in on a bad day she lays them by the same way.
		TEST_F(ToBedTest, SleepingInSheLaysThemByToo) {
			makeBed({5.0F, 0.0F});
			setNeed(ada, "energy", 100.0F);
			ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(testing::repoHuman(), "mood.xml"));
			world->registerSystem<ThoughtSystem>(testing::shippedThoughtTypes(), kSeed);
			world->addComponent<Mood>(ada, Mood{});
			ASSERT_EQ(ai->startEpisode(ada, "human/oversleep", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/lie_in") && drops.empty(); }));
			EXPECT_EQ(whereIs(pack).place, ItemPlace::Pile);
			EXPECT_EQ(whereIs(armour).place, ItemPlace::Pile);
			expectNothingLostOrDoubled("sleeping in");
			world->getComponent<Action>(ada)->elapsed = 14399.0F;
			EXPECT_TRUE(runUntilChanged(ada));
			expectDressedWithEverything();
		}

		TEST_F(ToBedTest, ThePackOutlivesTheBedAndAHeapOfOtherGoodsAndIsFoundFromAnotherBed) {
			const EntityID bed = makeBed({5.0F, 0.0F});
			fallAsleep();
			const world::WorldPoint beside = world->getComponent<Location>(whereIs(pack).holder)->point;
			for (int heap = 0; heap < 6; ++heap) {
				land(makeGoods(*world, "Berry", 20), beside);
			}
			world->destroyEntity(bed);
			world->getComponent<Memory>(ada)->forgetWorldEntity(kLanding + glm::vec2{5.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId("Bed"));
			makeBed({-12.0F, 0.0F});
			tire();
			ASSERT_TRUE(runUntil([&] {
				return performs(ada, "human/sleep") && world::distanceMeters(world->getComponent<Location>(ada)->point, kLanding + glm::vec2{-12.0F, 0.0F}) < 2.0;
			}));
			EXPECT_EQ(whereIs(pack).place, ItemPlace::Pile) << "it waits where she left it";
			EXPECT_EQ(whereIs(axe).holder, pack);
			wake();
			ASSERT_TRUE(runUntilChanged(ada));
			expectDressedWithEverything();
			EXPECT_EQ(everywhere("Berry"), 127U);
		}

		// Stone on its way into store when she had to lie down stays on her, so the haul is still hers and goes on in the
		// morning, after the pack.
		TEST_F(ToBedTest, TheGoodsOfWorkSheWillGoBackToStayWithHer) {
			ASSERT_NO_FATAL_FAILURE(haulPutDownForSleep());
			walking = false;
			fallAsleep();
			ASSERT_TRUE(world->getComponent<Task>(ada)->suspended.has_value());
			EXPECT_EQ(inventoryOf(ada).getQuantity("Stone"), 4U);
			EXPECT_EQ(inventoryOf(ada).getQuantity("Berry"), 0U) << "in the pack";
			setNeed(ada, "energy", 100.0F);
			world->getComponent<Action>(ada)->elapsed = 28799.0F;
			ASSERT_TRUE(runUntil([&] { return inventoryOf(box).getQuantity("Stone") == 4; }));
			EXPECT_FALSE(isChanging(*world, ada)) << "dressed first";
			expectNothingLostOrDoubled("the haul done");
		}

		// Her bed goes while she is on her way to it: the haul she put down for sleep is hers again, and she finishes it.
		TEST_F(ToBedTest, WorkPutDownForSleepGoesOnWhenTheBedGoes) {
			makeBed({5.0F, 0.0F});
			ASSERT_NO_FATAL_FAILURE(haulPutDownForSleep());
			ASSERT_TRUE(world->getComponent<Task>(ada)->suspended.has_value());
			setNeed(ada, "energy", 100.0F);
			world->getComponent<Memory>(ada)->forgetWorldEntity(kLanding + glm::vec2{5.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId("Bed"));
			walking = false;
			ASSERT_TRUE(runUntil([&] { return inventoryOf(box).getQuantity("Stone") == 4; }));
			expectNothingLostOrDoubled("the haul done");
		}

		/// ToBedTest with beds that stand in the world, where whose they are is read.
		class ToWhoseBedTest : public ToBedTest {
		  protected:
			void SetUp() override {
				ToBedTest::SetUp();
				ground.meshUnder(*world, *ai);
				world->registerSystem<PlacedItemSystem>();
			}

			OpenGround ground;
		};

		// Whoever's the bed is, the gear comes off beside it and goes on again in the morning, and she comes to own the shared one.
		TEST_F(ToWhoseBedTest, InHerOwnBedOrACommunalOneTheGearWaitsBesideIt) {
			const EntityID bed = makeBed({5.0F, 0.0F});
			for (const bool communal : {false, true}) {
				SCOPED_TRACE(communal ? "communal" : "shared, then hers");
				if (communal) {
					setCommunal(*world, bed);
				}
				tire();
				fallAsleep();
				EXPECT_EQ(ownerOf(*world, bed), communal ? kInvalidEntity : ada);
				EXPECT_LT(
					world::distanceMeters(world->getComponent<Location>(whereIs(pack).holder)->point, world->getComponent<Location>(bed)->point), 3.0
				);
				wake();
				ASSERT_TRUE(runUntilChanged(ada));
				expectDressedWithEverything();
				expectNothingLostOrDoubled("in the morning");
			}
		}

		// Given to Bo the moment her gear is off, with no decision left before she would lie down, it is his: she sleeps elsewhere, and her gear is still hers.
		TEST_F(ToWhoseBedTest, HerBedGivenAwayAsSheLaysHerGearBySheSleepsElsewhere) {
			const EntityID bed = makeBed({5.0F, 0.0F});
			const EntityID other = makeBed({12.0F, 0.0F});
			const EntityID bo = createColonist({30.0F, 0.0F});
			setOwner(*world, bed, ada);
			ASSERT_TRUE(runUntil([&] { return whereIs(pack).holder != ada; }));
			ASSERT_FALSE(performs(ada, "human/sleep"));
			setOwner(*world, bed, bo);
			fallAsleep();
			EXPECT_EQ(ownerOf(*world, bed), bo);
			EXPECT_EQ(ownerOf(*world, other), ada);
			EXPECT_LT(world::distanceMeters(world->getComponent<Location>(ada)->point, world->getComponent<Location>(other)->point), 2.0);
			wake();
			ASSERT_TRUE(runUntilChanged(ada));
			expectDressedWithEverything();
			expectNothingLostOrDoubled("in the morning");
		}

		// With no other bed she lies on the ground beside it, not on it as if it were ground, and nothing is laid by twice.
		TEST_F(ToWhoseBedTest, HerOnlyBedGivenAwayAsSheLaysHerGearBySheLiesBesideIt) {
			const EntityID bed = makeBed({5.0F, 0.0F});
			const EntityID bo = createColonist({30.0F, 0.0F});
			setOwner(*world, bed, ada);
			ASSERT_TRUE(runUntil([&] { return whereIs(pack).holder != ada; }));
			ASSERT_FALSE(performs(ada, "human/sleep"));
			setOwner(*world, bed, bo);
			fallAsleep();
			const PlacedItemIndex::Entry& placed = *world->getSystem<PlacedItemSystem>().items().find(bed);
			EXPECT_GE(metersFromItem(placed, world->getComponent<Location>(ada)->point), 0.94F);
			EXPECT_LE(metersFromItem(placed, world->getComponent<Location>(ada)->point), 2.0F);
			EXPECT_EQ(ownerOf(*world, bed), bo);
			wake();
			ASSERT_TRUE(runUntilChanged(ada));
			expectDressedWithEverything();
			expectNothingLostOrDoubled("in the morning");
		}

		// Whose the bed is says nothing of what was dropped in the middle of it.
		TEST_F(ToWhoseBedTest, SheTakesTrousersLyingInTheMiddleOfSomebodysBed) {
			const EntityID bed = makeBed({5.0F, 0.0F});
			setOwner(*world, bed, createColonist({30.0F, 0.0F}));
			wake();
			const EntityID trousers = lying("Trousers", {5.0F, 0.0F});
			remember(ada, {5.0F, 0.0F}, "Trousers", assets::CapabilityType::Carryable);
			tellAda({on(trousers)});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(trousers).holder, ada);
			EXPECT_EQ(whereIs(trousers).place, ItemPlace::Worn);
		}

		// Whoever finds the pack finds what was in it, beside it, once.
		TEST_F(ToBedTest, HerDeathLeavesThePackAndItsContentsToEverybody) {
			fallAsleep();
			world->destroyEntity(ada);
			ASSERT_TRUE(runUntil([&] { return whereIs(axe).place == ItemPlace::Pile; }, 10));
			expectNothingLostOrDoubled("she is dead");
			EXPECT_EQ(ownerOf(*world, pack), kInvalidEntity);
			EXPECT_EQ(ownerOf(*world, axe), kInvalidEntity);
		}

		TEST_F(ToBedTest, LeavingTheColonyWithoutItSharesItAndItsContents) {
			fallAsleep();
			leaveColony(*world, ada);
			ASSERT_TRUE(runUntil([&] { return whereIs(axe).place == ItemPlace::Pile; }, 10));
			expectNothingLostOrDoubled("she has left");
			EXPECT_EQ(ownerOf(*world, pack), kInvalidEntity);
		}

		// Hers no longer, the pack stays where it is, its contents beside it, and she doesn't go for it.
		TEST_F(ToBedTest, GivenAwayAtNightItLeavesItsContentsToHer) {
			fallAsleep();
			setOwner(*world, pack, createColonist({20.0F, 0.0F}));
			wake();
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(wornItems(inventoryOf(ada)).size(), 2U);
			EXPECT_EQ(whereIs(pack).place, ItemPlace::Pile);
			EXPECT_EQ(ownerOf(*world, axe), ada);
			expectNothingLostOrDoubled("it is somebody else's");
		}

		// What is in the pack ends with it, as with any holder.
		TEST_F(ToBedTest, ADestroyedPackLeavesNoItemBehind) {
			fallAsleep();
			world->destroyEntity(whereIs(pack).holder);
			EXPECT_FALSE(world->isAlive(axe));
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
			wake();
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(armour).place, ItemPlace::Worn);
		}

		// Told at night what to wear by day: first what she took off, then the new, and the old pack is put away empty.
		TEST_F(ToBedTest, AChangeOrderedWhileSheSleepsWaitsForTheMorning) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID fresh = store(box, "Backpack");
			fallAsleep();
			tellAda({on(fresh), on(armour, "raid")});
			runUntil([] { return false; }, 200);
			EXPECT_TRUE(performs(ada, "human/sleep"));
			wake();
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(fresh).place, ItemPlace::Worn);
			EXPECT_EQ(whereIs(pack).holder, box);
			EXPECT_EQ(reasonOf(armour), "raid");
			EXPECT_EQ(inventoryOf(ada).getQuantity("Stone"), 4U);
			EXPECT_EQ(everywhere("Berry"), 7U);
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		// ===== Ten days =====

		// Three colonists with packs and armour live ten days of needs, work, orders, and changes of clothes, now and then with a
		// need that comes on suddenly. No item is lost or doubled, nobody works without what they laid by for the night, and
		// nobody gets up only to dress and lie down again.
		TEST_F(DressingTest, TenDaysOfNightsWorkAndOrders) {
			registerItem("Axe", assets::ItemCategory::Tool, 1).toolType = "Axe";
			registerItem("Keepsake", assets::ItemCategory::RawMaterial, 1).itemProperties->massKg = 6.0F;
			registerItem("Stone", assets::ItemCategory::RawMaterial, 20).itemProperties->massKg = 12.0F;
			registerItem("Berry", assets::ItemCategory::Food, 20).itemProperties->massKg = 0.01F;
			assets::AssetDefinition bedDef;
			bedDef.defName = "Bed";
			bedDef.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(bedDef));
			assets::AssetDefinition pondDef;
			pondDef.defName = "Pond";
			pondDef.capabilities.drinkable = assets::DrinkableCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(pondDef));
			world->registerSystem<StorageGoalSystem>();
			world->registerSystem<CraftingGoalSystem>();
			world->registerSystem<NeedsDecaySystem>().setRates(testing::shippedEntries(), testing::shippedRowConditions());
			auto& clock = world->getSystem<TimeSystem>();
			clock.setSpeed(GameSpeed::VeryFast);

			struct Settler {
				EntityID			  id = kInvalidEntity;
				std::vector<EntityID> shirts;
				std::ptrdiff_t		  laidBy = 0;
				int					  lyingDown = 0;
				/// Since they last laid their gear by they have put something on, and done anything else.
				bool dressed = false;
				bool busy = false;
			};
			std::array<Settler, 3> settlers;
			settlers[0].id = ada;
			settlers[1].id = createColonist({4.0F, 0.0F});
			settlers[2].id = createColonist({8.0F, 0.0F});
			const EntityID box = wardrobe({10.0F, 4.0F}, 40);
			world->getComponent<StorageConfiguration>(box)->setRule(
				StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 400}
			);
			for (Settler& settler : settlers) {
				for (float at : {0.0F, 6.0F, 12.0F}) {
					remember(settler.id, {at, -8.0F}, "Bed", assets::CapabilityType::Sleepable);
				}
				remember(settler.id, {-10.0F, 5.0F}, "Pond", assets::CapabilityType::Drinkable);
				remember(settler.id, {10.0F, 4.0F}, "Wardrobe", assets::CapabilityType::Storage);
				wearing(settler.id, "Backpack");
				wearing(settler.id, "Breastplate");
				settler.shirts = {wearing(settler.id, "Shirt"), store(settler.id, "Shirt")};
				setOwner(*world, settler.shirts[1], settler.id);
				setOwner(*world, store(settler.id, "Axe"), settler.id);
				addItem(inventoryOf(settler.id), "Berry", 40);
			}
			// One has a pack too full and heavy for any stone, and a station near by wants more of it than they ever bring.
			while (inventoryOf(settlers[2].id).hasSpace()) {
				setOwner(*world, store(settlers[2].id, "Keepsake"), settlers[2].id);
			}
			assets::RecipeDef statue;
			statue.defName = statue.label = "Recipe_Statue";
			statue.inputs.push_back({"Stone", 0, 20000});
			assets::RecipeRegistry::Get().registerTestRecipe(statue);
			const EntityID station = world->createEntity();
			setPosition(*world, station, kLanding + glm::vec2{4.0F, 10.0F});
			world->addComponent<WorkQueue>(station).addJob(statue.defName, 1);
			world->addComponent<Inventory>(station, Inventory::createForStorage());
			inventoryOf(station).maxCapacity = 1000;
			for (float at : {0.0F, 6.0F, 12.0F}) {
				const EntityID bed = world->createEntity();
				setPosition(*world, bed, kLanding + glm::vec2{at, -8.0F});
				world->addComponent<Appearance>(bed, Appearance{"Bed"});
			}
			std::vector<std::pair<EntityID, EntityID>> owners;
			world->visitEach<UniqueItem>([&](EntityID item, const UniqueItem&) {
				owners.emplace_back(item, ownerOf(*world, item));
				return true;
			});
			ASSERT_GT(owners.size(), 15U);

			const uint32_t					stoneId = assets::AssetRegistry::Get().getDefNameId("Stone");
			std::vector<world::WorldPoint> stones;
			std::mt19937					random(1601);
			const auto	 oneIn = [&random](uint32_t count) { return random() % count == 0; };
			int			 worked = 0;
			int			 changes = 0;
			int			 orders = 0;
			auto		 day = clock.clockTime().day;
			const auto	 lastDay = day + 10;
			for (int frame = 0; day < lastDay; ++frame) {
				SCOPED_TRACE("frame " + std::to_string(frame) + ", day " + std::to_string(day));
				ASSERT_LT(frame, 40000);
				world->update(0.1F); // a game minute
				// Everybody sees the loose stone land, and sees it gone.
				for (auto& [goods, at] : std::exchange(drops, {})) {
					const bool				stone = goods.defName() == "Stone";
					const world::WorldPoint point = at;
					land(std::move(goods), at);
					if (stone) {
						stones.push_back(point);
						for (const Settler& settler : settlers) {
							world->getComponent<Memory>(settler.id)->rememberWorldEntity(
								point, stoneId, static_cast<uint16_t>(1U << static_cast<size_t>(assets::CapabilityType::Carryable))
							);
						}
					}
				}
				std::erase_if(stones, [&](world::WorldPoint point) {
					for (auto [pile, stack, at] : world->view<ResourceStack, Location>()) {
						if (at.point == point) {
							return false;
						}
					}
					for (const Settler& settler : settlers) {
						world->getComponent<Memory>(settler.id)->forgetWorldEntity(point, stoneId);
					}
					return true;
				});
				for (auto [entity, task, position] : world->view<Task, Location>()) {
					if (task.state == TaskState::Moving && oneIn(4)) {
						setPosition(*world, entity, task.targetPosition);
						task.state = TaskState::Arrived;
					}
				}
				for (Settler& settler : settlers) {
					const Task&	  task = *world->getComponent<Task>(settler.id);
					const auto*	  change = world->getComponent<ClothesChange>(settler.id);
					const auto	  laidBy = change != nullptr ? std::ranges::count_if(change->steps, &ClothesStep::laidBy) : 0;
					const ChainEntryKind at = task.chain.active() ? task.chain.entryKind : ChainEntryKind::None;
					settler.dressed = settler.dressed || at == ChainEntryKind::Change;
					settler.busy = settler.busy || at == ChainEntryKind::Work || at == ChainEntryKind::Order || (at == ChainEntryKind::Need && !task.boundForSleep);
					if (laidBy > settler.laidBy) {
						++settler.lyingDown;
						EXPECT_FALSE(settler.dressed && !settler.busy) << "up only to dress and undress";
						settler.dressed = settler.busy = false;
					}
					settler.laidBy = laidBy;
					if (task.chain.active() && task.chain.entryKind == ChainEntryKind::Work) {
						++worked;
						ASSERT_EQ(laidBy, 0) << "at work without their gear";
					}
					if (oneIn(700)) {
						constexpr std::array<const char*, 3> kNeeds = {"hunger", "thirst", "energy"};
						const char*							 need = kNeeds[random() % kNeeds.size()];
						const auto							 level = static_cast<float>(5U + random() % 45U);
						settler.busy = true;
						setNeed(settler.id, need, std::min(world->getComponent<NeedsComponent>(settler.id)->get(need).value, level));
					}
					if (oneIn(400)) {
						const EntityID shirt = settler.shirts[random() % 2];
						const bool	   puttingOn = !oneIn(4);
						const bool	   takingBack = oneIn(5);
						const std::vector<ClothesStep> steps = takingBack ? std::vector<ClothesStep>{} : std::vector<ClothesStep>{puttingOn ? on(shirt) : off(shirt)};
						EXPECT_TRUE(changeClothes(*world, settler.id, steps).empty());
						++changes;
					}
					if (oneIn(900)) {
						ChainTarget there;
						there.identity = PointPlace{};
						there.position = kLanding + glm::vec2{-4.0F, 6.0F};
						there.goal = there.position;
						orders += ai->issueOrder(settler.id, testing::shippedEntries().findOrder("relieve_here"), there) == AIDecisionSystem::OrderRefusal::None ? 1 : 0;
					}
				}
				if (oneIn(150)) {
					const glm::vec2 at{static_cast<float>(random() % 20U), 12.0F};
					for (const Settler& settler : settlers) {
						treeToChop(settler.id, at, "Axe");
					}
				}
				if (oneIn(300)) {
					drops.emplace_back(makeGoods(*world, "Stone", 20), kLanding + glm::vec2{static_cast<float>(random() % 20U), 6.0F});
				}
				if (const auto today = clock.clockTime().day; today != day) {
					day = today;
					for (Settler& settler : settlers) {
						spend(*world, inventoryOf(settler.id).addItem(makeGoods(*world, "Berry", 20)));
					}
				}
				std::vector<EntityID> onTheirWay;
				for (const auto& [goods, at] : drops) {
					onTheirWay.insert(onTheirWay.end(), goods.uniqueItems().begin(), goods.uniqueItems().end());
				}
				const std::vector<std::string> faults = uniqueItemFaults(*world, onTheirWay);
				ASSERT_TRUE(faults.empty()) << ::testing::PrintToString(faults);
			}
			std::size_t items = 0;
			world->visitEach<UniqueItem>([&items](EntityID, const UniqueItem&) { return ++items > 0; });
			EXPECT_EQ(items, owners.size());
			for (const auto& [item, owner] : owners) {
				EXPECT_TRUE(world->isAlive(item));
				EXPECT_EQ(ownerOf(*world, item), owner);
			}
			EXPECT_GT(worked, 100);
			EXPECT_GT(changes, 50);
			EXPECT_GT(orders, 10);
			// A need or a job gets them up at night whatever they wear: a few times a day, over all of them.
			int lyingDown = 0;
			for (const Settler& settler : settlers) {
				lyingDown += settler.lyingDown;
			}
			EXPECT_LE(lyingDown, 4 * 30);
		}

	} // namespace

} // namespace ecs
