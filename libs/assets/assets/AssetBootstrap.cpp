#include "assets/AssetBootstrap.h"
#include "assets/AssetMarks.h"
#include "assets/AssetRegistry.h"
#include "assets/RecipeRegistry.h"
#include "assets/ViewConfig.h"

#include <cedar/utils/Log.h>
#include <cedar/utils/ResourcePath.h>

namespace assets {

	void loadAssetSystem(const AssetSources& sources, bool async, AssetChecks checks) {
		AssetRegistry& definitions = AssetRegistry::Get();

		// Definitions first: clearing them joins a load still on the worker, which may be loading recipes.
		definitions.clear();
		RecipeRegistry::Get().clear();
		definitions.setSharedScriptsPath(sources.sharedScripts);
		definitions.setMarkKinds(sources.config.empty() ? std::nullopt : readMarkKindIds(sources.config));

		// Parts defs are read with it, so it loads first; its problems go into the definitions' report, and a file that
		// can't be read leaves the running config in place.
		if (sources.config.empty()) {
			GameViewConfig::Get().reportUnread(std::string("no config folder was found, so ") + kViewConfigFile + " wasn't read");
		} else {
			GameViewConfig::Get().loadFromFile(sources.config, kViewConfigFile);
		}

		std::vector<std::string> folders{sources.definitions};
		folders.insert(folders.end(), sources.addedDefinitions.begin(), sources.addedDefinitions.end());

		// Recipes resolve their def-name ids against the definition index, so they load after the
		// definitions in both paths: on the worker before it reports done, or after the blocking load.
		auto loadRecipes = [recipesPath = sources.recipes]() {
			if (!recipesPath.empty()) {
				RecipeRegistry::Get().loadRecipesFromFolder(recipesPath);
			}
		};

		if (async) {
			definitions.beginLoadAsync(folders, checks, loadRecipes);
			LOG_INFO(Engine, "Asset loading started asynchronously from %s", sources.definitions.c_str());
		} else {
			const size_t loaded = definitions.loadDefinitionsFromFolders(folders, checks);
			LOG_INFO(Engine, "Loaded %zu asset definitions from %s", loaded, sources.definitions.c_str());
			loadRecipes();
		}
	}

	ViewConfigReload reloadViewConfig(std::string_view atLoadAdvice, const std::filesystem::path& configRoot) {
		ViewConfigReload out;
		if (configRoot.empty()) {
			out.refusals.push_back(std::string("no config folder was found, so ") + kViewConfigFile + " wasn't read");
			return out;
		}
		ViewConfigRead read = readViewConfig(configRoot, kViewConfigFile);
		if (!read.config.has_value()) {
			out.refusals = std::move(read.problems);
			return out;
		}
		GameViewConfig& running = GameViewConfig::Get();
		if (!running.loaded()) {
			out.refusals.push_back(std::string("no view config is running to change; ") + kViewConfigFile + " is read with the definitions");
			return out;
		}
		for (const ViewConfigDifference& difference : differences(running.config(), *read.config)) {
			if (difference.atLoadOnly()) {
				out.refusals.push_back(
					std::string(kViewConfigFile) + ": " + difference.key + " changes only at an asset load, since " + difference.atLoadReason + "; " + std::string(atLoadAdvice)
				);
			} else {
				out.changed.push_back(difference.key);
			}
		}
		if (!out.refusals.empty()) {
			out.changed.clear();
			return out;
		}
		if (out.changed.empty()) {
			return out;
		}
		running.run(*read.config);
		AssetRegistry::Get().followViewConfig();
		std::string keys;
		for (const std::string& key : out.changed) {
			keys += (keys.empty() ? "" : ", ") + key;
		}
		LOG_INFO(Engine, "View config reloaded from %s: %s", (configRoot / kViewConfigFile).string().c_str(), keys.c_str());
		return out;
	}

	void initializeAssetSystem(bool async, AssetChecks checks, const std::string& assetsRootPath) {
		LOG_INFO(Engine, "Initializing asset system from %s", assetsRootPath.c_str());

		const std::string definitionsPath = cedar::findResourceString(assetsRootPath);
		if (definitionsPath.empty()) {
			LOG_WARNING(Engine, "Assets root not found: %s", assetsRootPath.c_str());
			return;
		}

		loadAssetSystem(
			{.definitions = definitionsPath,
			 .sharedScripts = cedar::findResourceString("assets/shared/scripts"),
			 .recipes = cedar::findResourceString("assets/recipes")},
			async,
			checks
		);
	}

} // namespace assets
