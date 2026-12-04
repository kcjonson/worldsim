// Asset load time on each program's path: the game loads with AssetChecks::Game, the asset tools with
// AssetChecks::Authoring, which adds rule 12's view builds (rotatable-placed-items 5). Over the ui-sandbox's demo items
// (assets/sandbox/items, the demo workbench) and the game's library (assets/world), with the shipped view config.

#include "assets/AssetRegistry.h"
#include "assets/ViewConfig.h"

#include <benchmark/benchmark.h>
#include <test-support/RepoRoot.h>

#include <filesystem>
#include <string>

namespace {

	std::filesystem::path assetsRoot() {
		return test_support::repoRoot() / "assets";
	}

	void loadFolder(benchmark::State& state, const char* folder, assets::AssetChecks checks) {
		assets::GameViewConfig::Get().loadFromFile((assetsRoot() / "config").string(), assets::kViewConfigFile);
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		registry.setSharedScriptsPath(assetsRoot() / "shared" / "scripts");
		const std::string path = (assetsRoot() / folder).string();
		for (auto pass : state) {
			registry.clearDefinitions();
			benchmark::DoNotOptimize(registry.loadDefinitionsFromFolder(path, checks));
		}
		registry.clearDefinitions();
	}

} // namespace

BENCHMARK_CAPTURE(loadFolder, SandboxItemsGame, "sandbox/items", assets::AssetChecks::Game)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(loadFolder, SandboxItemsAuthoring, "sandbox/items", assets::AssetChecks::Authoring)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(loadFolder, WorldGame, "world", assets::AssetChecks::Game)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(loadFolder, WorldAuthoring, "world", assets::AssetChecks::Authoring)->Unit(benchmark::kMillisecond);
