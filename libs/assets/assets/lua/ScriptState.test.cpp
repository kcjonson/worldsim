// What every asset script runs under (ScriptState): the budget that ends a runaway, and the sandbox.

#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/PartsAsset.h"
#include "assets/figure/FigureCover.h"
#include "assets/lua/LuaEngine.h"
#include "assets/lua/ScriptState.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace assets;

namespace {

	constexpr int kFewInstructions = 100'000;

	// Why it failed, or kRan.
	const std::string kRan = "(it ran)";

	// hold(count) answers a table that holds half a mebibyte for each of count.
	const std::string kHold = "local half = 'x' while #half < 2 ^ 19 do half = half .. half end\n"
							  "local function hold(count) local held = {} for index = 1, count do held[index] = half .. index end return held end\n";

	std::string runWithin(ScriptState& state, const std::string& source, int instructions = kFewInstructions) {
		const ScriptState::Run run(state, instructions);
		return state.run(source, "folder/script.lua").value_or(kRan);
	}

	std::string runOnce(const std::string& source) {
		ScriptState state;
		return runWithin(state, source);
	}

	struct Script {
		std::filesystem::path file;

		Script(const test_support::TempFolder& folder, const std::string& source)
			: file(folder.path() / "script.lua") {
			std::ofstream(file) << source;
		}

		[[nodiscard]] std::string asGenerator() const {
			LuaEngine engine;
			EXPECT_TRUE(engine.initialize());
			GeneratedAsset drawn;
			const bool	   ran = engine.executeGenerator(file.string(), GenerationContext{}, GeneratorParams{}, drawn);
			EXPECT_TRUE(ran || drawn.paths.empty()) << "what it drew before it failed is not kept";
			return ran ? kRan : engine.getLastError();
		}

		[[nodiscard]] std::string asParts() const {
			PartsAuthored authored;
			return runPartsScript(file, authored).value_or(kRan);
		}

		[[nodiscard]] std::string asCover() const {
			UseCover cover;
			cover.script = file;
			const CoverSpread spread = CoverScript(cover).spread(CoverSleeper{}, 1);
			return spread.error.empty() ? kRan : spread.error;
		}
	};

	struct LoadIssues {
		std::string all; ///< a line each, "def: message (context)"
		size_t		count = 0;
	};

	LoadIssues loadIssues(const std::filesystem::path& folder) {
		EXPECT_TRUE(loadShippedViewConfig());
		AssetRegistry& registry = AssetRegistry::Get();
		registry.clearDefinitions();
		registry.loadDefinitionsFromFolder(folder.string(), AssetChecks::Game);
		LoadIssues issues;
		for (const ValidationIssue& issue : registry.getValidationReport().issues) {
			issues.all += issue.defName + ": " + issue.message + " (" + issue.context + ")\n";
			++issues.count;
		}
		return issues;
	}

	void writeDef(const test_support::TempFolder& folder, const std::string& name, const std::string& body) {
		std::filesystem::create_directories(folder.path() / name);
		std::ofstream(folder.path() / name / (name + ".xml"))
			<< "<AssetDefinitions><AssetDef><defName>" << name << "</defName>" << body << "</AssetDef></AssetDefinitions>";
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
			 "return pcall(function() while true do end end)",
		 }) {
		EXPECT_NE(runWithin(state, runaway).find("ran past its budget"), std::string::npos) << runaway;
	}
	EXPECT_NE(runWithin(state, "coroutine.wrap(function() while true do end end)()").find("global 'coroutine'"), std::string::npos);
	EXPECT_NE(
		runWithin(state, "xpcall(function() while true do end end, function() while true do end end)").find("global 'xpcall'"), std::string::npos
	);
	EXPECT_EQ(runWithin(state, "for index = 1, 1000 do end"), kRan) << "each run has a budget of its own";
}

