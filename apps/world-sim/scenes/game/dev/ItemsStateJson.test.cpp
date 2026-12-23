#include "scenes/game/dev/ItemsStateJson.h"

#include <ecs/ItemCounts.test.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/GarmentColors.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/UniqueItem.h>

#include <assets/AssetRegistry.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>
#include <utility>
#include <vector>

// Each item with its cloth, its owner, and the one place it is in; and what is wrong, in the same answer.
TEST(ItemsStateJson, ListsEachItemWithItsPlaceAndTheFaults) {
	assets::AssetDefinition coat;
	coat.defName = "Coat";
	coat.itemProperties = assets::ItemProperties{};
	coat.itemProperties->stackSize = 1;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(coat));

	ecs::World			world;
	const ecs::EntityID colonist = world.createEntity();
	const ecs::EntityID box = world.createEntity();
	world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
	world.addComponent<ecs::Inventory>(box, ecs::Inventory::createForStorage());
	world.addComponent<ecs::StorageConfiguration>(box);
	ecs::Goods coats = ecs::makeGoods(world, "Coat", 3, "Leather");
	const std::vector<ecs::EntityID> ids(coats.uniqueItems().begin(), coats.uniqueItems().end());
	ecs::setOwner(world, ids[0], colonist);
	world.addComponent<ecs::GarmentColors>(ids[0], ecs::GarmentColors{{{0.0F, 0.2F, 1.0F, 1.0F}, {1.0F, 1.0F, 1.0F, 1.0F}}});
	EXPECT_TRUE(world.getComponent<ecs::Inventory>(colonist)->pickUp(coats.split(1)).empty());
	EXPECT_TRUE(world.getComponent<ecs::Inventory>(box)->addItem(coats.split(1)).empty());

	auto json = nlohmann::json::parse(world_sim::itemsStateJson(world, coats.uniqueItems()));
	ASSERT_EQ(json.at("items").size(), 3U);
	EXPECT_TRUE(json.at("faults").empty()) << json.dump();
	const auto& held = json.at("items").at(0);
	EXPECT_EQ(held.at("id").get<ecs::EntityID>(), ids[0]);
	EXPECT_EQ(held.at("defName"), "Coat");
	EXPECT_EQ(held.at("material"), "Leather");
	EXPECT_EQ(held.at("colors"), (std::vector<std::string>{"#0033FF", "#FFFFFF"}));
	EXPECT_EQ(held.at("owner").get<ecs::EntityID>(), colonist);
	EXPECT_EQ(held.at("places").at(0).at("place"), "right hand");
	EXPECT_EQ(held.at("places").at(0).at("holder").get<ecs::EntityID>(), colonist);
	const auto& stored = json.at("items").at(1);
	EXPECT_TRUE(stored.at("owner").is_null());
	EXPECT_TRUE(stored.at("colors").empty());
	EXPECT_EQ(stored.at("places").at(0).at("place"), "storage container");
	EXPECT_EQ(json.at("items").at(2).at("places").at(0).at("place"), "on its way");

	json = nlohmann::json::parse(world_sim::itemsStateJson(world, {}));
	EXPECT_TRUE(json.at("items").at(2).at("places").empty());
	EXPECT_EQ(json.at("faults").size(), 1U);
	ecs::Goods another = ecs::makeGoods(world, "Coat", 1);
	const std::string anothersId = std::to_string(another.uniqueItems().front());
	ecs::Inventory	  wearer = ecs::Inventory::createForColonist();
	EXPECT_EQ(world_sim::wornJson(world, wearer), "[]");
	world.addComponent<ecs::GarmentColors>(another.uniqueItems().front(), ecs::GarmentColors{{{0.0F, 0.2F, 1.0F, 1.0F}}});
	wearer.worn.push_back({.defName = "Coat", .quantity = 1, .uniqueItem = another.uniqueItems().front()});
	EXPECT_EQ(world_sim::wornJson(world, wearer), R"([{"garment":"Coat","id":)" + anothersId + R"(,"colors":["#0033FF"]}])");
	ecs::spend(world, std::move(another));
	ecs::spend(world, std::move(coats));
	assets::AssetRegistry::Get().clearDefinitions();
}
