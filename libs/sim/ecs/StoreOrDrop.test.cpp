#include "StoreOrDrop.h"

#include "EntityPosition.h"
#include "FoodServices.h"
#include "InventoryMass.h"
#include "Ownership.h"
#include "UniqueItems.h"
#include "WhereItGoes.h"
#include "WorkServices.h"
#include "World.h"
#include "components/ClothesChange.h"
#include "components/Colonist.h"
#include "components/Inventory.h"
#include "components/Owner.h"
#include "components/Packaged.h"
#include "components/StorageConfiguration.h"
#include "components/Task.h"
#include "components/Transform.h"
#include "components/UniqueItem.h"
#include "components/WorkQueue.h"
#include "systems/ColonyStock.h"
#include "systems/NavigationSystem.h"
#include "systems/ShippedPriorityConfig.test.h"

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

	EXPECT_EQ(storageRoomFor(config, store, "Wood", assets::ItemCategory::RawMaterial), 7U);
	EXPECT_EQ(storageRoomFor(config, store, "Wood", assets::ItemCategory::Food), 0U);

	config = StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial});
	EXPECT_EQ(storageRoomFor(config, store, "Wood", assets::ItemCategory::RawMaterial), 77U);
	config.refuseItem("Wood", assets::ItemCategory::RawMaterial);
	EXPECT_EQ(storageRoomFor(config, store, "Wood", assets::ItemCategory::RawMaterial), 0U) << "ruled out by name";
}

// Without each of these, goods on a field would wait for a container that never takes them.
TEST_F(StoreOrDropTest, OnlyASharedContainerSetDownWithRoomTakesGoods) {
	const uint32_t wood = assets::AssetRegistry::Get().getDefNameId("Wood");
	const EntityID container = createStorageContainer({3.0F, 0.0F});
	ASSERT_EQ(storageTaking(world, wood).size(), 1U);
	EXPECT_EQ(storageTaking(world, wood).front().at, fromLanding(3.0F, 0.0F));
	EXPECT_FALSE(storageTaking(world, wood).front().isShort);

	setOwner(world, container, world.createEntity());
	EXPECT_TRUE(storageTaking(world, wood).empty()) << "somebody's own";
	setOwner(world, container, kInvalidEntity);
	world.addComponent<Packaged>(container, Packaged{});
	EXPECT_TRUE(storageTaking(world, wood).empty()) << "a crate still";
	world.removeComponent<Packaged>(container);
	world.addComponent<WorkQueue>(container, WorkQueue{});
	EXPECT_TRUE(storageTaking(world, wood).empty()) << "a crafting station's";
	world.removeComponent<WorkQueue>(container);
	world.getComponent<StorageConfiguration>(container)->setRule(
		StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .maxAmount = 10}
	);
	EXPECT_EQ(storageTaking(world, wood).size(), 1U);
	addItem(*world.getComponent<Inventory>(container), "Wood", 10);
	EXPECT_TRUE(storageTaking(world, wood).empty()) << "full";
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
	for (const auto& [setting, stored] : {
			 std::pair{construction::DoorSetting::LockedClosed, 0U},
			 std::pair{construction::DoorSetting::AlwaysOpen, 5U},
			 std::pair{construction::DoorSetting::LockedClosed, 0U},
			 std::pair{construction::DoorSetting::Ordinary, 5U},
		 }) {
		ASSERT_TRUE(topology.setDoorSetting(door, setting));
		world.getSystem<NavigationSystem>().update(0.016F);
		EXPECT_EQ(storedIn({1.0F, 0.0F}, {0.0F, 0.0F}), stored) << static_cast<int>(setting);
	}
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
				storeOrDropHeld(
					world,
					colonist,
					std::move(goods),
					fromLanding(0.0F, 0.0F),
					countedDrops([this](const std::string& name, world::WorldPoint, uint32_t, world::WorldPoint) {
						dropped.push_back(name);
					})
				);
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

