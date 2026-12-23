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
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/PlayerOrder.h"
#include "../components/ResourceStack.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Task.h"
#include "../components/UniqueItem.h"
#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "BuildGoalSystem.h"
#include "ChainWiring.test.h"
#include "ShippedPriorityConfig.test.h"
#include "StorageGoalSystem.h"
#include "TimeSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <assets/figure/FigureDef.h>

#include "../ItemCounts.test.h"

#include <ecs/LandingPoints.test.h>
#include <ecs/TestPlanetClock.test.h>

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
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
				// The drops land at the end of the frame, as the game's do.
				const auto drop = [this](Goods goods, world::WorldPoint at, world::WorldPoint) { drops.emplace_back(std::move(goods), at); };
				ai->setDropResourceCallback(drop);
				actions->setDropResourceCallback(drop);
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
				makeLoosePile(*world, pile, at, std::move(goods));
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

		TEST_F(DressingTest, ACoatTakenOffWithNothingInItsPlaceStaysOnHer) {
			wardrobe({6.0F, 0.0F});
			const EntityID coat = wearing(ada, "Coat");
			tellAda({off(coat)});
			ASSERT_TRUE(runUntilChanged(ada));
			EXPECT_EQ(whereIs(coat).holder, ada);
			EXPECT_EQ(whereIs(coat).place, ItemPlace::Pack);
			EXPECT_EQ(ownerOf(*world, coat), ada);
		}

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

	} // namespace

} // namespace ecs
