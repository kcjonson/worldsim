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
#include <optional>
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

		/// The times a run may fill kRunBytes and have the garbage in it collected. Each is a whole collection inside one
		/// instruction, so a run that keeps just under the limit would crawl on for hours. One that holds 48 MiB or less can
		/// spend all of kRunAllocatedBytes in fewer. No shipped script fills it once.
		static constexpr int kRunCollections = 64;

		/// The longest one string may be, in bytes: copying or comparing one is a single instruction. The longest a shipped
		/// script makes is 151.
		static constexpr size_t kStringBytes = size_t{1} * 1024 * 1024;

		/// What a run may allocate in all, freed or not, so a script that makes garbage in few instructions ends too. The
		/// most a shipped script takes is 56.6 MB (ground_bare.lua).
		static constexpr size_t kRunAllocatedBytes = size_t{1024} * 1024 * 1024;

		/// The vertices a run may add to paths, counted again when a path is added to the asset. They are C++ memory, so
		/// kRunBytes doesn't hold them. The most a shipped script adds is 505,051 (ground_grass.lua for Ground_Grass).
		static constexpr size_t kRunVertices = 5'000'000;

		ScriptState();

		[[nodiscard]] sol::state& lua() { return state; }

		/// Seeds math.random from `seed` alone, so a script draws the same numbers on every load and platform.
		void seedRandom(uint32_t seed);

		/// Compiles Lua source, never bytecode: Lua doesn't verify that, and a malformed chunk can crash the host. Errors
		/// name `path`.
		[[nodiscard]] sol::load_result compile(const std::string& source, const std::string& path);

		/// Compiles and runs a script file's text. Why it failed; nothing when it didn't.
		[[nodiscard]] std::optional<std::string> run(const std::string& source, const std::string& path);

		/// Why a compile or a call failed; nothing when it didn't. One that caught the error of a spent budget failed too.
		[[nodiscard]] std::optional<std::string> failureOf(const sol::load_result& compiled) const;
		[[nodiscard]] std::optional<std::string> failureOf(const sol::protected_function_result& result) const;

		/// For a binding to call before it keeps `count` more vertices; throws once the run has added kRunVertices.
		void spendVertices(size_t count);

		/// The number of the run under way, for what is done once a run.
		[[nodiscard]] uint32_t runNumber() const { return runs; }

		/// While one lives, what runs in the state is one run under one budget: `instructions` and the limits above. Past
		/// any of them the run ends in a script error, whatever the script catches.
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
		static constexpr size_t kUnlimited = std::numeric_limits<size_t>::max();

		struct Usage {
			lua_State*	state = nullptr;
			size_t		held = 0;
			size_t		mostHeld = kUnlimited;
			size_t		longestString = kUnlimited;
			size_t		allocatable = kUnlimited; ///< bytes the run has left to allocate
			size_t		vertices = kUnlimited;	  ///< and vertices to add
			int			collections = 0;		  ///< and times to fill mostHeld
			int			instructions = 0;		  ///< the run's budget
			bool		refused = false;		  ///< the last block asked for would have passed mostHeld
			std::string spent;					  ///< the first limit the run passed, as its error; empty while inside them all

			void spend(std::string error);
		};
		static void* allocate(void* data, void* block, size_t oldSize, size_t newSize);
		static bool	 admits(Usage& use, size_t before, size_t newSize, bool newString);
		static void	 endRun(lua_State* state, lua_Debug* record);

		[[nodiscard]] std::optional<std::string> failureAt(int status, int index) const;

		std::unique_ptr<Usage>	usage; ///< the state's allocator writes to it until the state has closed
		sol::state				state;
		sol::protected_function randomSeed; ///< Lua's own, whatever a script puts in math
		uint32_t				runs = 0;
	};

} // namespace assets
