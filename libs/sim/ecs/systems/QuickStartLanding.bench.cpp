#include "QuickStartLanding.bench.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/BiomeProvisions.h>
#include <test-support/RepoRoot.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundChunks.h>
#include <world/planet/LandingSearch.h>
#include <world/planet/PlanetGround.h>
#include <worldgen/globe/PlanetLanding.h>
#include <worldgen/io/PlanetIO.h>

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bench {

	namespace {

		struct Outcome {
			std::optional<QuickStartLanding> landing;
			std::string						 skip;
			std::string						 error;
		};

		Outcome findQuickStartLanding() {
			const char*					planetEnv = std::getenv("WORLDSIM_PLANET");
			const std::filesystem::path planetPath =
				planetEnv != nullptr ? std::filesystem::path(planetEnv) : test_support::repoRoot() / "planets" / "quickstart.wsplanet";
			if (!std::filesystem::exists(planetPath)) {
				return {.skip = "no planet (WORLDSIM_PLANET)"};
			}
			QuickStartLanding found;
			found.planet = worldgen::loadPlanet(planetPath);
			if (!found.planet) {
				return {.error = "the planet at " + planetPath.string() + " failed to load"};
			}
			const std::optional<world::WorldGrid> grid = world::WorldGrid::planet(found.planet->derived.planetRadiusMeters);
			if (!grid || *grid != world::WorldGrid::active()) {
				return {.error = "the planet is not the size of the benches' grid"};
			}
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.setSharedScriptsPath(test_support::repoRoot() / "assets" / "shared" / "scripts");
			const std::filesystem::path worldAssets = test_support::repoRoot() / "assets" / "world";
			if (registry.loadDefinitionsFromFolder(worldAssets.string(), assets::AssetChecks::Game) == 0) {
				return {.error = "no asset definitions loaded from " + worldAssets.string()};
			}
			const world::PlanetGround ground(found.planet, std::make_shared<const world::globe::GroundChunks>(world::WorldGrid::active().planet()));
			const std::vector<worldgen::globe::Landing> landings = world::findSuggestedLandings(
				ground, assets::biomeProvisionsFromDefinitions(registry), worldgen::quickStartSiteQuery()
			);
			if (landings.empty()) {
				return {.error = "the planet has no Quick Start landing site"};
			}
			found.drop = landings.front().drop.place;
			return {.landing = std::move(found)};
		}

	} // namespace

	const QuickStartLanding* quickStartLanding(benchmark::State& state) {
		static const Outcome outcome = findQuickStartLanding();
		if (!outcome.skip.empty()) {
			state.SkipWithMessage(outcome.skip);
		} else if (!outcome.error.empty()) {
			state.SkipWithError(outcome.error);
		}
		return outcome.landing ? &*outcome.landing : nullptr;
	}

} // namespace bench