// What is somebody's goes in a shared box or their own, whoever brings it, and only when its rules take it and have room.
TEST_F(OwnClothesTest, SomebodysOwnGoesInTheirOwnBoxOrASharedOne) {
	const EntityID other = world.createEntity();
	world.addComponent<Colonist>(other, Colonist{"Ben"});
	auto& rules = *world.getComponent<StorageConfiguration>(box);
	rules = StorageConfiguration::createAcceptAll({assets::ItemCategory::Clothing});
	EXPECT_TRUE(containerTakes(world, box, coat)) << "a shared one takes hers";
	setOwner(world, box, other);
	EXPECT_FALSE(containerTakes(world, box, coat)) << "his box, her coat";
	setOwner(world, box, colonist);
	EXPECT_TRUE(containerTakes(world, box, coat));
	setOwner(world, coat, kInvalidEntity);
	EXPECT_FALSE(containerTakes(world, box, coat)) << "one she has let go of is shared";
	setOwner(world, coat, colonist);

	rules = StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial});
	EXPECT_FALSE(containerTakes(world, box, coat)) << "its rules hold for its owner too";

	rules.setRule(StorageRule{.defName = "Coat", .category = assets::ItemCategory::Clothing, .maxAmount = 1});
	EXPECT_TRUE(containerTakes(world, box, coat));
	auto& store = *world.getComponent<Inventory>(box);
	store.items.push_back(stackOf(world, "Coat"));
	setOwner(world, store.items.back().uniqueItem, colonist);
	EXPECT_FALSE(containerTakes(world, box, coat)) << "her other coat is the most it holds";
}

// A tool in the hand stays with whoever owns it, and with nobody else.
TEST_F(OwnClothesTest, OnlyTheirOwnToolStaysWithThem) {
	const EntityID other = world.createEntity();
	world.addComponent<Colonist>(other, Colonist{"Ben"});
	for (const EntityID owner : {colonist, other}) {
		held().rightHand = stackOf(world, "Axe");
		const EntityID axe = held().rightHand->uniqueItem;
		setOwner(world, axe, owner);
		storeOrDropHeld(world, colonist, takeItem(held(), axe), fromLanding(0.0F, 0.0F), {});
		EXPECT_EQ(holdsItem(held(), axe), owner == colonist);
	}
}

