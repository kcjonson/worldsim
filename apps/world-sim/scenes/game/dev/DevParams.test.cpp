#include "scenes/game/dev/DevParams.h"

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <vector>

using world_sim::DevParam;

namespace {

	std::string refusal(const std::vector<DevParam>& declared, const std::map<std::string, std::string>& params) {
		return world_sim::devParamRefusal("verb", declared, params);
	}

	void expectTakes(const DevParam& declared, const std::vector<std::string>& values) {
		for (const std::string& value : values) {
			EXPECT_EQ(refusal({declared}, {{std::string(declared.name), value}}), "");
		}
	}

	void expectRefuses(const DevParam& declared, const std::vector<std::string>& values, const std::string& wanted) {
		for (const std::string& value : values) {
			EXPECT_EQ(refusal({declared}, {{std::string(declared.name), value}}), "verb: " + std::string(declared.name) + "='" + value + "' is not " + wanted);
		}
	}

} // namespace

TEST(DevParams, RefusesAParameterNotDeclaredAndARequiredOneLeftOut) {
	const std::vector<DevParam> declared{DevParam::id("colonist").required(), DevParam::text("at")};
	EXPECT_EQ(refusal(declared, {{"id", "7"}}), "verb: unknown parameter 'id' (it takes colonist, at)");
	EXPECT_EQ(refusal(declared, {{"at", "1,2"}}), "verb: missing colonist=");
	EXPECT_EQ(refusal(declared, {{"colonist", "7"}}), "");
	EXPECT_EQ(refusal({}, {{"x", "1"}}), "verb: unknown parameter 'x' (it takes none)");
	EXPECT_EQ(refusal({}, {}), "");
}

TEST(DevParams, HoldsAValueToItsKind) {
	expectTakes(DevParam::text("name"), {"", "anything <at> all"});
	expectTakes(DevParam::flag("on"), {"1", "on", "true", "yes", "0", "off", "false", "no"});
	expectRefuses(DevParam::flag("on"), {"", "2", "maybe", "1 "}, "1 or 0 (on/off, true/false, yes/no)");
	expectTakes(DevParam::id("host"), {"0", "18446744073709551615"});
	expectRefuses(DevParam::id("host"), {"", "-1", "Bob", "7x", "18446744073709551616"}, "an id");
}

TEST(DevParams, HoldsANumberToItsRangeWithItsEndsInside) {
	expectTakes(DevParam::whole("n", 1.0, 500.0), {"1", "500"});
	expectRefuses(DevParam::whole("n", 1.0, 500.0), {"", "0", "-1", "501", "3000000000", "2.5", "1e2"}, "a whole number from 1 to 500");
	expectTakes(DevParam::whole("n"), {"0", "1000000"});
	expectRefuses(DevParam::whole("n"), {"1000001", "3000000000", "99999999999999999999"}, "a whole number from 0 to 1000000");
	expectTakes(DevParam::number("t", 0.0, 1.0), {"0", "0.5", "1"});
	expectRefuses(DevParam::number("t", 0.0, 1.0), {"", "-0.1", "1.01", "nan", "half", "0.5x"}, "a number from 0 to 1");
	expectRefuses(DevParam::number("scatter", 0.0), {"-1", "inf"}, "a number, 0 or more");
	expectTakes(DevParam::number("turn"), {"-90", "1e30"});
	expectRefuses(DevParam::number("turn"), {"inf", "left"}, "a number");
}

TEST(DevParams, AVerbReadsOnlyWhatItDeclares) {
	const std::string						 name = "verb";
	const std::map<std::string, std::string> params{{"at", "1,2"}};
	const std::vector<DevParam>				 declared{DevParam::text("at"), DevParam::text("def")};
	const world_sim::DevCall				 call{.name = name, .params = params, .declared = declared};
	EXPECT_EQ(world_sim::param(call, "at", "0,0"), "1,2");
	EXPECT_EQ(world_sim::param(call, "def", "Wood"), "Wood");
	EXPECT_TRUE(world_sim::hasParam(call, "at"));
	EXPECT_FALSE(world_sim::hasParam(call, "def"));

	GTEST_FLAG_SET(death_test_style, "threadsafe");
	EXPECT_DEBUG_DEATH((void)world_sim::param(call, "turn"), "does not declare");
	EXPECT_DEBUG_DEATH((void)world_sim::hasParam(call, "turn"), "does not declare");
}
