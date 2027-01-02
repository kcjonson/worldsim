#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/ItemsStateJson.h"

#include <ecs/ItemCounts.test.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/UniqueItem.h>

#include <assets/AssetRegistry.h>
#include <assets/figure/FigureDef.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Each item with its cloth, its owner, and the one place it is in; and what is wrong, in the same answer.
TEST(ItemsStateJson, ListsEachItemWithItsPlaceAndTheFaults) {
	assets::AssetDefinition coat;
	coat.defName = "Coat";
	coat.itemProperties = assets::ItemProperties{};
	coat.itemProperties->stackSize = 1;
	auto cut = std::make_shared<assets::GarmentDef>();
	cut->colors = {{.name = "main", .value = {}, .shade = std::nullopt}, {.name = "trim", .value = {}, .shade = 0.5F}, {.name = "belt", .value = {1.0F, 1.0F, 1.0F, 1.0F}, .shade = std::nullopt}};
	coat.garment = cut;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(coat));
	assets::AssetDefinition material;
	material.defName = "MaterialOne";
	material.itemProperties = assets::ItemProperties{.color = assets::ItemProperties::Color{.name = "Blue", .value = {0.0F, 0.2F, 1.0F, 1.0F}}};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(material));
	assets::AssetDefinition axe;
	axe.defName = "Axe";
	axe.itemProperties = assets::ItemProperties{};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));

	ecs::World			world;
	const ecs::EntityID colonist = world.createEntity();
	const ecs::EntityID box = world.createEntity();
	world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
	world.addComponent<ecs::Inventory>(box, ecs::Inventory::createForStorage());
	world.addComponent<ecs::StorageConfiguration>(box);
	ecs::Goods coats = ecs::makeGoods(world, "Coat", 3, "MaterialOne");
	const std::vector<ecs::EntityID> ids(coats.uniqueItems().begin(), coats.uniqueItems().end());
	ecs::setOwner(world, ids[0], colonist);
	EXPECT_TRUE(world.getComponent<ecs::Inventory>(colonist)->pickUp(coats.split(1)).empty());
	EXPECT_TRUE(world.getComponent<ecs::Inventory>(box)->addItem(coats.split(1)).empty());

	auto json = nlohmann::json::parse(world_sim::itemsStateJson(world, coats.uniqueItems()));
	ASSERT_EQ(json.at("items").size(), 3U);
	EXPECT_TRUE(json.at("faults").empty()) << json.dump();
	const auto& held = json.at("items").at(0);
	EXPECT_EQ(held.at("id").get<ecs::EntityID>(), ids[0]);
	EXPECT_EQ(held.at("defName"), "Coat");
	EXPECT_EQ(held.at("material"), "MaterialOne");
	EXPECT_EQ(held.at("colors"), (std::vector<std::string>{"#0033FF", "#001A80", "#FFFFFF"})) << "main is the material's, the trim half of it, and the belt its own";
	EXPECT_EQ(held.at("owner").get<ecs::EntityID>(), colonist);
	EXPECT_EQ(held.at("places").at(0).at("place"), "right hand");
	EXPECT_EQ(held.at("places").at(0).at("holder").get<ecs::EntityID>(), colonist);
	const auto& stored = json.at("items").at(1);
	EXPECT_TRUE(stored.at("owner").is_null());
	EXPECT_EQ(stored.at("colors"), held.at("colors"));
	EXPECT_EQ(stored.at("places").at(0).at("place"), "storage container");
	EXPECT_EQ(json.at("items").at(2).at("places").at(0).at("place"), "on its way");

	json = nlohmann::json::parse(world_sim::itemsStateJson(world, {}));
	EXPECT_TRUE(json.at("items").at(2).at("places").empty());
	EXPECT_EQ(json.at("faults").size(), 1U);
	ecs::Goods another = ecs::makeGoods(world, "Coat", 1, "MaterialOne");
	const std::string anothersId = std::to_string(another.uniqueItems().front());
	ecs::Inventory	  wearer = ecs::Inventory::createForColonist();
	EXPECT_EQ(world_sim::wornJson(world, wearer), "[]");
	wearer.worn.push_back({.defName = "Coat", .quantity = 1, .uniqueItem = another.uniqueItems().front()});
	EXPECT_EQ(world_sim::wornJson(world, wearer), R"([{"garment":"Coat","id":)" + anothersId + R"(,"material":"MaterialOne","colors":["#0033FF","#001A80","#FFFFFF"]}])");
	ecs::Goods tool = ecs::makeGoods(world, "Axe", 1, "MaterialOne");
	EXPECT_EQ(world_sim::garmentColorsJson(world, tool.uniqueItems().front()), "[]") << "a tool has none";
	ecs::spend(world, std::move(tool));
	ecs::spend(world, std::move(another));
	ecs::spend(world, std::move(coats));
	assets::AssetRegistry::Get().clearDefinitions();
}

// A placed item's use areas are held in metres from the item; the view gives them, as its place, from the landing.
TEST(ItemsStateJson, UseAreasAreInMetresFromTheLanding) {
	const world_sim::DevLanding landing{ecs::test::kLanding};
	ecs::PlacedItemIndex::Entry item;
	item.position = world::Frame::at(ecs::test::kLanding).point(glm::dvec2(300000.0, 5.0));
	item.frame = world::Frame::at(item.position);
	item.world.useAreas.push_back({assets::AreaPolygon{.outer = {{-0.5F, 0.25F}, {0.5F, 0.25F}, {0.5F, 0.75F}}, .holes = {}}});
	item.standing.pieces.push_back({geometry::Ring{{-250000, 500000}, {250000, 500000}, {0, 600000}}, {}});
	const auto	json = nlohmann::json::parse("{" + world_sim::useAreaFields(item) + "}");
	const auto	expectCorner = [&item](const nlohmann::json& corner, glm::dvec2 fromItem) {
		 const glm::dvec2 meters = world_sim::devMetersFromLanding(item.frame.point(fromItem));
		 EXPECT_NEAR(corner.at(0).get<double>(), meters.x, 0.001);
		 EXPECT_NEAR(corner.at(1).get<double>(), meters.y, 0.001);
		 EXPECT_GT(glm::length(meters), 200000.0);
	};
	ASSERT_EQ(json["useAreas"].size(), 1U);
	ASSERT_EQ(json["useAreas"][0].size(), 3U);
	expectCorner(json["useAreas"][0][0], {-0.5, 0.25});
	ASSERT_EQ(json["standing"].size(), 1U);
	expectCorner(json["standing"][0][2], {0.0, 0.6});
}