// Belt and pack full of their own tools, and no counted stack to go: a second axe leaves its slot to the one from the hand,
// for the box when it takes tools.
TEST_F(OwnClothesTest, ASpareToolMakesWayForTheOneInHand) {
	for (const char* name : {"Axe", "Hammer", "Saw"}) {
		registerItem(name, 1, 1, assets::ItemCategory::Tool).toolType = name;
		assets::AssetRegistry::Get().registerTestDefinition(assets::AssetDefinition{*assets::AssetRegistry::Get().getDefinition(name)});
	}
	const EntityID other = world.createEntity();
	world.addComponent<Colonist>(other, Colonist{"Ben"});
	world.addComponent<Task>(colonist);
	held().rightHand.reset();
	held().maxCapacity = 1;
	const auto ownStack = [this](const char* name) {
		ItemStack stack = stackOf(world, name);
		setOwner(world, stack.uniqueItem, colonist);
		return stack;
	};
	enum class Second : uint8_t { OnBelt, InPack, NoneThere, SomebodyElses, HauledToStorage, ToBeTakenBack };
	for (const Second second : {Second::OnBelt, Second::InPack, Second::NoneThere, Second::SomebodyElses, Second::HauledToStorage, Second::ToBeTakenBack}) {
		for (const bool boxTakesTools : {true, false}) {
			SCOPED_TRACE(::testing::Message() << static_cast<int>(second) << boxTakesTools);
			dropped.clear();
			world.getComponent<Inventory>(box)->items.clear();
			*world.getComponent<StorageConfiguration>(box) =
				StorageConfiguration::createAcceptAll({boxTakesTools ? assets::ItemCategory::Tool : assets::ItemCategory::Clothing});
			held().leftHand = ownStack("Axe");
			const EntityID inHand = held().leftHand->uniqueItem;
			held().belt[0] = ownStack("Hammer");
			held().belt[1] = ownStack(second == Second::OnBelt ? "Axe" : "Saw");
			held().items.clear();
			held().items.push_back(ownStack(second == Second::OnBelt ? "Saw" : second == Second::NoneThere ? "Coat" : "Axe"));
			const EntityID last = second == Second::OnBelt ? held().belt[1]->uniqueItem : held().items.front().uniqueItem;
			if (second == Second::SomebodyElses) {
				setOwner(world, last, other);
			}
			Task& task = *world.getComponent<Task>(colonist);
			task.chain.depth = second == Second::HauledToStorage ? 1 : 0;
			task.chain.goal.uniqueItem = second == Second::HauledToStorage ? last : kInvalidEntity;
			world.removeComponent<ClothesChange>(colonist);
			if (second == Second::ToBeTakenBack) {
				world.addComponent<ClothesChange>(colonist).steps = {{.kind = ClothesStep::Kind::TakeBack, .item = last, .putOnFor = {}}};
			}

			freeHands();
			const bool spare = second == Second::OnBelt || second == Second::InPack;
			EXPECT_TRUE(held().hasHandsFree(2));
			EXPECT_EQ(holdsItem(held(), inHand), spare);
			EXPECT_EQ(holdsItem(held(), last), !spare);
			EXPECT_EQ(held().getQuantity("Saw") + (held().belt[1].has_value() && held().belt[1]->defName == "Saw" ? 1U : 0U), 1U);
			const EntityID gone = spare ? last : inHand;
			EXPECT_EQ(holdsItem(*world.getComponent<Inventory>(box), gone), boxTakesTools);
			EXPECT_EQ(dropped.size(), boxTakesTools ? 0U : 1U);
			if (boxTakesTools) {
				EXPECT_EQ(ownerOf(world, gone), colonist);
			}
		}
	}
}

// Of two alike the one the player gave stays, and so does the one at work in a hand. With neither free to go, nothing does.
TEST_F(OwnClothesTest, OfTwoToolsAlikeTheOneThePlayerGaveStays) {
	registerItem("Axe", 1, 1, assets::ItemCategory::Tool).toolType = "Axe";
	assets::AssetRegistry::Get().registerTestDefinition(assets::AssetDefinition{*assets::AssetRegistry::Get().getDefinition("Axe")});
	world.addComponent<Task>(colonist);
	enum class Second : uint8_t { InHand, InPack };
	enum class Goes : uint8_t { First, Second, Neither };
	struct Row {
		bool   firstInHand;
		Second second;
		bool   firstGiven;
		bool   secondGiven;
		Goes   goes;
	};
	constexpr Row kRows[] = {
		{false, Second::InPack, false, false, Goes::Second},
		{false, Second::InPack, true, false, Goes::Second},
		{false, Second::InPack, false, true, Goes::First},
		{false, Second::InPack, true, true, Goes::Neither},
		{true, Second::InPack, false, false, Goes::Second},
		{true, Second::InPack, true, false, Goes::Second},
		{true, Second::InPack, false, true, Goes::Neither},
		{true, Second::InHand, false, false, Goes::Second},
		{true, Second::InHand, true, false, Goes::Second},
		{true, Second::InHand, false, true, Goes::First},
	};
	const auto axeOfHis = [this](bool given) {
		ItemStack stack = stackOf(world, "Axe");
		if (given) {
			giveTo(world, stack.uniqueItem, colonist);
		} else {
			setOwner(world, stack.uniqueItem, colonist);
		}
		return stack;
	};
	for (const Row& row : kRows) {
		SCOPED_TRACE(::testing::Message() << "row " << (&row - kRows));
		held() = Inventory::createForColonist();
		const ItemStack first = axeOfHis(row.firstGiven);
		const ItemStack second = axeOfHis(row.secondGiven);
		(row.firstInHand ? held().leftHand : held().belt[0]) = first;
		if (row.second == Second::InHand) {
			held().rightHand = second;
		} else {
			held().items.push_back(second);
		}
		const EntityID goes = row.goes == Goes::First ? first.uniqueItem : row.goes == Goes::Second ? second.uniqueItem : kInvalidEntity;
		EXPECT_EQ(toolToPartWith(world, colonist, held()), goes);
	}
	// The first out of a hand this moment, and the second in the pack.
	for (const bool secondGiven : {false, true}) {
		held() = Inventory::createForColonist();
		const ItemStack lifted = axeOfHis(false);
		held().items.push_back(axeOfHis(secondGiven));
		EXPECT_EQ(toolToPartWith(world, colonist, held(), lifted.uniqueItem), secondGiven ? kInvalidEntity : held().items.front().uniqueItem);
	}
}

