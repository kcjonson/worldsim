#include "assets/AssetBootstrap.h"
#include "assets/AssetRegistry.h"
#include "assets/RecipeRegistry.h"
#include "assets/ViewConfig.h"

#include <utils/Log.h>
#include <utils/ResourcePath.h>

namespace assets {

	void loadAssetSystem(const AssetSources& sources, bool async) {
		AssetRegistry& definitions = AssetRegistry::Get();

		// Definitions first: clearing them joins a load still on the worker, which may be loading recipes.
		definitions.clear();
		RecipeRegistry::Get().clear();
		definitions.setSharedScriptsPath(sources.sharedScripts);

		// Parts defs are read with it, so it loads first; its problems go into the definitions' report.
		if (sources.config.empty()) {
			GameViewConfig::Get().clear(std::string("no config folder was found, so ") + kViewConfigFile + " wasn't read");
		} else {
			GameViewConfig::Get().loadFromFile(sources.config, kViewConfigFile);
		}

		// Recipes resolve their def-name ids against the definition index, so they load after the
		// definitions in both paths: on the worker before it reports done, or after the blocking load. The
		// silhouettes' background build, when asked for, starts the same way.
		auto afterDefinitions = [recipesPath = sources.recipes, prewarmSilhouettes = sources.prewarmSilhouettes]() {
			if (!recipesPath.empty()) {
				RecipeRegistry::Get().loadRecipesFromFolder(recipesPath);
			}
			if (prewarmSilhouettes) {
				AssetRegistry::Get().prewarmSilhouettes();
			}
		};

		if (async) {
			definitions.beginLoadAsync(sources.definitions, afterDefinitions);
			LOG_INFO(Engine, "Asset loading started asynchronously from %s", sources.definitions.c_str());
		} else {
			const size_t loaded = definitions.loadDefinitionsFromFolder(sources.definitions);
			LOG_INFO(Engine, "Loaded %zu asset definitions from %s", loaded, sources.definitions.c_str());
			afterDefinitions();
		}
	}

	void initializeAssetSystem(bool async, bool prewarmSilhouettes, const std::string& assetsRootPath) {
		LOG_INFO(Engine, "Initializing asset system from %s", assetsRootPath.c_str());

		const std::string definitionsPath = Foundation::findResourceString(assetsRootPath);
		if (definitionsPath.empty()) {
			LOG_WARNING(Engine, "Assets root not found: %s", assetsRootPath.c_str());
			return;
		}

		loadAssetSystem(
			{.definitions = definitionsPath,
			 .sharedScripts = Foundation::findResourceString("assets/shared/scripts"),
			 .recipes = Foundation::findResourceString("assets/recipes"),
			 .prewarmSilhouettes = prewarmSilhouettes},
			async
		);
	}

} // namespace assets
