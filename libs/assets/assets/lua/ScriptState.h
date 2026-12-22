#pragma once

// The Lua state every asset script runs in, whatever its kind: a generator, a ground script, a parts script, a cover.
// It holds the sandbox (what a script can name) and the budget (what one run may use), so no script kind has rules of
// its own for either. docs/technical/asset-system/lua-scripting-api.md says both for script authors.

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>

namespace assets {

	class ScriptState {
	  public:
		/// The instructions of the Lua machine a run at load or bake may take. The heaviest shipped script takes
		/// 48,970,700 (ground_bare.lua for Ground_Rock; deciduous.lua's most is 38,834,000), so one ten times that fits.
		static constexpr int kLoadInstructions = 500'000'000;

		/// The memory any run may take, in bytes over what the state held when it began. The most a shipped script takes
		/// is 20.5 MB (deciduous.lua), garbage the collector had not got to included.
		static constexpr size_t kRunBytes = size_t{64} * 1024 * 1024;

		ScriptState();

		[[nodiscard]] sol::state& lua() { return state; }

		/// Seeds math.random from `seed` alone, so a script draws the same numbers on every load and platform.
		void seedRandom(uint32_t seed);

		/// Compiles Lua source, never bytecode: Lua doesn't verify that, and a malformed chunk can crash the host. Errors
		/// name `path`.
		[[nodiscard]] sol::load_result compile(const std::string& source, const std::string& path);

		/// Compiles and runs a script file's text. Why it failed, or empty.
		[[nodiscard]] std::string run(const std::string& source, const std::string& path);

		/// Why a call failed, or empty.
		[[nodiscard]] static std::string failureOf(const sol::protected_function_result& result);

		/// While one lives, what runs in the state is one run under one budget: `instructions` and kRunBytes. Past either
		/// the run ends in a script error.
		class Run {
		  public:
			explicit Run(ScriptState& state, int instructions = kLoadInstructions);
			~Run();
			Run(const Run&) = delete;
			Run& operator=(const Run&) = delete;

		  private:
			ScriptState& script;
		};

	  private:
		struct Usage {
			size_t held = 0;
			size_t mostHeld = std::numeric_limits<size_t>::max();
			int	   instructions = 0; ///< the run's budget
		};
		static void* allocate(void* data, void* block, size_t oldSize, size_t newSize);
		static void	 pastBudget(lua_State* state, lua_Debug* record);

		std::unique_ptr<Usage> usage; ///< the state's allocator writes to it until the state has closed
		sol::state			   state;
	};

} // namespace assets
