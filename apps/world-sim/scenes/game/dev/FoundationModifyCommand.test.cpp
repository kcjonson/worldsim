#include "scenes/game/dev/FoundationModifyCommand.h"
#include "scenes/game/LandingTestPoints.test.h"

#include <gtest/gtest.h>

#include <map>
#include <string>

TEST(FoundationModifyCommand, ReadsTheTargetTheChainAndTheMode) {
	std::string error;
	const auto	addition = world_sim::parseFoundationModifyCommand({{"id", "7"}, {"pts", "10,2;14,2;14,8;10,8"}}, {}, error);
	ASSERT_TRUE(addition.has_value()) << error;
	EXPECT_EQ(addition->target, 7U);
	ASSERT_EQ(addition->chain.size(), 4U);
	EXPECT_EQ(addition->chain[2], world_sim::testing::fromLanding(14.0, 8.0));
	EXPECT_FALSE(addition->subtract) << "left out, it adds";

	const auto cut = world_sim::parseFoundationModifyCommand({{"id", "7"}, {"pts", "7,0;10,4"}, {"subtract", "1"}}, {}, error);
	ASSERT_TRUE(cut.has_value()) << error;
	EXPECT_TRUE(cut->subtract);
	EXPECT_FALSE(world_sim::parseFoundationModifyCommand({{"id", "7"}, {"pts", "7,0;10,4"}, {"subtract", "0"}}, {}, error)->subtract);
}

TEST(FoundationModifyCommand, RefusesWhatItCannotRead) {
	std::string error;
	EXPECT_FALSE(world_sim::parseFoundationModifyCommand({{"pts", "7,0;10,4"}}, {}, error).has_value());
	EXPECT_EQ(error, "foundation-modify: id must be a foundation id");
	EXPECT_FALSE(world_sim::parseFoundationModifyCommand({{"id", "0"}, {"pts", "7,0;10,4"}}, {}, error).has_value());
	EXPECT_FALSE(world_sim::parseFoundationModifyCommand({{"id", "7x"}, {"pts", "7,0;10,4"}}, {}, error).has_value());

	EXPECT_FALSE(world_sim::parseFoundationModifyCommand({{"id", "7"}, {"pts", "7,0"}}, {}, error).has_value());
	EXPECT_NE(error.find("foundation-modify"), std::string::npos) << error;

	EXPECT_FALSE(world_sim::parseFoundationModifyCommand({{"id", "7"}, {"pts", "7,0;10,4"}, {"subtract", "yes"}}, {}, error).has_value());
	EXPECT_EQ(error, "foundation-modify: subtract must be 0 or 1");
}

TEST(FoundationModifyCommand, AnswersTheOutcome) {
	const std::string rejected =
		world_sim::foundationModifyJson({.ok = false, .reason = "finish the pending removal first", .target = 3}, true);
	EXPECT_EQ(
		rejected,
		R"({"status":"rejected","verb":"foundation-modify","subtract":true,"reason":"finish the pending removal first","target":3,"extension":0,"removal":0,"entity":0,"area":0.000})"
	);
	const std::string placed =
		world_sim::foundationModifyJson({.ok = true, .target = 3, .extension = 4, .entity = 12, .areaSquareMeters = 124.0F}, false);
	EXPECT_NE(placed.find(R"("status":"ok")"), std::string::npos) << placed;
	EXPECT_NE(placed.find(R"("extension":4)"), std::string::npos) << placed;
	EXPECT_NE(placed.find(R"("area":124.000)"), std::string::npos) << placed;
}
