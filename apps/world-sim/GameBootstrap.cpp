#include "GameBootstrap.h"

#include <application/App.h>
#include <assets/AssetBootstrap.h>
#include <assets/AssetRegistry.h>
#include <assets/AssetValidator.h>
#include <assets/RecipeRegistry.h>
#include <storage/UserDirectories.h>
#include <world/AppIdentity.h>
#include <world/rendering/GroundTileBank.h>
#include <world/rendering/GroundTileCache.h>

#include <cedar/utils/ResourcePath.h>

#include <cassert>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	namespace {
		std::optional<worldview::GroundTileCache>  g_groundCache;
		std::unique_ptr<worldview::GroundTileBank> g_groundTiles;

		// An issue's context is where the file is named: a path (shown from the asset root), or the value at fault.
		// An issue of no one asset, such as a file that doesn't parse, leads with it.
		std::string describe(const assets::ValidationIssue& issue, const std::filesystem::path& assetRoot) {
			std::string					context = issue.context;
			const std::filesystem::path relative = std::filesystem::path(context).lexically_relative(assetRoot);
			if (!relative.empty() && relative != "." && *relative.begin() != "..") {
				context = relative.generic_string();
			}
			if (issue.defName.empty()) {
				return context.empty() ? issue.message : context + ": " + issue.message;
			}
			const bool named = context.empty() || issue.message.find(context) != std::string::npos;
			return issue.defName + ": " + issue.message + (named ? "" : " (" + context + ")");
		}
	} // namespace

	void initializeResources(app::App& app, bool hasSceneArg) {
		// Async only on the normal splash path; a --scene override loads synchronously so
		// the jumped-to scene has assets ready before its onEnter.
		assets::initializeAssetSystem(!hasSceneArg, assets::AssetChecks::Game);
		g_groundCache = worldview::GroundTileCache::inUserData(app::userDataDir(worldview::kOrganization, worldview::kGameName));
		g_groundTiles = std::make_unique<worldview::GroundTileBank>(worldview::GroundTileBank::Args{
			.restoreCoordinateSystem = &app.coordinateSystem(), .cache = g_groundCache.has_value() ? &*g_groundCache : nullptr
		});
	}

	void shutdownResources() {
		// Before the registry's static teardown, which would otherwise wait for a build after the window is gone.
		assets::AssetRegistry::Get().stopSilhouettePrewarm();
		g_groundTiles.reset();
		g_groundCache.reset();
	}

	worldview::GroundTileBank& groundTiles() {
		assert(g_groundTiles != nullptr && "initializeResources makes the ground tile bank");
		return *g_groundTiles;
	}

	GroundBakeStep stepGroundBake() {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		// A dev switch from the splash can reach the loading scene while the library still loads on its worker.
		if (registry.loadProgress().started.load() && !registry.isLoadComplete()) {
			return {.waitingForAssets = true};
		}
		const assets::ValidationReport& report = registry.getValidationReport();
		const std::vector<std::string>& recipeProblems = assets::RecipeRegistry::Get().problems();
		if (report.hasErrors() || !recipeProblems.empty()) {
			GroundBakeStep				failed{.done = true};
			const std::filesystem::path assetRoot = cedar::findResourceString("assets/world");
			for (const assets::ValidationIssue& issue : report.issues) {
				if (issue.severity == assets::Severity::Error) {
					failed.errors.push_back(describe(issue, assetRoot));
				}
			}
			for (const std::string& problem : recipeProblems) {
				failed.errors.push_back("[recipes] " + problem);
			}
			return failed;
		}
		worldview::GroundTileBank& bank = groundTiles();
		if (!bank.ready() && bank.bakeNext()) {
			return {};
		}
		return {.done = true, .errors = bank.errors()};
	}

} // namespace world_sim
