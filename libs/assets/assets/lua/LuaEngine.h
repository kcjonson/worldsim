#pragma once

// Lua Scripting Engine
// Manages Lua state, API bindings, and script execution for procedural asset generation.
// Uses sol2 for C++ <-> Lua bindings.

#include "assets/IAssetGenerator.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Forward declare sol types to avoid header pollution
namespace sol {
class state;
}

namespace assets {

class ScriptState;

/// The prelude files found in a folder, or why they could not be listed (error is empty on success).
struct PreludeFiles {
	std::vector<std::filesystem::path> files;
	std::string						   error;
};

/// Lua scripting engine for procedural asset generation: a ScriptState, so every script runs in its sandbox and
/// under its budget, with the asset generation API and the prelude.
class LuaEngine {
  public:
	/// Part of the ground bake cache key: bump it when a binding or builtin changes what a script generates.
	static constexpr uint32_t kApiVersion = 1;

	LuaEngine();
	~LuaEngine();

	// Non-copyable
	LuaEngine(const LuaEngine&) = delete;
	LuaEngine& operator=(const LuaEngine&) = delete;

	// Movable
	LuaEngine(LuaEngine&&) noexcept;
	LuaEngine& operator=(LuaEngine&&) noexcept;

	/// The prelude: every .lua file directly in dir, sorted by file name. No files, and no error, when dir is
	/// empty or missing. A dir that is not a folder, any filesystem error while listing it, or a script whose
	/// name can't be text (systemEncodes) sets error (naming the path) and leaves files empty. The ground bake cache keys these files, so it reads the
	/// same list the engine runs.
	[[nodiscard]] static PreludeFiles preludeFiles(const std::filesystem::path& dir);

	/// Initialize the Lua state and register API bindings
	/// @param preludeDir Folder of prelude scripts that run before each generator (see preludeFiles)
	/// @return true if initialization succeeded
	bool initialize(std::filesystem::path preludeDir = {});

	/// Execute a generator script file, after the prelude. A prelude file that cannot be read or
	/// fails to run fails the call, with the file named in getLastError.
	/// @param scriptPath Path to the Lua script
	/// @param ctx Generation context (seed, variant)
	/// @param params Parameters from asset definition
	/// @param outAsset Output generated asset
	/// @return true if script executed successfully
	bool executeGenerator(
		const std::string& scriptPath,
		const GenerationContext& ctx,
		const GeneratorParams& params,
		GeneratedAsset& outAsset
	);

	/// Runs a script file after the prelude, with `seed` (the global, and math.random's) and `params` (getFloat,
	/// getString, getInt, getFloatRange) bound as every asset script has them, and whatever `bind` adds to the
	/// state first. False with getLastError set when the file, a prelude file, or the script fails.
	bool executeScript(
		const std::string& scriptPath, uint32_t seed, const GeneratorParams& params, const std::function<void(sol::state&)>& bind
	);

	/// Binds getFloat, getString, getInt, and getFloatRange over `params`, which must outlive every script run
	/// after this: the functions read it when a script calls them.
	void bindParams(const GeneratorParams& params);

	/// Runs the prelude files in the state, inside the caller's run (ScriptState::Run); false (getLastError set,
	/// logged) at the first that fails.
	bool runPrelude();

	/// The state, for a script kind that keeps one between runs (a cover's). Only after initialize.
	[[nodiscard]] ScriptState& state() { return *m_script; }

	/// Check if the engine is initialized
	bool isInitialized() const { return m_initialized; }

	/// Get the last error message
	const std::string& getLastError() const { return m_lastError; }

  private:
	/// Register all API bindings (Vec2, Color, Path, Asset)
	void registerBindings();

	/// Logs `error` and keeps it for getLastError. False, for the caller to return.
	bool fail(std::string error);

	std::unique_ptr<ScriptState> m_script;
	std::filesystem::path m_preludeDir;
	bool m_initialized = false;
	std::string m_lastError;
};

}  // namespace assets
