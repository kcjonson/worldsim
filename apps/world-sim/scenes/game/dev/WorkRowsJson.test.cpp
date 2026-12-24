#include "scenes/game/dev/WorkRowsJson.h"

#include <assets/AssetRegistry.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/World.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Task.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/WorkHistorySystem.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>
#include <utility>

// The view says every part of the table by name: rows by id, a reason and what is missing, and what each colonist is on.
TEST(WorkRowsJson, TheTableReadsByName) {
	const assets::EntryLibrary& library = ecs::testing::shippedEntries();
	auto&						definitions = assets::AssetRegistry::Get();
	definitions.clearDefinitions();
	assets::AssetDefinition wood;
	wood.defName = "Wood";
	definitions.registerTestDefinition(std::move(wood));
	ecs::World world;
	world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock()).skipTime(7200.0);
	const ecs::EntityID ann = world.createEntity();
	world.addComponent<ecs::Colonist>(ann, ecs::Colonist{.name = "Ann \"Axe\""});
	world.addComponent<ecs::NeedsComponent>(ann, ecs::testing::shippedNeeds());
	auto& task = world.addComponent<ecs::Task>(ann, ecs::Task{});
	task.chain.depth = 1;
	task.chain.entryKind = ecs::ChainEntryKind::Need;
	task.chain.needs = ecs::testing::shippedNeeds().bitOf("thirst");

	const auto		mine = library.findWorkRow("mine");
	ecs::WorkTable table{.open = 3, .idle = 1, .reads = {.goals = 5, .storageContainers = 2, .roomChecks = 1, .piles = 4}};
	table.rows.resize(library.workRows.size());
	table.rows[mine.index] = {
		.open = 3,
		.hoursDone = 1.5F,
		.allowed = 2,
		.idle = 1,
		.stalled = {.stall = ecs::WorkStall::Missing, .missing = {{.tool = "Pick"}, {.item = definitions.getDefNameId("Wood")}, {.group = "cloth"}}},
		.openByHour = {2, 3}
	};
	const auto fellTrees = library.findWorkRow("fell_trees");
	const auto foraging = library.findWorkRow("foraging");
	table.rows[fellTrees.index].stalled.stall = ecs::WorkStall::NoRoom;
	table.rows[foraging.index].stalled.stall = ecs::WorkStall::Unseen;
	ecs::WorkTable::Colonist her{.entity = ann, .idle = true, .noWork = ecs::NoWorkReason::NothingAllowedWithinReach, .row = mine};
	her.lastDoneAt.resize(library.workRows.size());
	her.lastDoneAt[mine.index] = 3600.0;
	table.colonists.push_back(her);

	const auto view = nlohmann::json::parse(world_sim::workRowsJson(world, library, table));
	EXPECT_EQ(view.at("open"), 3);
	EXPECT_EQ(view.at("idle"), 1);
	EXPECT_EQ(view.at("reads"), (nlohmann::json{{"goals", 5}, {"storageContainers", 2}, {"roomChecks", 1}, {"piles", 4}}));
	ASSERT_EQ(view.at("rows").size(), library.workRows.size());
	const nlohmann::json& row = view.at("rows").at(mine.index);
	EXPECT_EQ(row.at("id"), "mine");
	EXPECT_EQ(row.at("open"), 3);
	EXPECT_EQ(row.at("hoursDone"), 1.5);
	EXPECT_EQ(row.at("allowed"), 2);
	EXPECT_EQ(row.at("idle"), 1);
	EXPECT_EQ(row.at("stalled").at("why"), "missing");
	EXPECT_EQ(row.at("stalled").at("missing"), nlohmann::json::parse(R"([{"tool":"Pick"},{"item":"Wood"},{"group":"cloth"}])"));
	EXPECT_EQ(row.at("openByHour"), nlohmann::json::parse("[2,3]"));
	EXPECT_TRUE(view.at("rows").at(0).at("stalled").is_null());
	EXPECT_EQ(view.at("rows").at(fellTrees.index).at("stalled"), nlohmann::json::parse(R"({"why":"no_room","missing":[]})"));
	EXPECT_EQ(view.at("rows").at(foraging.index).at("stalled"), nlohmann::json::parse(R"({"why":"unseen","missing":[]})"));
	const nlohmann::json& hers = view.at("colonists").at(0);
	EXPECT_EQ(hers.at("colonist"), ann);
	EXPECT_EQ(hers.at("name"), "Ann \"Axe\"");
	EXPECT_EQ(hers.at("idle"), true);
	EXPECT_EQ(hers.at("noWork"), "nothing_allowed_within_reach");
	EXPECT_EQ(hers.at("on"), "need");
	EXPECT_EQ(hers.at("need"), "thirst");
	EXPECT_EQ(hers.at("row"), "mine");
	EXPECT_EQ(hers.at("lastDone"), (nlohmann::json{{"mine", 1.0}}));
	definitions.clearDefinitions();
}
