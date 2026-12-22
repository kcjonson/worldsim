#include "assets/lua/ScriptState.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <initializer_list>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace assets {

	namespace {

		// Everything of Lua's own that a script can name; the libraries' other functions are taken out, and so is
		// whatever a later Lua adds. Left out on purpose:
		// - load, loadfile, dofile, require, string.dump, string.pack and unpack: code or bytes from outside the script
		// - coroutine: a thread counts instructions from zero, so a script making them would never reach its budget
		// - xpcall: Lua leaves hooks off for a message handler called on the hook's own error, so a loop in one never ends
		// - string.rep and table.move: one call loops in C as long as its arguments say, out of the count hook's reach
		// - collectgarbage, print, warn, io, os, debug, package: the host's
		constexpr std::initializer_list<std::string_view> kGlobals = {
			"_G", "assert", "error", "getmetatable", "ipairs", "math", "next", "pairs", "pcall", "rawequal", "rawget",
			"rawlen", "rawset", "select", "setmetatable", "string", "table", "tonumber", "tostring", "type"
		};
		constexpr std::initializer_list<std::string_view> kMath = {
			"abs", "acos", "asin", "atan", "ceil", "cos", "deg", "exp", "floor", "fmod", "huge", "log", "max",
			"maxinteger", "min", "mininteger", "modf", "pi", "rad", "random", "randomseed", "sin", "sqrt", "tan",
			"tointeger", "type", "ult"
		};
		constexpr std::initializer_list<std::string_view> kString = {
			"byte", "char", "find", "format", "gmatch", "gsub", "len", "lower", "match", "reverse", "sub", "upper"
		};
		constexpr std::initializer_list<std::string_view> kTable = {"concat", "insert", "remove", "sort", "unpack"};

		constexpr size_t kMebibyte = 1024 * 1024;

		// The longest list a run's memory holds, at the 16 bytes Lua takes for an entry.
		constexpr size_t kLongestList = ScriptState::kRunBytes / 16;

		// More than any binding holds at once: a table it reads, that table's iterator, and what they hold, three deep.
		constexpr size_t kFreeReferences = 64;

		// Puts slots on the registry's list of free ones, which luaL_ref takes from before it grows the registry. sol2's
		// references and table iterators are noexcept, and on Windows a Lua error that leaves noexcept code can end the
		// process, so taking one must not need memory a run may not have.
		void reserveReferences(lua_State* state) {
			std::array<int, kFreeReferences> references{};
			for (int& reference : references) {
				lua_pushboolean(state, 1);
				reference = luaL_ref(state, LUA_REGISTRYINDEX);
			}
			for (const int reference : references) {
				luaL_unref(state, LUA_REGISTRYINDEX, reference);
			}
		}

		std::string heldTooMuch() {
			return "the script held more than its budget of " + std::to_string(ScriptState::kRunBytes / kMebibyte) + " MiB";
		}

		void keepOnly(sol::table table, std::initializer_list<std::string_view> allowed) {
			std::vector<std::string> refused;
			for (const auto& [key, value] : table) {
				const std::string name = key.as<std::string>();
				if (std::find(allowed.begin(), allowed.end(), name) == allowed.end()) {
					refused.push_back(name);
				}
			}
			for (const std::string& name : refused) {
				table[name] = sol::lua_nil;
			}
		}

		// Lua's getmetatable for tables, and nil for anything else: a bound object's metatable holds its C++ destructor.
		int getTableMetatable(lua_State* state) {
			luaL_checkany(state, 1);
			if (lua_type(state, 1) != LUA_TTABLE || lua_getmetatable(state, 1) == 0) {
				lua_pushnil(state);
				return 1;
			}
			luaL_getmetafield(state, 1, "__metatable");
			return 1;
		}

		// Lua's setmetatable without finalizers: Lua turns hooks off while one runs, so a loop in it would hang the host,
		// and it runs whenever the collector gets to it, in a later run or as the state closes.
		int setTableMetatable(lua_State* state) {
			luaL_checktype(state, 1, LUA_TTABLE);
			const int type = lua_type(state, 2);
			luaL_argexpected(state, type == LUA_TNIL || type == LUA_TTABLE, 2, "nil or table");
			lua_settop(state, 2);
			if (type == LUA_TTABLE) {
				for (const char* refused : {"__gc", "__close"}) {
					lua_pushstring(state, refused);
					if (lua_rawget(state, 2) != LUA_TNIL) {
						return luaL_error(state, "an asset script cannot set %s on a table", refused);
					}
					lua_pop(state, 1);
				}
			}
			if (luaL_getmetafield(state, 1, "__metatable") != LUA_TNIL) {
				return luaL_error(state, "cannot change a protected metatable");
			}
			lua_settop(state, 2);
			lua_setmetatable(state, 1);
			return 1;
		}

		// A function of Lua's table library, its upvalue, for tables whose length is one a list can have: it loops over that
		// length in C, out of the count hook's reach. A metatable can claim any length, and so can a table with gaps: Lua takes
		// 2^61 for the length of one with entries at the powers of two.
		int onPlainTable(lua_State* state) {
			luaL_checktype(state, 1, LUA_TTABLE);
			luaL_argcheck(state, lua_getmetatable(state, 1) == 0, 1, "a table with a metatable");
			luaL_argcheck(state, lua_rawlen(state, 1) <= kLongestList, 1, "a table with gaps, so with no length to go by");
			return lua_tocfunction(state, lua_upvalueindex(1))(state);
		}

	} // namespace

	// The error is the run's whatever the script does with it: from here every instruction raises it, so one that catches it
	// in a pcall and goes on is ended at its next instruction outside.
	void ScriptState::Usage::spend(std::string error) {
		if (spent.empty()) {
			spent = std::move(error);
		}
		lua_sethook(state, &endRun, LUA_MASKCOUNT, 1);
	}

	bool ScriptState::admits(Usage& use, size_t before, size_t newSize, bool newString) {
		if (newString && newSize > use.longestString) {
			use.spend("the script made a string longer than " + std::to_string(kStringBytes / kMebibyte) + " MiB");
			return false;
		}
		if (newSize > use.allocatable) {
			use.spend("the script allocated more than its budget of " + std::to_string(kRunAllocatedBytes / kMebibyte) + " MiB in all");
			return false;
		}
		if (newSize - before > use.mostHeld - std::min(use.held, use.mostHeld)) {
			// Lua collects and asks again before it gives up, so only the second refusal in a row is the run's end.
			if (use.refused) {
				use.spend(heldTooMuch());
			} else if (use.collections-- == 0) {
				use.spend("the script filled its budget of " + std::to_string(kRunBytes / kMebibyte) + " MiB more than " + std::to_string(kRunCollections) + " times");
				use.allocatable = 0; // one call of a C function can ask on and on, each time for another collection
			}
			use.refused = true;
			return false;
		}
		return true;
	}

	void* ScriptState::allocate(void* data, void* block, size_t oldSize, size_t newSize) {
		Usage&		 use = *static_cast<Usage*>(data);
		const size_t before = block != nullptr ? oldSize : 0;
		const bool	 newString = block == nullptr && oldSize == LUA_TSTRING; // for a new block Lua passes its kind there
		if (newSize == 0) {
			std::free(block);
			use.held -= before;
			return nullptr;
		}
		if (newSize > before && !admits(use, before, newSize, newString)) {
			return nullptr;
		}
		void* moved = std::realloc(block, newSize);
		if (moved == nullptr) {
			return nullptr;
		}
		use.held = use.held - before + newSize;
		if (newSize > before) {
			use.refused = false;
			use.allocatable -= newSize;
		}
		return moved;
	}

	// The count hook, first reached when the instructions run out. lua_error doesn't come back, so nothing here may be left
	// to destroy.
	void ScriptState::endRun(lua_State* state, lua_Debug* record) {
		void* data = nullptr;
		lua_getallocf(state, &data);
		Usage& use = *static_cast<Usage*>(data);
		if (use.spent.empty()) {
			lua_getinfo(state, "Sl", record);
			// The line itself: luaL_error would name the caller's.
			use.spend(
				std::string(record->short_src) + ":" + std::to_string(record->currentline) + ": the script ran past its budget of " +
				std::to_string(use.instructions) + " instructions"
			);
		}
		lua_pushnil(state); // failureAt says why; a message would take memory, which the run may have none of
		lua_error(state);
	}

	ScriptState::ScriptState()
		: usage(std::make_unique<Usage>()),
		  state(sol::default_at_panic, &ScriptState::allocate, usage.get()) {
		usage->state = state.lua_state();
		state.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
		randomSeed = state["math"]["randomseed"].get<sol::protected_function>();
		keepOnly(state.globals(), kGlobals);
		keepOnly(state["math"], kMath);
		keepOnly(state["string"], kString);
		keepOnly(state["table"], kTable);
		lua_register(state.lua_state(), "getmetatable", &getTableMetatable);
		lua_register(state.lua_state(), "setmetatable", &setTableMetatable);
		const sol::table tableLibrary = state["table"];
		for (const std::string_view name : kTable) {
			tableLibrary.push();
			lua_getfield(state.lua_state(), -1, name.data());
			lua_pushcclosure(state.lua_state(), &onPlainTable, 1);
			lua_setfield(state.lua_state(), -2, name.data());
			lua_pop(state.lua_state(), 1);
		}
	}

	void ScriptState::seedRandom(uint32_t seed) {
		randomSeed(seed);
	}

	sol::load_result ScriptState::compile(const std::string& source, const std::string& path) {
		return state.load(source, "@" + path, sol::load_mode::text);
	}

	std::optional<std::string> ScriptState::run(const std::string& source, const std::string& path) {
		const sol::load_result compiled = compile(source, path);
		if (std::optional<std::string> failure = failureOf(compiled)) {
			return failure;
		}
		return failureOf(compiled.get<sol::protected_function>()());
	}

	std::optional<std::string> ScriptState::failureOf(const sol::load_result& compiled) const {
		return failureAt(static_cast<int>(compiled.status()), compiled.stack_index());
	}

	std::optional<std::string> ScriptState::failureOf(const sol::protected_function_result& result) const {
		return failureAt(static_cast<int>(result.status()), result.stack_index());
	}

	std::optional<std::string> ScriptState::failureAt(int status, int index) const {
		if (!usage->spent.empty()) {
			return usage->spent;
		}
		if (status == LUA_OK) {
			return std::nullopt;
		}
		if (status == LUA_ERRMEM) {
			return heldTooMuch();
		}
		lua_State* lua = state.lua_state();
		const int  type = lua_type(lua, index); // error() takes any value, and only a string is a message
		if (type == LUA_TNIL) {
			return "the script raised nil, not a message";
		}
		if (type != LUA_TSTRING) {
			return std::string("the script raised a ") + lua_typename(lua, type) + ", not a message";
		}
		size_t		length = 0;
		const char* message = lua_tolstring(lua, index, &length);
		return length == 0 ? "the script raised an empty message" : std::string(message, length);
	}

	void ScriptState::spendVertices(size_t count) {
		if (count > usage->vertices) {
			luaL_where(state.lua_state(), 1);
			const std::string where = lua_tostring(state.lua_state(), -1);
			lua_pop(state.lua_state(), 1);
			usage->spend(where + "the script added more than its budget of " + std::to_string(kRunVertices) + " vertices");
			throw std::runtime_error(usage->spent);
		}
		usage->vertices -= count;
	}

	ScriptState::Run::Run(ScriptState& state, int instructions)
		: script(state) {
		Usage& use = *script.usage;
		reserveReferences(use.state);
		use.mostHeld = use.held + kRunBytes;
		use.longestString = kStringBytes;
		use.allocatable = kRunAllocatedBytes;
		use.vertices = kRunVertices;
		use.collections = kRunCollections;
		use.instructions = instructions;
		use.refused = false;
		use.spent.clear();
		++script.runs;
		lua_sethook(use.state, &endRun, LUA_MASKCOUNT, instructions);
	}

	ScriptState::Run::~Run() {
		Usage& use = *script.usage;
		lua_sethook(use.state, nullptr, 0, 0);
		use.mostHeld = kUnlimited;
		use.longestString = kUnlimited;
		use.allocatable = kUnlimited;
		use.vertices = kUnlimited;
	}

} // namespace assets
