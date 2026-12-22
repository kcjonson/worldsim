#include "assets/lua/ScriptState.h"

#include <algorithm>
#include <cstdlib>
#include <initializer_list>
#include <string_view>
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

	} // namespace

	void* ScriptState::allocate(void* data, void* block, size_t oldSize, size_t newSize) {
		Usage&		 use = *static_cast<Usage*>(data);
		const size_t before = block != nullptr ? oldSize : 0; // for a new block Lua passes its kind there
		if (newSize == 0) {
			std::free(block);
			use.held -= before;
			return nullptr;
		}
		if (newSize > before && newSize - before > use.mostHeld - std::min(use.held, use.mostHeld)) {
			return nullptr;
		}
		void* moved = std::realloc(block, newSize);
		if (moved != nullptr) {
			use.held = use.held - before + newSize;
		}
		return moved;
	}

	// The count hook, reached once, when the budget is spent. From then every instruction raises, so a script that
	// catches the error in a pcall and loops on is ended at its next instruction outside one.
	void ScriptState::pastBudget(lua_State* state, lua_Debug* record) {
		lua_sethook(state, &pastBudget, LUA_MASKCOUNT, 1);
		void* data = nullptr;
		lua_getallocf(state, &data);
		lua_getinfo(state, "Sl", record);
		// The line itself: luaL_error would name the caller's.
		lua_pushfstring(
			state, "%s:%d: the script ran past its budget of %d instructions", record->short_src, record->currentline,
			static_cast<Usage*>(data)->instructions
		);
		lua_error(state);
	}

	ScriptState::ScriptState()
		: usage(std::make_unique<Usage>()),
		  state(sol::default_at_panic, &ScriptState::allocate, usage.get()) {
		state.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
		keepOnly(state.globals(), kGlobals);
		keepOnly(state["math"], kMath);
		keepOnly(state["string"], kString);
		keepOnly(state["table"], kTable);
		lua_register(state.lua_state(), "getmetatable", &getTableMetatable);
		lua_register(state.lua_state(), "setmetatable", &setTableMetatable);
	}

	void ScriptState::seedRandom(uint32_t seed) {
		state["math"]["randomseed"](seed);
	}

	sol::load_result ScriptState::compile(const std::string& source, const std::string& path) {
		return state.load(source, "@" + path, sol::load_mode::text);
	}

	std::string ScriptState::run(const std::string& source, const std::string& path) {
		const sol::load_result compiled = compile(source, path);
		if (!compiled.valid()) {
			const sol::error failure = compiled;
			return failure.what();
		}
		return failureOf(compiled.get<sol::protected_function>()());
	}

	std::string ScriptState::failureOf(const sol::protected_function_result& result) {
		if (result.valid()) {
			return {};
		}
		if (result.status() == sol::call_status::memory) {
			return "the script held more than its budget of " + std::to_string(kRunBytes / (1024 * 1024)) + " MiB";
		}
		const sol::error failure = result;
		return failure.what();
	}

	ScriptState::Run::Run(ScriptState& state, int instructions)
		: script(state) {
		script.usage->mostHeld = script.usage->held + kRunBytes;
		script.usage->instructions = instructions;
		lua_sethook(script.state.lua_state(), &pastBudget, LUA_MASKCOUNT, instructions);
	}

	ScriptState::Run::~Run() {
		lua_sethook(script.state.lua_state(), nullptr, 0, 0);
		script.usage->mostHeld = std::numeric_limits<size_t>::max();
	}

} // namespace assets
