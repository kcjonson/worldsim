#include "scenes/game/dev/WorkPriorityCommand.h"

#include <assets/PriorityConfig.h>
#include <ecs/ColonyMembership.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/World.h>
#include <ecs/WorkPriorities.h>
#include <ecs/components/Colonist.h>
#include <ecs/systems/ShippedPriorityConfig.test.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>

// Every setting the verb takes shows in the view as it was said, a cell given back reads its group, and a request naming
// no colonist, row, or setting there is sets nothing.
TEST(WorkPriorityCommand, TheVerbSetsWhatTheViewReads) {
	ASSERT_TRUE(ecs::loadShippedPriorityConfig());
	const assets::EntryLibrary& library = ecs::testing::shippedEntries();
	ecs::World					world;
	const ecs::EntityID			ann = world.createEntity();
	world.addComponent<ecs::Colonist>(ann, ecs::Colonist{.name = "Ann"});
	ecs::joinColony(world, ann);
	const ecs::EntityID bob = world.createEntity();
	world.addComponent<ecs::Colonist>(bob, ecs::Colonist{.name = "Bob"});
	ecs::joinColony(world, bob);
	const std::string anns = std::to_string(ann);
	const auto		  set = [&](const std::string& colonist, const char* row, const char* setting) {
		   return world_sim::setWorkPriorityNamed(world, library, colonist, row, setting);
	};

	EXPECT_EQ(set(anns, "hauling", "forbid"), "");
	EXPECT_EQ(set(anns, "supply", "2"), "");
	EXPECT_EQ(set("everyone", "crafting", "9"), "");
	EXPECT_EQ(set(anns, "stock", "on"), "");
	EXPECT_EQ(set(anns, "stock", "inherit"), "");

	const uint64_t revision = ecs::workPrioritiesRevision(world);
	for (const auto& [colonist, row, setting] :
		 {std::tuple("999", "hauling", "on"), {"ann", "hauling", "on"}, {"everyone", "nothing", "on"}, {"everyone", "hauling", "0"},
		  {"everyone", "hauling", "10"}, {"everyone", "hauling", "2x"}, {"everyone", "hauling", ""}}) {
		EXPECT_NE(set(colonist, row, setting), "") << colonist << " " << row << " " << setting;
	}
	EXPECT_EQ(ecs::workPrioritiesRevision(world), revision);

	const auto view = nlohmann::json::parse(world_sim::workPrioritiesJson(world, library));
	EXPECT_EQ(view.at("rows").size(), library.workRows.size());
	const auto& everyone = view.at("columns").at(0);
	EXPECT_EQ(everyone.at("colonist"), "everyone");
	EXPECT_EQ(everyone.at("rows").at("crafting"), 9);
	EXPECT_EQ(everyone.at("rows").at("hauling"), 5) << "a newcomer's";
	EXPECT_EQ(everyone.at("shared").at("hauling"), "mixed");
	EXPECT_EQ(everyone.at("shared").at("crafting"), 9);
	const auto& hers = view.at("columns").at(1);
	EXPECT_EQ(hers.at("name"), "Ann");
	EXPECT_EQ(hers.at("set"), (nlohmann::json{{"hauling", "forbid"}, {"supply", 2}, {"crafting", 9}}));
	EXPECT_EQ(hers.at("rows").at("supply_workbenches"), 2);
	EXPECT_EQ(hers.at("rows").at("stock"), "forbid");
	EXPECT_EQ(view.at("columns").at(2).at("rows").at("stock"), 5);
}
