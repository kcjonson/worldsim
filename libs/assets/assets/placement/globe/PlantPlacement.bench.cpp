// What grows on a chunk of the round planet, beside the same for a chunk of a sheet, with the game's own plants: closed
// forest and open grassland, by land all round and with a river through the middle.

#include "PlantTestWorld.h"

#include "assets/AssetValidator.h"
#include "assets/ViewConfig.h"

#include <test-support/RepoRoot.h>

#include <world/coordinates/WorldPointTestSupport.h>

#include <benchmark/benchmark.h>

#include <cstddef>

namespace {

	using assets::AssetRegistry;
	using assets::globe::test_support::PlantWorld;
	using world::globe::ChunkName;

	const geometry::globe::Planet kEarth(6'371'000'000);

	bool loadPlants() {
		static const bool isLoaded = [] {
			const std::filesystem::path root = test_support::repoRoot() / "assets";
			AssetRegistry&				registry = AssetRegistry::Get();
			registry.clear();
			registry.setSharedScriptsPath(root / "shared" / "scripts");
			return assets::GameViewConfig::Get().loadFromFile(root / "config", assets::kViewConfigFile) &&
				   registry.loadDefinitionsFromFolder((root / "world").string(), assets::AssetChecks::Game) > 0;
		}();
		return isLoaded;
	}

	void BM_PlantsOnGlobe(benchmark::State& state) {
		if (!loadPlants()) {
			state.SkipWithError("the assets don't load");
			return;
		}
		PlantWorld		world(kEarth, static_cast<worldgen::Biome>(state.range(0)));
		const ChunkName name = world.allChunks.chunkAt(geometry::globe::placeAtLatitudeLongitude(kEarth, 47.0, 20.0));
		if (state.range(1) != 0) {
			world.water = world::globe::test_support::makeRiver({.planet = kEarth, .middle = world.allChunks.frame(name).origin()});
		}
		const PlantWorld::Ground on(world, name);
		std::size_t				 plants = world.placement->place(world.argsOf(on)).size(); // and builds their templates
		for (auto _ : state) {
			plants = world.placement->place(world.argsOf(on)).size();
		}
		state.counters["plants"] = static_cast<double>(plants);
	}

	void BM_PlantsOnSheet(benchmark::State& state) {
		if (!loadPlants()) {
			state.SkipWithError("the assets don't load");
			return;
		}
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		const auto					  biome = static_cast<world::Biome>(state.range(0));
		assets::PlacementExecutor	  executor(AssetRegistry::Get());
		executor.initialize();
		assets::ChunkPlacementContext context{.grid = world::WorldGrid::active()};
		context.coord = world::test::chunkAt(0, 0);
		context.worldSeed = 0xDEADBEEF1234U;
		context.getBiome = [biome](std::uint16_t, std::uint16_t) {
			return biome;
		};
		context.neighborBiome = [biome](world::ChunkCoordinate, std::uint16_t, std::uint16_t) {
			return biome;
		};
		context.isWater = [](glm::dvec2) {
			return false;
		};
		context.landSurface = [](glm::dvec2) {
			return world::Surface::Grass;
		};
		std::size_t plants = executor.computeChunkEntities(context).entities.size();
		for (auto _ : state) {
			plants = executor.computeChunkEntities(context).entities.size();
		}
		state.counters["plants"] = static_cast<double>(plants);
	}

	constexpr auto kForest = static_cast<std::int64_t>(worldgen::Biome::TemperateDeciduousForest);
	constexpr auto kGrassland = static_cast<std::int64_t>(worldgen::Biome::TemperateGrassland);

} // namespace

BENCHMARK(BM_PlantsOnGlobe)
	->Args({kForest, 0})
	->Args({kForest, 1})
	->Args({kGrassland, 0})
	->Args({kGrassland, 1})
	->Unit(benchmark::kMillisecond);
BENCHMARK(BM_PlantsOnSheet)->Arg(kForest)->Arg(kGrassland)->Unit(benchmark::kMillisecond);