TEST(ScriptStateTest, AScriptPastItsMemoryEndsInAnError) {
	ScriptState state;
	const std::string half = "local half = 'x' while #half < 2 ^ 19 do half = half .. half end\n";
	for (const auto& [runaway, error] : {
			 std::pair{"local held = {} while true do held[#held + 1] = half .. #held end", "held more than its budget of 64 MiB"},
			 std::pair{"local held = {} return pcall(function() while true do held[#held + 1] = half .. #held end end)", "held more than its budget of 64 MiB"},
			 std::pair{"while true do half = half .. half end", "a string longer than 1 MiB"},
			 std::pair{"while true do pcall(table.concat, { half, half, half }) end", "a string longer than 1 MiB"},
			 std::pair{"while true do local copy = half .. 'x' end", "allocated more than its budget of 1024 MiB in all"},
		 }) {
		const std::string failure = runWithin(state, half + runaway);
		EXPECT_NE(failure.find(error), std::string::npos) << runaway << "\n" << failure;
	}
	EXPECT_EQ(runWithin(state, "local held = {} for index = 1, 1000 do held[index] = index .. '' end"), kRan) << "and the state runs on";
}

// Just under its memory a run gets a whole collection for every few allocations, which no other limit counts.
TEST(ScriptStateTest, AScriptThatKeepsItsMemoryFullEndsInAnError) {
	ScriptState		  filled;
	const std::string full = runWithin(filled, kHold + "local held = hold(126) while true do local dropped = {} end", ScriptState::kLoadInstructions);
	EXPECT_NE(full.find("filled its budget of 64 MiB more than 64 times"), std::string::npos) << full;
	ScriptState roomy;
	EXPECT_EQ(runWithin(roomy, kHold + "local held = hold(90) for index = 1, 1800 do local dropped = half .. index end"), kRan)
		<< "one with 45 MiB held may still allocate all it is allowed";
}

// sol2 takes references in noexcept code, and on Windows a memory error raised there can end the process.
TEST(ScriptStateTest, AReferenceTakesNoMemoryInARun) {
	ScriptState				 state;
	const ScriptState::Run	 run(state);
	lua_State* const		 lua = state.lua().lua_state();
	std::vector<sol::object> references;
	const auto				 bytesHeld = [lua] { return lua_gc(lua, LUA_GCCOUNT) * 1024 + lua_gc(lua, LUA_GCCOUNTB); };
	const int				 before = bytesHeld();
	for (int index = 0; index < 60; ++index) {
		references.push_back(sol::make_object(lua, index));
	}
	EXPECT_EQ(bytesHeld(), before);
}

#ifdef _MSC_VER
// Lua raises an error with longjmp, which on Windows destroys what the C++ frames it crosses hold. Compiled with /EHsc it
// doesn't, in Debug either, and an optimized build can destroy what was never made: this folder is compiled with /EHs.
TEST(ScriptStateTest, ALuaErrorDestroysWhatItsBindingHolds) {
	static int alive = 0;
	struct Held {
		Held() { ++alive; }
		~Held() { --alive; }
	};
	const lua_CFunction raising = [](lua_State* lua) {
		const Held held;
		lua_pushnil(lua);
		return lua_error(lua);
	};
	ScriptState state;
	lua_register(state.lua().lua_state(), "raising", raising);
	EXPECT_EQ(runWithin(state, "for index = 1, 10 do pcall(raising) end"), kRan);
	EXPECT_EQ(alive, 0);
}
#endif

// Lua runs no finalizer in the collection it makes when memory runs out, so a dropped colour with one would count as held.
TEST(ScriptStateTest, DroppedColoursAndVectorsAreNotHeld) {
	LuaEngine engine;
	ASSERT_TRUE(engine.initialize());
	for (const char* dropped : {"Color.rgb(1, 1, 1)", "Vec2.new(1, 1)"}) {
		EXPECT_EQ(
			runWithin(engine.state(), kHold + "local held = hold(120) for index = 1, 100000 do local dropped = " + dropped + " end", ScriptState::kLoadInstructions), kRan
		) << dropped;
	}
}

