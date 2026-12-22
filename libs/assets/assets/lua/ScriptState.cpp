#include "assets/lua/ScriptState.h"

#include <algorithm>
#include <cstdlib>

namespace assets {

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
		// Files, the OS, other code, and the debug library are not an asset script's.
		for (const char* refused : {"os", "io", "loadfile", "dofile", "debug", "package", "require"}) {
			state[refused] = sol::lua_nil;
		}
	}

	void ScriptState::seedRandom(uint32_t seed) {
		state["math"]["randomseed"](seed);
	}

	sol::load_result ScriptState::compile(const std::string& source, const std::string& path) {
		return state.load(source, "@" + path);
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
