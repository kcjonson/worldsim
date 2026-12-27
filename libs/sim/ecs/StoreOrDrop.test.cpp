#include "StoreOrDrop.h"

#include "EntityPosition.h"
#include "FoodServices.h"
#include "InventoryMass.h"
#include "Ownership.h"
#include "UniqueItems.h"
#include "WhereItGoes.h"
#include "World.h"
#include "components/Colonist.h"
#include "components/Inventory.h"
#include "components/Owner.h"
#include "components/StorageConfiguration.h"
#include "components/Transform.h"
#include "components/Task.h"
#include "components/UniqueItem.h"
#include "components/WorkQueue.h"
#include "systems/NavigationSystem.h"

#include "assets/AssetRegistry.h"
#include "assets/ConstructionRegistry.h"
#include "assets/figure/FigureDef.h"

#include "ItemCounts.test.h"

#include <gtest/gtest.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <ecs/LandingPoints.test.h>
#include <test-support/RepoRoot.h>

#include <memory>
#include <utility>
#include <vector>

using ecs::test::fromLanding;
using ecs::test::kLanding;

using namespace ecs;

namespace {

	class StoreOrDropTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::AssetDefinition wood;
			wood.defName = "Wood";
			wood.label = "Wood";
			wood.handsRequired = 2;
			wood.category = assets::ItemCategory::RawMaterial;
			wood.itemProperties = assets::ItemProperties{};
			wood.itemProperties->stackSize = 40;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(wood));
		}

		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		EntityID createStorageContainer(glm::vec2 position) {
			const EntityID container = world.createEntity();
			ecs::setPosition(world, container, kLanding + position);
			Inventory store;
			store.maxCapacity = 4;
			world.addComponent<Inventory>(container, std::move(store));
			world.addComponent<StorageConfiguration>(container, StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));
			return container;
		}

		World world;
	};

} // namespace

// A configured max below the physical room is what the storage container takes; a category it doesn't accept is 0.
TEST_F(StoreOrDropTest, StorageRoomForClampsToConfiguredMax) {
	StorageConfiguration config;
	config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .maxAmount = 10});
	Inventory store;
	store.maxCapacity = 2;
	addItem(store, "Wood", 3);
	ASSERT_EQ(store.addableCount("Wood"), 77U) << "37 left in the stack + one free slot of 40";

	EXPECT_EQ(storageRoomFor(world, config, store, "Wood", assets::ItemCategory::RawMaterial), 7U);
	EXPECT_EQ(storageRoomFor(world, config, store, "Wood", assets::ItemCategory::Food), 0U);

	config = StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial});
	EXPECT_EQ(storageRoomFor(world, config, store, "Wood", assets::ItemCategory::RawMaterial), 77U);
	config.refuseItem("Wood", assets::ItemCategory::RawMaterial);
	EXPECT_EQ(storageRoomFor(world, config, store, "Wood", assets::ItemCategory::RawMaterial), 0U) << "ruled out by name";
}

// A crafting station in reach only takes its recipe's bill, so store-first passes it for the storage container.
TEST_F(StoreOrDropTest, SkipsCraftingStationInReach) {
	const EntityID station = createStorageContainer({0.3F, 0.0F});
	world.addComponent<WorkQueue>(station, WorkQueue{});
	const EntityID container = createStorageContainer({1.2F, 0.0F});

	int		 dropCalls = 0;
	uint32_t stored = storeOrDrop(
		world, GoodsForTest::of("Wood", 5), fromLanding(0.0F, 0.0F),
		countedDrops([&](const std::string&, world::WorldPoint, uint32_t, world::WorldPoint) { ++dropCalls; })
	);

	EXPECT_EQ(stored, 5U);
	EXPECT_EQ(world.getComponent<Inventory>(station)->getQuantity("Wood"), 0U);
	EXPECT_EQ(world.getComponent<Inventory>(container)->getQuantity("Wood"), 5U);
	EXPECT_EQ(dropCalls, 0);
}