TEST(ScriptStateTest, AScriptPastItsVerticesEndsInAnError) {
	const test_support::TempFolder temporary{"script-vertices"};
	const std::string			   path = "local path = Path() for index = 1, 100000 do path:addVertex(index, 0) end\n";
	const std::string			   add = "for index = 1, 60 do asset:addPath(path) end";
	for (const std::string& runaway : {path + add, path + "return pcall(function() " + add + " end)"}) {
		const std::string failure = Script(temporary, runaway).asGenerator();
		EXPECT_NE(failure.find("script.lua:2: the script added more than its budget of 5000000 vertices"), std::string::npos) << failure;
	}
}

// error() takes any value, and only a string is a message.
TEST(ScriptStateTest, AScriptThatRaisesNoMessageFailsAndSaysSo) {
	const test_support::TempFolder temporary{"script-raises"};
	for (const auto& [raising, error] : {
			 std::pair{"error()", "the script raised nil, not a message"},
			 std::pair{"error({})", "the script raised a table, not a message"},
			 std::pair{"error(setmetatable({}, { __tostring = function() while true do end end }))", "the script raised a table, not a message"},
			 std::pair{"error('', 0)", "the script raised an empty message"},
		 }) {
		const Script script(temporary, raising);
		for (const std::string& failure : {script.asGenerator(), script.asParts(), script.asCover()}) {
			EXPECT_NE(failure.find(error), std::string::npos) << raising << "\n" << failure;
		}
	}
}

