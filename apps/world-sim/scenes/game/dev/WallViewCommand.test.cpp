#include "scenes/game/dev/WallViewCommand.h"

#include <gtest/gtest.h>

#include <set>
#include <string>

// Walls-with-height 10.3: the verb takes each view by its name and answers with it, and the names are the views'
// own, so the state view reads back what the verb was given.
TEST(WallViewCommand, EveryViewIsTakenByItsName) {
	std::set<std::string> names;
	for (const worldview::WallLook look : worldview::kWallLooks) {
		const std::string name = worldview::wallViewName(look);
		ASSERT_FALSE(name.empty());
		EXPECT_TRUE(names.insert(name).second) << name;
		const world_sim::WallViewAnswer answer = world_sim::parseWallViewCommand(name);
		ASSERT_TRUE(answer.look.has_value()) << name;
		EXPECT_EQ(*answer.look, look);
		EXPECT_EQ(answer.fields, ",\"view\":\"" + name + "\"");
		EXPECT_TRUE(answer.refusal.empty());
	}
	EXPECT_EQ(worldview::wallViewName(worldview::WallLook::ShortWalls), std::string("short"));
	EXPECT_EQ(worldview::wallViewName(worldview::WallLook::FullHeight), std::string("full"));
}

TEST(WallViewCommand, AnythingElseIsRefusedNamingTheViews) {
	for (const char* view : {"tall", "", "Short"}) {
		const world_sim::WallViewAnswer answer = world_sim::parseWallViewCommand(view);
		EXPECT_FALSE(answer.look.has_value()) << view;
		EXPECT_EQ(answer.refusal, std::string("wall-view: view='") + view + "' is not a wall view (short, full)");
	}
}

// Walls-with-height 10.2: the button's step goes through every view in order and from the last back to the first.
TEST(WallViewCommand, AStepGoesThroughEveryViewAndBackToTheFirst) {
	worldview::WallLook look = worldview::kWallLooks.front();
	for (std::size_t index = 1; index < worldview::kWallLooks.size(); ++index) {
		look = worldview::nextWallLook(look);
		EXPECT_EQ(look, worldview::kWallLooks[index]);
	}
	EXPECT_EQ(worldview::nextWallLook(look), worldview::kWallLooks.front());
}
