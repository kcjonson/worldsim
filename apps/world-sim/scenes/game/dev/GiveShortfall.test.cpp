#include "scenes/game/dev/GiveShortfall.h"

#include <assets/AssetDefinition.h>
#include <ecs/components/Inventory.h>

#include <ecs/ItemCounts.test.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <tuple>
#include <utility>

// A tool in one hand is named as what keeps a two-hand material out.
TEST(GiveShortfallTest, HandsNameTheOtherItemTheyHold) {
	ecs::Inventory inventory;
	ASSERT_TRUE(pickUp(inventory, "AxePrimitive"));
	EXPECT_EQ(world_sim::giveShortfallReason(inventory, "Wood", "hands"), "hands occupied by AxePrimitive");
	ASSERT_TRUE(pickUp(inventory, "SmallStone"));
	EXPECT_EQ(world_sim::giveShortfallReason(inventory, "Wood", "hands"), "hands occupied by SmallStone and AxePrimitive");
}

// A two-hand item is in both hands as one stack, and is named once.
TEST(GiveShortfallTest, ATwoHandItemInTheWayIsNamedOnce) {
	ecs::Inventory inventory;
	ASSERT_TRUE(pickUp(inventory, "Wood", 2));
	EXPECT_EQ(world_sim::giveShortfallReason(inventory, "SmallStone", "hands"), "hands occupied by Wood");
}

// Hands that hold only the material given are full of it.
TEST(GiveShortfallTest, HandsFullOfTheMaterialSaySo) {
	ecs::Inventory inventory;
	ASSERT_TRUE(pickUp(inventory, "SmallStone"));
	ASSERT_TRUE(pickUp(inventory, "SmallStone"));
	EXPECT_EQ(world_sim::giveShortfallReason(inventory, "SmallStone", "hands"), "the hands hold all the SmallStone they can");
}

// With nothing in the hands, an armful that lifted nothing was stopped by weight.
TEST(GiveShortfallTest, EmptyHandsThatTookNoArmfulBlameCarryWeight) {
	const ecs::Inventory inventory;
	EXPECT_EQ(world_sim::giveShortfallReason(inventory, "Wood", "hands"), "no Wood fits under his carry weight");
}

// What the give verb makes is what goes in: the rest is never made.
TEST(GiveShortfallTest, TheRoomIsWhatTheSlotTakes) {
	auto& registry = assets::AssetRegistry::Get();
	for (const auto& [name, hands, stackSize] : {std::tuple{"Axe", 1, 1U}, std::tuple{"Carcass", 2, 1U}, std::tuple{"Wood", 2, 40U}, std::tuple{"Berry", 1, 20U}}) {
		assets::AssetDefinition definition;
		definition.defName = name;
		definition.handsRequired = static_cast<uint8_t>(hands);
		definition.itemProperties = assets::ItemProperties{};
		definition.itemProperties->stackSize = stackSize;
		definition.itemProperties->massKg = 2.0F;
		registry.registerTestDefinition(std::move(definition));
	}
	ecs::Inventory inventory;
	inventory.maxCapacity = 2;
	EXPECT_EQ(world_sim::giveRoom(inventory, "Axe", "pack"), 2U);
	EXPECT_EQ(world_sim::giveRoom(inventory, "Berry", "pack"), 40U);
	EXPECT_EQ(world_sim::giveRoom(inventory, "Axe", "belt"), 2U);
	EXPECT_EQ(world_sim::giveRoom(inventory, "Axe", "hands"), 2U);
	EXPECT_EQ(world_sim::giveRoom(inventory, "Carcass", "hands"), 1U);
	EXPECT_EQ(world_sim::giveRoom(inventory, "Wood", "hands"), 17U) << "35 kg";
	ASSERT_EQ(liftArmful(inventory, registry, "Wood", 10), 10U);
	EXPECT_EQ(world_sim::giveRoom(inventory, "Wood", "hands"), 7U) << "the armful grows";
	EXPECT_EQ(world_sim::giveRoom(inventory, "Carcass", "hands"), 0U);
	EXPECT_EQ(world_sim::giveRoom(inventory, "Axe", "hands"), 0U);
	registry.clearDefinitions();
}

