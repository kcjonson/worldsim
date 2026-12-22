// What every asset script runs under (ScriptState): the budget that ends a runaway, and the sandbox.

#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/lua/LuaEngine.h"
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

	std::string runOnce(const std::string& source) {
		ScriptState state;
		return runWithin(state, source);
	}

} // namespace

// Catching the error buys nothing. The two ways out of the count are not there to use: a coroutine, whose instructions
// Lua counts from zero, and xpcall, whose handler Lua runs uncounted.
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
	EXPECT_NE(
		runWithin(state, "xpcall(function() while true do end end, function() while true do end end)").find("global 'xpcall'"), std::string::npos
	);
	EXPECT_EQ(runWithin(state, "for index = 1, 1000 do end"), "") << "each run has a budget of its own";
}

TEST(ScriptStateTest, AScriptPastItsMemoryEndsInAnError) {
	ScriptState state;
	EXPECT_NE(runWithin(state, "local held = 'x' while true do held = held .. held end").find("held more than its budget of 64 MiB"), std::string::npos);
	EXPECT_EQ(runWithin(state, "local held = {} for index = 1, 1000 do held[index] = index .. '' end"), "") << "and the state runs on";
}

// The sandbox is a list of what a script has, so this is all of it: anything more is a decision to make here.
TEST(ScriptStateTest, AScriptHasTheListedGlobalsAndNoOthers) {
	const std::string listed = runOnce(R"lua(
local names = {}
for name, value in pairs(_G) do
	if type(value) == "table" and value ~= _G then
		for field in pairs(value) do names[#names + 1] = name .. "." .. field end
	else
		names[#names + 1] = name
	end
end
table.sort(names)
error(table.concat(names, " "), 0)
)lua");
	EXPECT_EQ(
		listed.substr(0, listed.find('\n')),
		"_G assert error getmetatable ipairs "
		"math.abs math.acos math.asin math.atan math.ceil math.cos math.deg math.exp math.floor math.fmod math.huge math.log math.max "
		"math.maxinteger math.min math.mininteger math.modf math.pi math.rad math.random math.randomseed math.sin math.sqrt math.tan "
		"math.tointeger math.type math.ult "
		"next pairs pcall rawequal rawget rawlen rawset select setmetatable "
		"string.byte string.char string.find string.format string.gmatch string.gsub string.len string.lower string.match string.reverse "
		"string.sub string.upper "
		"table.concat table.insert table.remove table.sort table.unpack "
		"tonumber tostring type"
	);
	EXPECT_EQ(runOnce("assert(('x').dump == nil and ('x').rep == nil)"), "") << "nor through a string";
}

TEST(ScriptStateTest, BytecodeIsRefused) {
	sol::state plain;
	plain.open_libraries(sol::lib::base, sol::lib::string);
	const std::string bytecode = plain.script("return string.dump(function() return 1 end)").get<std::string>();
	ASSERT_EQ(bytecode.substr(1, 3), "Lua");
	const std::string failure = runOnce(bytecode);
	EXPECT_NE(failure.find("attempt to load a binary chunk"), std::string::npos) << failure;
}

// Lua turns hooks off while a finalizer runs, so a loop in one would never end. A script can put none on a table, and
// can neither reach nor replace a bound object's, which is its C++ destructor.
TEST(ScriptStateTest, AScriptCannotReachAFinalizer) {
	EXPECT_NE(runOnce("setmetatable({}, { __gc = function() while true do end end })").find("cannot set __gc"), std::string::npos);
	EXPECT_NE(runOnce("setmetatable({}, { __close = function() end })").find("cannot set __close"), std::string::npos);
	EXPECT_EQ(runOnce("local meta = {} assert(getmetatable(setmetatable({}, meta)) == meta and getmetatable('') == nil)"), "");

	LuaEngine engine;
	ASSERT_TRUE(engine.initialize());
	EXPECT_EQ(runWithin(engine.state(), R"lua(
for _, object in ipairs({ Path(), Color.rgba(1, 1, 1, 1), Vec2.new(1, 2) }) do
	assert(getmetatable(object) == nil and object.__gc == nil and object.__index == nil)
	assert(not pcall(function() object.__gc = function() end end))
end
Color.__gc = function() while true do end end -- its own table's, not the type's
for index = 1, 1000 do Color.rgba(1, 1, 1, 1) end
for name in pairs(_G) do assert(not name:find("^sol")) end
assert(Asset == nil)
local path = Path()
path:addVertex(1, 2)
assert(path.isClosed and Vec2.new(3, 4):length() == 5 and Color.rgb(1, 0, 0).a == 1)
assert(path.vertices == nil and path.fillColor == nil) -- a path's own storage, which moves as it grows
)lua"), "");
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