// Her axe set down within reach of a box goes in it, still hers.
TEST_F(OwnClothesTest, SomebodysOwnLetGoOfGoesInABoxInReach) {
	*world.getComponent<StorageConfiguration>(box) = StorageConfiguration::createAcceptAll({assets::ItemCategory::Clothing});
	const auto letGo = [this] {
		storeOrDrop(
			world,
			takeItem(held(), coat),
			fromLanding(0.0F, 0.0F),
			countedDrops([this](const std::string& name, world::WorldPoint, uint32_t, world::WorldPoint) { dropped.push_back(name); })
		);
	};
	letGo();
	EXPECT_TRUE(dropped.empty());
	EXPECT_TRUE(holdsItem(*world.getComponent<Inventory>(box), coat));
	EXPECT_EQ(ownerOf(world, coat), colonist);
	const EntityID other = world.createEntity();
	world.addComponent<Colonist>(other, Colonist{"Ben"});
	held().rightHand = stackOf(world, "Coat");
	coat = held().rightHand->uniqueItem;
	setOwner(world, coat, colonist);
	setOwner(world, box, other);
	letGo();
	EXPECT_EQ(dropped, std::vector<std::string>{"Coat"}) << "his box takes none of hers";
}

namespace {

	/// Ana's axe, and containers for it at set levels and distances.
	class BestStorageTest : public StoreOrDropTest {
	  protected:
		void SetUp() override {
			StoreOrDropTest::SetUp();
			ASSERT_TRUE(loadShippedPriorityConfig());
			assets::AssetDefinition definition;
			definition.defName = "Axe";
			definition.toolType = "Axe";
			definition.category = assets::ItemCategory::Tool;
			definition.itemProperties = assets::ItemProperties{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
			followDestroyedHoldersAndOwners(world);
			for (EntityID* each : {&ana, &ben}) {
				*each = world.createEntity();
				world.addComponent<Colonist>(*each, Colonist{"Somebody"});
			}
			loose = world.createEntity();
			ecs::setPosition(world, loose, kLanding);
		}
		void TearDown() override {
			assets::PriorityConfig::Get().clear();
			StoreOrDropTest::TearDown();
		}

		EntityID container(EntityID owner, StoragePriority level, float meters, uint32_t minimum = 0) {
			const EntityID made = createStorageContainer({meters, 0.0F});
			auto&		   rules = *world.getComponent<StorageConfiguration>(made);
			rules = {};
			rules.setRule(StorageRule{.defName = "Axe", .category = assets::ItemCategory::Tool, .priority = level, .minAmount = minimum});
			setOwner(world, made, owner);
			return made;
		}

		EntityID axeIn(EntityID holder, EntityID owner) {
			auto& items = world.getComponent<Inventory>(holder)->items;
			items.push_back(stackOf(world, "Axe"));
			setOwner(world, items.back().uniqueItem, owner);
			return items.back().uniqueItem;
		}

		EntityID ana = kInvalidEntity;
		EntityID ben = kInvalidEntity;
		EntityID loose = kInvalidEntity;
	};

} // namespace

// Ana's axe lying about goes to her own container, but where that one is Low and a good deal farther than a Critical one.
TEST_F(BestStorageTest, HerOwnWinsButWhereItIsLowAndFarFromACriticalOne) {
	struct Row {
		StoragePriority hers;
		float			hersMeters;
		StoragePriority shared;
		float			sharedMeters;
		bool			toHers;
	};
	constexpr Row kRows[] = {
		{StoragePriority::Low, 80.0F, StoragePriority::Critical, 0.0F, false},
		{StoragePriority::Low, 15.0F, StoragePriority::Critical, 0.0F, true},
		{StoragePriority::Low, 80.0F, StoragePriority::High, 0.0F, true},
		{StoragePriority::Medium, 10.0F, StoragePriority::High, 10.0F, true},
		{StoragePriority::Medium, 80.0F, StoragePriority::Critical, 0.0F, true},
	};
	const EntityID holder = createStorageContainer({0.0F, 0.0F});
	const EntityID axe = axeIn(holder, ana);
	for (const Row& row : kRows) {
		const EntityID hers = container(ana, row.hers, row.hersMeters);
		const EntityID shared = container(kInvalidEntity, row.shared, -row.sharedMeters);
		EXPECT_EQ(bestStorageFor(world, axe, loose, kLanding, 2000.0F), row.toHers ? hers : shared)
			<< storagePriorityToString(row.hers) << " " << row.hersMeters << " m, " << storagePriorityToString(row.shared);
		EXPECT_EQ(bestStorageFor(world, axe, loose, kLanding, 5.0F), row.sharedMeters <= 5.0F ? shared : kInvalidEntity)
			<< "hers is out of range";
		world.destroyEntity(hers);
		world.destroyEntity(shared);
	}
}

// Among shared ones the one short of its minimum goes first, however low and far. Hers is weighed
// against that one by its worth, as against any.
TEST_F(BestStorageTest, AShortSharedOneGoesBeforeEverySharedOneThatIsNot) {
	const EntityID filled = container(kInvalidEntity, StoragePriority::Critical, 0.0F);
	const EntityID low = container(kInvalidEntity, StoragePriority::Low, 60.0F, 1);
	const EntityID axe = axeIn(createStorageContainer({0.0F, 0.0F}), ana);
	const auto	   best = [&] { return bestStorageFor(world, axe, loose, kLanding, 2000.0F); };
	EXPECT_EQ(best(), low);
	const EntityID high = container(kInvalidEntity, StoragePriority::High, 60.0F, 1);
	EXPECT_EQ(best(), high) << "of two short ones the higher";
	const EntityID hers = container(ana, StoragePriority::Low, 80.0F);
	EXPECT_EQ(best(), hers) << "her own is not outdone by a shortage";
	world.destroyEntity(hers);
	axeIn(low, kInvalidEntity);
	axeIn(high, kInvalidEntity);
	EXPECT_EQ(best(), filled) << "neither is short any more";
}

// Wherever a thing lies and whoever's it is, no two places give it back and forth, and no three hand it round.
TEST_F(BestStorageTest, NothingIsEverHauledBackToWhereItWas) {
	const auto movesTo = [&](EntityID thing, EntityID from, EntityID to) {
		return mayPull(
			world,
			assets::AssetRegistry::Get(),
			thing,
			from,
			to,
			storageLevelOf(world, assets::AssetRegistry::Get(), to, assets::AssetRegistry::Get().getDefNameId("Axe")).shortage() > 0
		);
	};
	for (const float spread : {5.0F, 70.0F}) {
		for (const EntityID owner : {ana, kInvalidEntity}) {
			// A pile, then every owner at every level with no minimum and with one, all in reach of one another.
			std::vector<EntityID> places{loose};
			for (const EntityID each : {kInvalidEntity, ana, ben}) {
				for (int level = 0; level < kStoragePriorityLevels; ++level) {
					for (const uint32_t minimum : {0U, 1U, 2U}) {
						places.push_back(
							container(each, static_cast<StoragePriority>(level), spread * static_cast<float>(places.size() % 3), minimum)
						);
					}
				}
				// Two that have stopped accepting it.
				for (int stopped = 0; stopped < 2; ++stopped) {
					places.push_back(container(each, StoragePriority::High, spread * static_cast<float>(places.size() % 3)));
					*world.getComponent<StorageConfiguration>(places.back()) = {};
				}
			}
			const EntityID thing = axeIn(places[1], owner);
			// What each move finds is the thing where it was moved from.
			const auto moves = [&](std::size_t from, std::size_t to) {
				for (std::size_t each = 1; each < places.size(); ++each) {
					world.getComponent<Inventory>(places[each])->items.clear();
				}
				if (from != 0) {
					world.getComponent<Inventory>(places[from])->items = {ItemStack{.defName = "Axe", .quantity = 1, .uniqueItem = thing}};
				}
				return movesTo(thing, places[from], places[to]);
			};
			std::vector<std::vector<bool>> may(places.size(), std::vector<bool>(places.size()));
			std::size_t					   allowed = 0;
			for (std::size_t from = 0; from < places.size(); ++from) {
				for (std::size_t to = 1; to < places.size(); ++to) {
					may[from][to] = moves(from, to);
					allowed += may[from][to] ? 1U : 0U;
				}
			}
			EXPECT_GT(allowed, places.size());
			for (std::size_t first = 0; first < places.size(); ++first) {
				for (std::size_t second = 0; second < places.size(); ++second) {
					EXPECT_FALSE(may[first][second] && may[second][first]) << first << " and " << second;
					for (std::size_t third = 0; third < places.size(); ++third) {
						EXPECT_FALSE(may[first][second] && may[second][third] && may[third][first])
							<< first << ", " << second << ", " << third;
					}
				}
			}
			for (std::size_t each = 1; each < places.size(); ++each) {
				world.destroyEntity(places[each]);
			}
		}
	}
}

// Her own Low takes her axe out of a shared High close by, by a rule for all tools and though it is all that one's minimum.
TEST_F(BestStorageTest, HerOwnTakesFromASharedOneOfAnyLevel) {
	const EntityID shelf = container(kInvalidEntity, StoragePriority::High, 0.0F, 1);
	const EntityID hers = container(ana, StoragePriority::Low, 10.0F);
	*world.getComponent<StorageConfiguration>(hers) = StorageConfiguration::createAcceptAll({assets::ItemCategory::Tool});
	const EntityID axe = axeIn(shelf, ana);
	const auto	   best = [&] {
		return bestStorageFor(world, axe, shelf, kLanding, 2000.0F);
	};
	EXPECT_EQ(best(), hers);
	setOwner(world, hers, ben);
	EXPECT_EQ(best(), kInvalidEntity) << "not to his";
	setOwner(world, hers, kInvalidEntity);
	EXPECT_EQ(best(), kInvalidEntity) << "nor to a shared one of a lower level";
}

// Two shelves short by turns: her axe counts toward the first one's minimum, which keeps it, and a second one is spare.
TEST_F(BestStorageTest, AnOwnedThingCountsTowardASharedMinimum) {
	const auto&	   registry = assets::AssetRegistry::Get();
	const uint32_t axeId = registry.getDefNameId("Axe");
	const EntityID first = container(kInvalidEntity, StoragePriority::Medium, 0.0F, 1);
	const EntityID second = container(kInvalidEntity, StoragePriority::Medium, 5.0F, 1);
	const EntityID axe = axeIn(first, ana);
	EXPECT_EQ(storageLevelOf(world, registry, first, axeId).shortage(), 0U);
	EXPECT_EQ(storageLevelOf(world, registry, second, axeId).shortage(), 1U);
	EXPECT_EQ(bestStorageFor(world, axe, first, kLanding, 2000.0F), kInvalidEntity);
	const EntityID shared = axeIn(first, kInvalidEntity);
	EXPECT_EQ(bestStorageFor(world, axe, first, kLanding, 2000.0F), second);
	EXPECT_EQ(unitsAboveMinimum(world, registry, first, axeId, 1), 1U) << "hers fills the minimum, so the shared one is spare";
	EXPECT_TRUE(isBeyondMinimum(world, registry, first, shared));
}
