// What grows on a chunk of the round planet, with the game's own plants: closed forest and open grassland, by land all round
// and with a river through the middle.

#include "PlantTestWorld.h"

#include <benchmark/benchmark.h>

#include <cstddef>

namespace {

	using assets::globe::test_support::PlantWorld;
	using world::globe::ChunkName;

	const geometry::globe::Planet kEarth(6'371'000'000);

	bool loadPlants() {
		static const bool isLoaded = assets::globe::test_support::loadShippedPlants();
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

	constexpr auto kForest = static_cast<std::int64_t>(worldgen::Biome::TemperateDeciduousForest);
	constexpr auto kGrassland = static_cast<std::int64_t>(worldgen::Biome::TemperateGrassland);

} // namespace

BENCHMARK(BM_PlantsOnGlobe)
	->Args({kForest, 0})
	->Args({kForest, 1})
	->Args({kGrassland, 0})
	->Args({kGrassland, 1})
	->Unit(benchmark::kMillisecond);