// An unknown name and a def that is not an item are given nowhere; an item is.
TEST(GiveShortfallTest, OnlyAnItemIsGiven) {
	EXPECT_EQ(world_sim::giveMaterialRefusal(nullptr, "Wod"), "unknown asset 'Wod'");
	assets::AssetDefinition definition;
	EXPECT_EQ(world_sim::giveMaterialRefusal(&definition, "StorageBox"), "'StorageBox' is not an item");
	definition.itemProperties = assets::ItemProperties{};
	EXPECT_TRUE(world_sim::giveMaterialRefusal(&definition, "Wood").empty());
}

// Only an item with data of its own has a material.
TEST(GiveShortfallTest, OnlyAUniqueItemIsMadeOfSomething) {
	assets::AssetDefinition axe;
	axe.defName = "Axe";
	axe.itemProperties = assets::ItemProperties{};
	axe.itemProperties->stackSize = 1;
	assets::AssetDefinition wood;
	wood.defName = "Wood";
	wood.itemProperties = assets::ItemProperties{};
	wood.itemProperties->stackSize = 40;
	EXPECT_EQ(world_sim::giveMadeOfRefusal(axe, &wood, "Wood"), "");
	EXPECT_EQ(world_sim::giveMadeOfRefusal(wood, nullptr, ""), "");
	EXPECT_EQ(world_sim::giveMadeOfRefusal(wood, &wood, "Wood"), "madeOf= is for an item with stackSize 1, and Wood is counted");
	EXPECT_EQ(world_sim::giveMadeOfRefusal(axe, nullptr, "Wod"), "unknown asset 'Wod'");
	EXPECT_EQ(world_sim::materialGiven("Axe", "Wood"), "Wood");
	EXPECT_EQ(world_sim::materialGiven("Axe", ""), "") << "only a garment has something it usually is made of";
}

// A storage container takes a unit or a rule only for a category its definition holds, and the refusal names the
// item, or the category when the rule is for all of one.
TEST(GiveShortfallTest, AStorageContainerTakesOnlyWhatItsDefinitionHolds) {
	assets::AssetDefinition shelf;
	shelf.defName = "Shelf";
	shelf.capabilities.storage = assets::StorageCapability{.acceptedCategories = {assets::ItemCategory::Tool}};
	EXPECT_TRUE(world_sim::storageHoldsRefusal(&shelf, "AxePrimitive", assets::ItemCategory::Tool).empty());
	EXPECT_EQ(
		world_sim::storageHoldsRefusal(&shelf, "Wood", assets::ItemCategory::RawMaterial), "item 'Wood' is not something a Shelf holds"
	);
	EXPECT_EQ(world_sim::storageHoldsRefusal(&shelf, "*", assets::ItemCategory::Food), "category Food is not something a Shelf holds");

	assets::AssetDefinition bench;
	bench.defName = "Workbench";
	EXPECT_EQ(
		world_sim::storageHoldsRefusal(&bench, "Wood", assets::ItemCategory::RawMaterial), "item 'Wood' is not something a Workbench holds"
	);
	EXPECT_EQ(
		world_sim::storageHoldsRefusal(nullptr, "Wood", assets::ItemCategory::RawMaterial), "the storage container has no definition"
	);
}

TEST(GiveShortfallTest, BeltAndPackGiveTheirOwnReason) {
	const ecs::Inventory inventory;
	EXPECT_EQ(world_sim::giveShortfallReason(inventory, "AxePrimitive", "belt"), "the belt has no free slot");
	EXPECT_EQ(world_sim::giveShortfallReason(inventory, "Wood", "pack"), "no room for more Wood");
}
