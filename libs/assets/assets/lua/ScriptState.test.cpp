// What every asset script runs under (ScriptState): the budget that ends a runaway.

#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/lua/ScriptState.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <filesystem>
#include <fstream>
#include <string>

using namespace assets;

namespace {

	constexpr int kFewInstructions = 100'000;

	std::string runWithin(ScriptState& state, const std::string& source, int instructions = kFewInstructions) {
		const ScriptState::Run run(state, instructions);
		return state.run(source, "folder/script.lua");
	}

} // namespace

// Catching the error buys nothing, and a coroutine, whose instructions Lua counts from zero, is not there to make.
TEST(ScriptStateTest, AScriptPastItsInstructionsEndsInAnErrorNamingItsLine) {
	const std::string past = "script.lua:2: the script ran past its budget of 100000 instructions";
	ScriptState		  state;
	for (const char* runaway : {
			 "local count = 0\nwhile true do count = count + 1 end",
			 "local function turn()\nwhile true do end end\nturn()",
		 }) {
		EXPECT_NE(runWithin(state, runaway).find(past), std::string::npos) << runaway << "\n" << runWithin(state, runaway);
	}
	for (const char* runaway : {
			 "while true do pcall(function() while true do end end) end",
			 "pcall(function() while true do end end) while true do end",
			 "while true do pcall(function() coroutine.wrap(function() while true do end end)() end) end",
			 "while true do pcall(string.gsub, 'x', 'x', function() while true do end end) end",
			 "table.sort({ 3, 2, 1 }, function() while true do end end)",
			 "return setmetatable({}, { __index = function() while true do end end }).x",
		 }) {
		EXPECT_NE(runWithin(state, runaway).find("ran past its budget"), std::string::npos) << runaway;
	}
	EXPECT_NE(runWithin(state, "coroutine.wrap(function() while true do end end)()").find("global 'coroutine'"), std::string::npos);
	EXPECT_EQ(runWithin(state, "for index = 1, 1000 do end"), "") << "each run has a budget of its own";
}

TEST(ScriptStateTest, AScriptPastItsMemoryEndsInAnError) {
	ScriptState state;
	EXPECT_NE(runWithin(state, "local held = 'x' while true do held = held .. held end").find("held more than its budget of 64 MiB"), std::string::npos);
	EXPECT_EQ(runWithin(state, "local held = {} for index = 1, 1000 do held[index] = index .. '' end"), "") << "and the state runs on";
}

// At load a runaway is one error against its item, naming the script, and what it wrote first is dropped.
TEST(ScriptStateTest, ARunawayScriptIsALoadErrorNamingTheAssetAndTheScript) {
	const test_support::TempFolder temporary{"runaway-scripts"};
	const auto					   write = [&](const char* folder, const char* script, const char* body, const std::string& source) {
		std::filesystem::create_directories(temporary.path() / folder);
		std::ofstream(temporary.path() / folder / script) << source;
		std::ofstream(temporary.path() / folder / (std::string(folder) + ".xml"))
			<< "<AssetDefinitions><AssetDef><defName>" << folder << "</defName>" << body << "</AssetDef></AssetDefinitions>";
	};
	write(
		"Plant", "grow.lua", "<assetType>procedural</assetType><generator><scriptPath>grow.lua</scriptPath></generator>",
		"asset:setCollisionRect(1, 1, 0, 0)\nwhile true do end"
	);
	write(
		"Shelf", "boards.lua", "<assetType>parts</assetType><partsScript>boards.lua</partsScript>",
		"asset:place{ part = 'nowhere' }\nwhile true do end"
	);
	ASSERT_TRUE(loadShippedViewConfig());
	AssetRegistry& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	registry.loadDefinitionsFromFolder(temporary.path().string(), AssetChecks::Game);
	std::string errors;
	for (const ValidationIssue& issue : registry.getValidationReport().issues) {
		errors += issue.defName + ": " + issue.message + "\n";
	}
	EXPECT_EQ(registry.getValidationReport().issues.size(), 2U) << errors;
	EXPECT_NE(errors.find("Plant: "), std::string::npos) << errors;
	EXPECT_NE(errors.find("grow.lua:2: the script ran past its budget"), std::string::npos) << errors;
	EXPECT_NE(errors.find("Shelf: "), std::string::npos) << errors;
	EXPECT_NE(errors.find("boards.lua:2: the script ran past its budget"), std::string::npos) << errors;
	EXPECT_FALSE(registry.getDefinition("Plant")->collisionFor(0).blocks());
	registry.clearDefinitions();
}
