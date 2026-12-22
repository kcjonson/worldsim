#include "scenes/game/dev/DevParams.h"

#include <gtest/gtest.h>

#include <map>
#include <string>

namespace {

	std::string refusal(const std::string& verb, const std::map<std::string, std::string>& params) {
		return world_sim::devParamRefusal(verb, params);
	}

} // namespace

TEST(DevParams, KillRefusesAParameterItDoesNotKnowAndAMissingOne) {
	EXPECT_EQ(refusal("kill", {{"id", "7"}}), "kill: unknown parameter 'id' (it takes colonist)");
	EXPECT_EQ(refusal("kill", {}), "kill: missing colonist=");
	EXPECT_EQ(refusal("kill", {{"colonist", "Bob"}}), "kill: colonist='Bob' is not an id");
	EXPECT_EQ(refusal("kill", {{"colonist", "7"}}), "");
}

TEST(DevParams, RefusesAValueOfTheWrongKind) {
	EXPECT_EQ(refusal("walls", {{"host", "<x>"}}), "walls: host='<x>' is not an id");
	EXPECT_EQ(refusal("foundation", {{"built", "maybe"}}), "foundation: built='maybe' is not 1 or 0 (on/off, true/false, yes/no)");
	EXPECT_EQ(refusal("time", {{"speed", "fast"}}), "time: speed='fast' is not a whole number, 0 or more");
	EXPECT_EQ(refusal("spawn", {{"def", "Flora_TreeOak"}, {"n", "0"}}), "spawn: n='0' is not a whole number, 1 or more");
	EXPECT_EQ(refusal("storage", {{"min", "-1"}}), "storage: min='-1' is not a whole number, 0 or more");
	EXPECT_EQ(refusal("need", {{"colonist", "1"}, {"need", "Hunger"}, {"value", "200"}}), "need: value='200' is not a number from 0 to 100");
	EXPECT_EQ(refusal("view-config", {{"x", "1"}}), "view-config: unknown parameter 'x' (it takes none)");
}

// The calls the developer client, the scenarios, and scripts/perf make.
TEST(DevParams, TakesTheCallsItsCallersMake) {
	EXPECT_EQ(refusal("colonist", {{"at", "1,2"}, {"n", "2"}, {"name", "Eve"}, {"height", "1.9"}, {"turn", "90"}}), "");
	EXPECT_EQ(refusal("give", {{"material", "Wood"}, {"n", "10"}, {"where", "site"}, {"at", "1,2"}}), "");
	EXPECT_EQ(refusal("spawn", {{"def", "StorageBox"}, {"at", "1,2"}, {"n", "1"}, {"scatter", "0"}, {"turn", "30"}}), "");
	EXPECT_EQ(refusal("test-base", {{"at", "0,0"}, {"buildings", "12"}}), "");
	EXPECT_EQ(refusal("reveal", {{"on", "1"}}), "");
	EXPECT_EQ(refusal("freebuild", {{"on", "0"}}), "");
	EXPECT_EQ(refusal("sight", {{"reset", "1"}}), "");
	EXPECT_EQ(refusal("mark", {{"clear", "1"}}), "");
	EXPECT_EQ(refusal("select", {{"entity", "12"}}), "");
}

TEST(DevParams, RefusesAVerbWithNoTable) {
	EXPECT_NE(refusal("teleprot", {}), "");
}