// Reach is an arm's: past a built wall it takes a door's gap, and a wall only planned stops nothing.
TEST_F(StoreOrDropTest, ABuiltWallStopsTheReachButForItsDoor) {
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld topology;
	const auto						wall = topology.commitSegment(
		 construction::test::landingFrame(), {500, -3000}, {500, 3000}, "Wood", "Standard", construction::kInvalidFoundation, topology.version()
	 );
	ASSERT_TRUE(wall.ok());
	const construction::OpeningId door = topology.addOpening(wall.id, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(door, construction::kInvalidOpening);
	world.registerSystem<NavigationSystem>().setConstructionWorld(&topology);

	const auto storedIn = [&](glm::vec2 box, glm::vec2 from) {
		const EntityID container = createStorageContainer(box);
		const uint32_t stored = storeOrDrop(
			world, GoodsForTest::of("Wood", 5), kLanding + from, countedDrops([](const std::string&, world::WorldPoint, uint32_t, world::WorldPoint) {})
		);
		world.destroyEntity(container);
		return stored;
	};
	constexpr glm::vec2 kBesideTheWall{0.0F, 2.0F};
	constexpr glm::vec2 kPastTheWall{1.0F, 2.0F};
	EXPECT_EQ(storedIn(kPastTheWall, kBesideTheWall), 5U) << "the wall is only planned";
	ASSERT_TRUE(topology.setSegmentState(wall.id, construction::FoundationState::Built));
	EXPECT_EQ(storedIn(kPastTheWall, kBesideTheWall), 0U);
	EXPECT_EQ(storedIn({-1.0F, 2.0F}, kBesideTheWall), 5U) << "on his own side";
	EXPECT_EQ(storedIn({1.0F, 0.0F}, {0.0F, 0.0F}), 0U) << "the door is only planned";
	ASSERT_TRUE(topology.setOpeningState(door, construction::FoundationState::Built));
	EXPECT_EQ(storedIn({1.0F, 0.0F}, {0.0F, 0.0F}), 5U) << "through the door";
	EXPECT_EQ(storedIn({0.5F, 0.0F}, {0.0F, 0.0F}), 5U) << "in the doorway";
	assets::ConstructionRegistry::Get().clear();
}

namespace {

	/// A colonist with a full belt and pack and their own coat in hand, beside a box that takes anything.
	class OwnClothesTest : public StoreOrDropTest {
	  protected:
		void SetUp() override {
			StoreOrDropTest::SetUp();
			registerItem("Coat", 1, 1, assets::ItemCategory::Clothing).garment = std::make_shared<assets::GarmentDef>();
			registerItem("Axe", 1, 1, assets::ItemCategory::Tool);
			registerItem("Stick", 20, 1, assets::ItemCategory::RawMaterial);
			registerItem("Berry", 20, 1, assets::ItemCategory::Food).itemProperties->edible = assets::EdibleCapability{};
			followDestroyedHoldersAndOwners(world);
			colonist = world.createEntity();
			world.addComponent<Colonist>(colonist, Colonist{"Ada"});
			world.addComponent<Inventory>(colonist, Inventory::createForColonist());
			box = createStorageContainer({0.5F, 0.0F});
			for (std::optional<ItemStack>& slot : held().belt) {
				slot = stackOf(world, "Axe");
			}
			held().rightHand = stackOf(world, "Coat");
			coat = held().rightHand->uniqueItem;
			setOwner(world, coat, colonist);
		}

		static assets::AssetDefinition& registerItem(const char* name, uint32_t stackSize, uint8_t hands, assets::ItemCategory category) {
			assets::AssetDefinition definition;
			definition.defName = name;
			definition.handsRequired = hands;
			definition.category = category;
			definition.itemProperties = assets::ItemProperties{};
			definition.itemProperties->stackSize = stackSize;
			definition.itemProperties->massKg = 1.0F;
			auto& registry = assets::AssetRegistry::Get();
			registry.registerTestDefinition(std::move(definition));
			return const_cast<assets::AssetDefinition&>(*registry.getDefinition(name));
		}

		Inventory& held() { return *world.getComponent<Inventory>(colonist); }

		/// What an armful does to the hands.
		void freeHands() {
			stowHeldOneHandItemsToFreeHands(held(), assets::AssetRegistry::Get(), [this](Goods goods) {
				storeOrDropHeld(world, held(), std::move(goods), fromLanding(0.0F, 0.0F), countedDrops([this](const std::string& name, world::WorldPoint, uint32_t, world::WorldPoint) {
									dropped.push_back(name);
								}));
			});
		}

		EntityID				 colonist = kInvalidEntity;
		EntityID				 box = kInvalidEntity;
		EntityID				 coat = kInvalidEntity;
		std::vector<std::string> dropped;
	};

} // namespace

// The sticks go to the box in its place, though the pack is over its weight too, and the food stays.
TEST_F(OwnClothesTest, ACountedStackMakesWayForTheirCoat) {
	held().maxCapacity = 2;
	held().carryCapacityKg = 5.0F;
	held().items = {{"Stick", 20}, {"Berry", 3}};
	freeHands();
	EXPECT_TRUE(held().hasHandsFree(2));
	EXPECT_EQ(held().getQuantity("Coat"), 1U);
	EXPECT_EQ(held().getQuantity("Berry"), 3U);
	EXPECT_EQ(world.getComponent<Inventory>(box)->getQuantity("Stick"), 20U);
	EXPECT_TRUE(dropped.empty());
	EXPECT_EQ(ownerOf(world, coat), colonist);
	EXPECT_TRUE(uniqueItemFaults(world).empty());
}

// Their own axe keeps its place on them the same way; a shared one, or one no stack can make way
// for, goes to the ground.
TEST_F(OwnClothesTest, ACountedStackMakesWayForTheirOwnAxe) {
	for (const bool own : {true, false}) {
		for (const bool stackInPack : {true, false}) {
			SCOPED_TRACE(std::string(own ? "own" : "shared") + (stackInPack ? ", sticks in the pack" : ", a shirt in the pack"));
			dropped.clear();
			held().rightHand.reset();
			held().leftHand = stackOf(world, "Axe");
			const EntityID axe = held().leftHand->uniqueItem;
			setOwner(world, axe, own ? colonist : kInvalidEntity);
			held().maxCapacity = 1;
			held().items = {stackInPack ? ItemStack{"Stick", 1} : stackOf(world, "Coat")};
			freeHands();
			EXPECT_TRUE(held().hasHandsFree(2));
			EXPECT_EQ(holdsItem(held(), axe), own && stackInPack);
			EXPECT_EQ(held().getQuantity("Stick"), !own && stackInPack ? 1U : 0U);
			EXPECT_EQ(std::ranges::count(dropped, "Axe"), own && stackInPack ? 0 : 1);
		}
	}
}

// With nothing that can make way the coat stays in the hand, and no armful is offered to lift.
TEST_F(OwnClothesTest, WithNoRoomTheirCoatStaysInHandAndNoArmfulFits) {
	const auto& registry = assets::AssetRegistry::Get();
	held().maxCapacity = 1;
	held().items = {{"Berry", 3}};
	EXPECT_GT(pickupUnitsThatFit(held(), registry, "Wood", 0.0F), 0U) << "the berries can go";
	held().items = {stackOf(world, "Axe")};
	EXPECT_EQ(pickupUnitsThatFit(held(), registry, "Wood", 0.0F), 0U);
	EXPECT_EQ(pickupUnitsThatFit(held(), registry, registry.getDefNameId("Wood"), 0.0F), 0U);
	freeHands();
	ASSERT_TRUE(held().rightHand.has_value());
	EXPECT_EQ(held().rightHand->uniqueItem, coat);
	EXPECT_TRUE(dropped.empty());
	EXPECT_TRUE(uniqueItemFaults(world).empty());
}

// Making room to eat puts the sticks away and never the coat, in the pack or in the hand.
TEST_F(OwnClothesTest, MakingRoomToEatKeepsTheirClothes) {
	held().maxCapacity = 2;
	held().items = {{"Stick", 20}, *std::exchange(held().rightHand, std::nullopt)};
	const auto eat = [this] {
		makeRoomToEat(world, held(), Task{}, "Berry", 1, fromLanding(0.0F, 0.0F), countedDrops([this](const std::string& name, world::WorldPoint, uint32_t, world::WorldPoint) {
						  dropped.push_back(name);
					  }));
	};
	eat();
	EXPECT_EQ(world.getComponent<Inventory>(box)->getQuantity("Stick"), 20U);
	EXPECT_TRUE(holdsItem(held(), coat));
	held().maxCapacity = 1;
	eat();
	EXPECT_TRUE(held().hasSpace()) << "the coat went to a hand";
	EXPECT_TRUE(holdsItem(held(), coat));
	EXPECT_TRUE(dropped.empty());
	EXPECT_TRUE(uniqueItemFaults(world).empty());
}

// Sticks beside somebody's box go past it to a shared one farther off, or on the ground, the owner's own hand included.
TEST_F(OwnClothesTest, SharedGoodsGoInNobodysOwnBox) {
	setOwner(world, box, colonist);
	const auto putAway = [this] {
		return storeOrDrop(world, GoodsForTest::of("Stick", 5), fromLanding(0.0F, 0.0F), countedDrops([this](const std::string& name, world::WorldPoint, uint32_t, world::WorldPoint) {
							   dropped.push_back(name);
						   }));
	};
	EXPECT_EQ(putAway(), 0U);
	EXPECT_EQ(dropped, std::vector<std::string>{"Stick"});
	const EntityID shared = createStorageContainer({1.2F, 0.0F});
	EXPECT_EQ(putAway(), 5U);
	EXPECT_EQ(world.getComponent<Inventory>(shared)->getQuantity("Stick"), 5U);
	setOwner(world, box, kInvalidEntity);
	EXPECT_EQ(putAway(), 5U);
	EXPECT_EQ(world.getComponent<Inventory>(box)->getQuantity("Stick"), 5U) << "shared again, it is the nearest";
}

// What is somebody's goes in their own box alone, and only when its rules take it.
TEST_F(OwnClothesTest, SomebodysOwnGoesInTheirOwnBoxAlone) {
	const EntityID other = world.createEntity();
	world.addComponent<Colonist>(other, Colonist{"Ben"});
	auto& rules = *world.getComponent<StorageConfiguration>(box);
	rules = StorageConfiguration::createAcceptAll({assets::ItemCategory::Clothing});
	EXPECT_TRUE(containerTakes(world, colonist, box, coat)) << "a shared one takes hers when she walks to it";
	setOwner(world, box, other);
	EXPECT_FALSE(containerTakes(world, colonist, box, coat));
	EXPECT_FALSE(containerTakes(world, other, box, coat)) << "his box, her coat";
	setOwner(world, box, colonist);
	EXPECT_TRUE(containerTakes(world, colonist, box, coat));
	setOwner(world, coat, kInvalidEntity);
	EXPECT_FALSE(containerTakes(world, colonist, box, coat)) << "one she has let go of is shared";
	setOwner(world, coat, colonist);

	rules = StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial});
	EXPECT_FALSE(containerTakes(world, colonist, box, coat)) << "its rules hold for its owner too";
}
