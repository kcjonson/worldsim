#include "scenes/game/dev/ClothingCommand.h"

#include <assets/AssetRegistry.h>
#include <assets/figure/FigureDef.h>
#include <ecs/ColonyClothing.h>
#include <ecs/ColonyMembership.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/World.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/UniqueItem.h>
#include <outfits/ClothingConditions.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <map>
#include <memory>
#include <string>
#include <utility>

namespace {
	world_sim::ClothingParam params(std::map<std::string, std::string> given) {
		return [given = std::move(given)](const char* name) {
			const auto found = given.find(name);
			return found != given.end() ? found->second : std::string{};
		};
	}
} // namespace

// What the verbs set up shows in the view, and a request that names something there isn't changes nothing.
TEST(ClothingCommand, TheVerbsSetUpWhatTheViewReads) {
	for (const auto& [name, branch] : {std::pair("LongCoat", "Coats"), std::pair("PaddedJacket", "Jackets")}) {
		assets::AssetDefinition coat;
		coat.defName = coat.label = name;
		auto garment = std::make_shared<assets::GarmentDef>();
		garment->wornIn = {assets::ClothingSlot::Outerwear};
		garment->type = {branch};
		coat.garment = garment;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(coat));
	}
	const assets::EntryLibrary& library = ecs::testing::shippedEntries();
	outfits::ClothingConditions definitions;
	definitions.all.push_back({.id = "always", .label = "Always", .group = {}, .when = {}, .amount = {}});
	definitions.all.push_back({.id = "activity", .label = "Doing work", .group = {}, .when = {}, .asks = outfits::ConditionAsks::Work, .amount = {}});
	ecs::World world;
	ecs::setUpColonyOutfits(world, definitions);
	const ecs::EntityID ann = world.createEntity();
	world.addComponent<ecs::Colonist>(ann, ecs::Colonist{.name = "Ann"});
	world.addComponent<ecs::Inventory>(ann, ecs::Inventory::createForColonist());
	ecs::joinColony(world, ann);
	const ecs::EntityID coat = world.createEntity();
	world.addComponent<ecs::UniqueItem>(coat).defName = "LongCoat";
	const std::string anns = std::to_string(ann);

	EXPECT_EQ(world_sim::outfitCommand(world, params({{"name", "Cold"}, {"slot", "Outerwear"}, {"types", "Coats,Nothing"}})), "");
	EXPECT_EQ(world_sim::conditionCommand(world, library, params({{"is", "activity"}, {"work", "fell_trees"}, {"outfits", "Cold"}})), "");
	EXPECT_EQ(world_sim::conditionCommand(world, library, params({{"is", "always"}, {"outfits", "Cold"}, {"colonist", anns}})), "");
	EXPECT_EQ(world_sim::clothingCommand(world, params({{"colonist", anns}, {"outfit", "Cold"}, {"wear", std::to_string(coat)}})), "");

	const uint64_t revision = ecs::colonyOutfits(world)->revision();
	EXPECT_NE(world_sim::outfitCommand(world, params({{"name", "New"}, {"slot", "Outerwear"}, {"types", "Hats"}})), "");
	EXPECT_NE(world_sim::outfitCommand(world, params({{"name", "New"}, {"slot", "Wings"}, {"types", "Coats"}})), "");
	EXPECT_NE(world_sim::outfitCommand(world, params({{"name", "New"}, {"delete", "1"}})), "");
	EXPECT_NE(world_sim::conditionCommand(world, library, params({{"is", "activity"}, {"work", "napping"}, {"outfits", "Cold"}})), "");
	EXPECT_NE(world_sim::conditionCommand(world, library, params({{"is", "always"}, {"outfits", "New"}})), "");
	EXPECT_NE(world_sim::conditionCommand(world, library, params({{"delete", "99"}})), "");
	EXPECT_NE(world_sim::clothingCommand(world, params({{"colonist", "999"}, {"outfit", "Cold"}})), "");
	EXPECT_NE(world_sim::clothingCommand(world, params({{"colonist", anns}, {"outfit", "Cold"}, {"wear", anns}})), "");
	EXPECT_EQ(ecs::colonyOutfits(world)->revision(), revision);

	const auto view = nlohmann::json::parse(world_sim::clothingJson(world, library));
	EXPECT_EQ(view.at("outfits").at(0).at("slots"), (nlohmann::json{{"Outerwear", {"Coats", "LongCoat", "Nothing"}}}));
	EXPECT_EQ(view.at("conditions").at(0).at("work"), "fell_trees");
	const auto& hers = view.at("colonists").at(0);
	EXPECT_EQ(hers.at("assigned"), "Cold");
	EXPECT_EQ(hers.at("told"), nlohmann::json::array({static_cast<unsigned long long>(coat)}));
	EXPECT_EQ(hers.at("conditions").at(0).at("is"), "always");
	EXPECT_EQ(hers.at("reason"), "none");

	const std::string condition = std::to_string(view.at("conditions").at(0).at("id").get<int>());
	EXPECT_EQ(world_sim::conditionCommand(world, library, params({{"delete", condition}})), "");
	EXPECT_EQ(world_sim::outfitCommand(world, params({{"name", "Cold"}, {"delete", "1"}})), "");
	EXPECT_EQ(world_sim::clothingCommand(world, params({{"colonist", anns}, {"slot", "Outerwear"}, {"types", "PaddedJacket"}})), "");
	const auto after = nlohmann::json::parse(world_sim::clothingJson(world, library));
	EXPECT_TRUE(after.at("outfits").empty());
	EXPECT_TRUE(after.at("conditions").empty());
	EXPECT_TRUE(after.at("colonists").at(0).at("assigned").is_null());
	EXPECT_TRUE(after.at("colonists").at(0).at("told").empty()) << "the slot was set to something else";
	assets::AssetRegistry::Get().clearDefinitions();
}
