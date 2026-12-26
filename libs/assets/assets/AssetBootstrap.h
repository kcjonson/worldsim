#pragma once

#include "assets/AssetChecks.h"

#include <cedar/utils/ResourcePath.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace assets {

	/// The folders one load of the asset system reads.
	struct AssetSources {
		std::string definitions;   // asset definitions, <Name>/<Name>.xml
		// More of them, read after `definitions` as one library with it (AssetRegistry::loadDefinitionsFromFolders).
		std::vector<std::string> addedDefinitions = {};
		std::string sharedScripts; // Lua behind the @shared/ prefix; empty for none
		std::string recipes;	   // recipe XML; empty for none
		// The config root the view config (ViewConfig.h) is read from: the shipped assets/config unless a caller
		// names another; empty when it can't be found, which keeps the running view config (none before the first
		// load, when parts defs are then unread) and reports why.
		std::string config = cedar::findResourceString("assets/config");
	};

	/// Replace what AssetRegistry and RecipeRegistry hold with `sources`: read the view config, clear both, load the
	/// definitions and build their id index (on a worker thread when `async`, otherwise blocking),
	/// then load the recipes against that index. The apps' startup and the asset manager's Reload
	/// go through here, since a definition's interned id is only good for the index it was read
	/// from, and recipes hold ids.
	/// When `async`, both registries are readable once AssetRegistry::isLoadComplete() is true. `checks` is which
	/// validations the load runs: the game loads with AssetChecks::Game, the asset tools with AssetChecks::Authoring.
	void loadAssetSystem(const AssetSources& sources, bool async, AssetChecks checks);

	/// Find the shipped assets root, shared Lua scripts and recipes, and load them.
	void initializeAssetSystem(bool async, AssetChecks checks, const std::string& assetsRootPath = "assets/world");

	/// What reloadViewConfig did.
	struct ViewConfigReload {
		/// Why the file was refused, the running config untouched: what it got wrong, or each key it changes that a
		/// running game takes only at an asset load. Empty when it was taken.
		std::vector<std::string> refusals;
		/// The keys it changed, as view.xml writes them; empty for a file the same as the running config.
		std::vector<std::string> changed;
	};

	/// Reads the view config again while a game runs and runs it (rotatable-placed-items 10), on the main thread with
	/// the definitions loaded: the registry follows it at once (AssetRegistry::followViewConfig), and the renderer
	/// rebuilds every item view it keeps, each drawing its old view until its replacement is uploaded. A file that
	/// can't be read, has a bad value, or changes a key a running game takes only at an asset load is refused; that last
	/// refusal ends with `atLoadAdvice`, what the reader of the app calling this does to take it ("restart the game").
	/// Logs one line when a change runs.
	ViewConfigReload reloadViewConfig(std::string_view atLoadAdvice, const std::filesystem::path& configRoot = cedar::findResourceString("assets/config"));

} // namespace assets
