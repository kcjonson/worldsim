// The game scene's per-frame chunk upkeep with every held chunk placed and nothing changing, at two sizes of the ground
// held (nothing registered, so each chunk places nothing).
//
//  - HandOver: the placement processor following the ground's changes (queue, publish, drop placement data) and the herd
//    reader draining its own list, as the game scene does. Both read changes only, so the time is flat in the held count.
//  - WithGroundUpdate: the same after the keeper's own update, with its hold told that it stands where it stood.

#include "assets/AssetRegistry.h"
#include "assets/placement/AsyncChunkProcessor.h"
#include "assets/placement/PlacedGround.test.h"
#include "assets/placement/PlacementExecutor.h"

#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/GroundKeeper.h>

#include <benchmark/benchmark.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace {

	constexpr uint64_t kSeed = 424242;
	constexpr int64_t  kFrames = 2000;

	void runUpkeep(benchmark::State& state, bool withGroundUpdate) {
		const auto						 planet = assets::testing::dryPlanet(worldgen::Biome::TemperateGrassland);
		const world::SurfaceFieldParams	 field = world::defaultSurfaceFieldParams(kSeed);
		const auto						 meters = static_cast<double>(state.range(0));
		const world::globe::GroundAsk	 view{.kind = world::HoldKind::View, .outline = {world::test::origin().place()}, .takeMeters = meters, .keepMeters = meters};
		world::globe::GroundKeeper		 ground(
			  {.chunks = planet->chunks(), .make = [&](world::ChunkCoordinate chunk) { return planet->make(chunk); }, .field = field, .workers = 3}
		  );
		const auto hold = ground.hold(view);
		ground.finish();

		assets::PlacementExecutor executor(assets::AssetRegistry::Get());
		executor.initialize();
		assets::AsyncChunkProcessor processor({.ground = ground, .planet = planet, .placement = executor, .worldSeed = kSeed, .field = field});
		processor.update();
		processor.waitAll();
		const auto herds = ground.subscribe(world::globe::GroundScope::Simulation);
		static_cast<void>(herds->take());

		std::size_t changes = 0;
		for (auto _ : state) {
			if (withGroundUpdate) {
				ground.move(hold, view);
				ground.update();
			}
			benchmark::DoNotOptimize(processor.update());
			changes += herds->take().size();
		}
		if (changes != 0) {
			state.SkipWithError("a chunk changed inside the timed loop");
		}
		state.counters["chunks"] = static_cast<double>(ground.loader().near(view.outline, meters).size());
	}

	void BM_ChunkUpkeep_HandOver(benchmark::State& state) { runUpkeep(state, false); }

	void BM_ChunkUpkeep_WithGroundUpdate(benchmark::State& state) { runUpkeep(state, true); }

} // namespace

BENCHMARK(BM_ChunkUpkeep_HandOver)->Arg(1500)->Arg(4000)->Iterations(kFrames)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_ChunkUpkeep_WithGroundUpdate)->Arg(1500)->Arg(4000)->Iterations(kFrames)->Unit(benchmark::kMicrosecond);