// Reading a table with a metatable can run the script's code from inside C, where a loop is out of the count's reach. So is
// a loop over the length of a table with gaps, which Lua can take for 2^61.
TEST(ScriptStateTest, ATableWithAMetatableIsNotReadFromC) {
	for (const char* call : {"insert(claim, 1)", "remove(claim)", "concat(claim)", "sort(claim)", "unpack(claim)"}) {
		const std::string failure = runOnce(std::string("local claim = setmetatable({}, { __len = function() return 2 ^ 53 end }) table.") + call);
		EXPECT_NE(failure.find("a table with a metatable"), std::string::npos) << call << "\n" << failure;
	}
	std::string gaps = "local gaps = { ";
	for (int power = 0; power < 62; ++power) {
		gaps += "[1 << " + std::to_string(power) + "] = 1, ";
	}
	for (const char* call : {"insert(gaps, 1, 1)", "remove(gaps, 1)", "concat(gaps)", "sort(gaps)", "unpack(gaps)"}) {
		const std::string failure = runOnce(gaps + "} table." + call);
		EXPECT_NE(failure.find("a table with gaps"), std::string::npos) << call << "\n" << failure;
	}
	EXPECT_EQ(runOnce(R"lua(
local list = { 3, 1 }
table.insert(list, 2)
table.sort(list, function(a, b) return a > b end)
assert(table.concat(list, " ") == "3 2 1" and table.remove(list) == 1 and select("#", table.unpack(list)) == 2)
assert(select(2, pcall(table.insert, nil, 1)):find("bad argument #1"))
)lua"), kRan);

	const test_support::TempFolder temporary{"script-metatables"};
	const std::string			   loops = "local loops = setmetatable({}, { __index = function() while true do end end, __len = function() return 2 ^ 53 end })\n";
	for (const char* call : {"asset:place(loops)", "asset:addPart{ name = 'a', footprint = loops }", "asset:addUseArea{ name = 'a', shapes = { loops } }"}) {
		const std::string failure = Script(temporary, loops + call).asParts();
		EXPECT_NE(failure.find("a table with a metatable"), std::string::npos) << call << "\n" << failure;
	}
	for (const char* call : {"cloth:cut(loops)", "cloth:cut{ points = loops }", "cloth:cut{ points = { loops, loops, loops } }", "cloth:loft{ rings = loops }"}) {
		const std::string failure = Script(temporary, loops + call).asCover();
		EXPECT_NE(failure.find("a table with a metatable"), std::string::npos) << call << "\n" << failure;
	}
	EXPECT_NE(Script(temporary, "cloth:cut(Path())").asCover().find("is a userdata, not a table"), std::string::npos);
	EXPECT_NE(Script(temporary, "asset:addUseArea{ name = 'a', shapes = { 1 } }").asParts().find("is a number, not a table"), std::string::npos);
	EXPECT_NE(
		Script(temporary, "local list = {} for index = 1, 100000 do list[index] = 0 end cloth:cut{ points = list }").asCover().find("more than 8192 points"),
		std::string::npos
	);
	EXPECT_NE(Script(temporary, "while true do asset:place{ part = 'leg' } end").asParts().find("wrote more than 10000"), std::string::npos);
}

// Lua makes its string hash's seed, and a pivot for a lopsided sort, from the time and addresses. vcpkg's overlay port
// takes both out, so these hold on every launch and platform.
TEST(ScriptStateTest, TheOrderOfPairsAndOfSortIsTheSameOnEveryLaunch) {
	EXPECT_EQ(runOnce(R"lua(
local names = {}
for name in pairs({ trunk = 1, leaf = 1, root = 1, bark = 1, twig = 1, moss = 1, seed = 1, cone = 1 }) do names[#names + 1] = name end
error(table.concat(names, " "), 0)
)lua"), "cone trunk moss seed root twig bark leaf");
	ScriptState lopsided;
	// The comparison settles the values as it is asked, so that each split is as lopsided as it can be.
	EXPECT_EQ(runWithin(lopsided, R"lua(
local count, solid, candidate = 1000, 0, 0
local value, order = {}, {}
for index = 1, count do value[index], order[index] = count + 1, index end
table.sort(order, function(a, b)
	if a ~= b and value[a] > count and value[b] > count then
		solid = solid + 1
		value[a == candidate and a or b] = solid
	end
	if value[a] > count then candidate = a elseif value[b] > count then candidate = b end
	return value[a] < value[b]
end)
local sum = 0
for index = 1, count do sum = (sum * 31 + value[index]) % 1000000007 end
error(tostring(sum), 0)
)lua", 50'000'000), "638166184");
}

// Lua stops nested C calls at a count, which a Debug build has to reach before its frames fill the stack: a main thread's
// and a load worker's are 1 MB on Windows.
TEST(ScriptStateTest, RecursionThroughACFunctionIsAnErrorAndNotACrash) {
	const auto recurse = [] {
		std::string outcomes;
		for (const char* source : {
				 "local function again() return pcall(again) end again()",
				 "local function again() table.sort({ 2, 1 }, function(a, b) again() return a < b end) end again()",
				 "local function again() return (string.gsub('x', 'x', again)) end again()",
				 "local loop = setmetatable({}, { __index = function(self, key) return self[key .. 'x'] end }) return loop.x",
			 }) {
			const std::string outcome = runOnce(source);
			outcomes += outcome == kRan ? "ran, " : outcome.find("C stack overflow") != std::string::npos ? "overflow, " : outcome + ", ";
		}
		return outcomes;
	};
	const std::string expected = "ran, overflow, overflow, overflow, "; // the pcall catches its own
	EXPECT_EQ(recurse(), expected);
	std::string onWorker;
	std::thread([&] { onWorker = recurse(); }).join();
	EXPECT_EQ(onWorker, expected);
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
	EXPECT_EQ(runOnce("assert(('x').dump == nil and ('x').rep == nil)"), kRan) << "nor through a string";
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
	EXPECT_EQ(runOnce("local meta = {} assert(getmetatable(setmetatable({}, meta)) == meta and getmetatable('') == nil)"), kRan);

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
)lua"), kRan);
}

// At load a runaway is one error against its item, naming the script, and what it wrote first is dropped. They run past the
// memory budget, which takes a moment where the instructions take seconds.
TEST(ScriptStateTest, ARunawayScriptIsALoadErrorNamingTheAssetAndTheScript) {
	const test_support::TempFolder temporary{"runaway-scripts"};
	const auto					   writeScript = [&](const char* folder, const char* script, const std::string& source) {
		std::ofstream(temporary.path() / folder / script) << source;
	};
	const std::string hoard = "\nlocal long = 'x' while #long < 2 ^ 19 do long = long .. long end\n"
							  "local held = {} for index = 1, 200 do held[index] = long .. index end";
	writeDef(temporary, "Plant", "<assetType>procedural</assetType><generator><scriptPath>grow.lua</scriptPath></generator>");
	writeScript("Plant", "grow.lua", "asset:setCollisionRect(1, 1, 0, 0)" + hoard);
	writeDef(temporary, "Shelf", "<assetType>parts</assetType><partsScript>boards.lua</partsScript>");
	writeScript("Shelf", "boards.lua", "asset:place{ part = 'nowhere' }" + hoard);
	writeDef(
		temporary, "Tree",
		"<assetType>procedural</assetType><generator><scriptPath>branch.lua</scriptPath></generator><ageClasses>"
		"<ageClass name=\"sapling\" weight=\"0.25\" variants=\"4\"/><ageClass name=\"mature\" weight=\"0.75\" variants=\"8\"/></ageClasses>"
	);
	writeScript("Tree", "branch.lua", hoard);
	const LoadIssues issues = loadIssues(temporary.path());
	EXPECT_EQ(issues.count, 3U) << "one an item, whatever its variants\n" << issues.all;
	for (const auto& [item, script] : {std::pair{"Plant: ", "grow.lua"}, std::pair{"Shelf: ", "boards.lua"}, std::pair{"Tree: ", "branch.lua"}}) {
		const size_t	  at = issues.all.find(item);
		const std::string line = at == std::string::npos ? "" : issues.all.substr(at, issues.all.find('\n', at) - at);
		EXPECT_NE(line.find("the script held more than its budget of 64 MiB"), std::string::npos) << issues.all;
		EXPECT_NE(line.find(script), std::string::npos) << issues.all;
	}
	EXPECT_FALSE(AssetRegistry::Get().getDefinition("Plant")->collisionFor(0).blocks());
	AssetRegistry::Get().clearDefinitions();
}

// The game stops at a load error and shows its message, so each says what is wrong, and once.
TEST(ScriptStateTest, AGeneratorThatCannotRunIsOneLoadErrorSayingWhy) {
	const test_support::TempFolder temporary{"no-generator"};
	writeDef(temporary, "Bare", "<assetType>procedural</assetType>");
	writeDef(temporary, "Unknown", "<assetType>procedural</assetType><generator><name>Nobody</name></generator>");
	const std::string gone = "<assetType>procedural</assetType><generator><scriptPath>gone.lua</scriptPath></generator>";
	writeDef(temporary, "Gone", gone);
	writeDef(temporary, "GoneTree", gone + "<ageClasses><ageClass name=\"mature\" weight=\"1\" variants=\"4\"/></ageClasses>");
	const LoadIssues issues = loadIssues(temporary.path());
	EXPECT_EQ(issues.count, 4U) << issues.all;
	for (const char* expected : {
			 "Bare: its generator failed: it has no <generator> with a <scriptPath> or a <name>", "Unknown: its generator failed: no generator is named 'Nobody'",
			 "Gone: Generator script does not exist", "GoneTree: Generator script does not exist"
		 }) {
		EXPECT_NE(issues.all.find(expected), std::string::npos) << expected << "\n" << issues.all;
	}
	AssetRegistry::Get().clearDefinitions();
}
