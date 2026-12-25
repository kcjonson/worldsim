// The game scene's per-frame chunk upkeep with every loaded chunk placed and nothing changing, at about 100 and 1,000
// loaded chunks (a camera square of radius 5 and 15 over an all-grassland synthetic world, nothing registered, so each
// chunk places nothing).
//
//  - HandOver: the placement processor following the chunk manager's changes (queue, publish, drop placement data)
//    and the herd reader draining its own list, as GameScene::processNewChunks does. Both read changes only, so the
//    time is flat in the loaded count.
//  - WithManagerUpdate: the same after ChunkManager::update, which walks no loaded chunk: a still camera's View hold
//    lays no square and gives nothing back, so this is flat in the loaded count too.

#include "assets/AssetRegistry.h"
#include "assets/placement/AsyncChunkProcessor.h"
#include "assets/placement/PlacementExecutor.h"

#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <benchmark/benchmark.h>

#include <cstdint>
#include <memory>

namespace {

	constexpr uint64_t	kSeed = 424242;
	constexpr int64_t	kFrames = 2000;
	constexpr glm::vec2 kCamera{256.0F, 256.0F};

	void runUpkeep(benchmark::State& state, bool withManagerUpdate) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		const auto					  radius = static_cast<int32_t>(state.range(0));
		const world::WorldPoint		  camera = world::test::origin() + kCamera;
		world::ChunkManager			  chunks(std::make_unique<world::SyntheticWorldSampler>(kSeed, world::SyntheticMap{}));
		chunks.setLoadRadius(radius);
		chunks.setUnloadRadius(radius);
		chunks.update(camera);
		chunks.finishPendingGeneration();

		assets::PlacementExecutor executor(assets::AssetRegistry::Get());
		executor.initialize();
		assets::AsyncChunkProcessor processor(chunks, executor);
		processor.update();
		processor.waitAll();
		const std::shared_ptr<world::ChunkChanges> herds = chunks.subscribe();
		static_cast<void>(herds->take());

		size_t changes = 0;
		for (auto _ : state) {
			if (withManagerUpdate) {
				chunks.update(camera);
			}
			benchmark::DoNotOptimize(processor.update());
			changes += herds->take().size();
		}

		if (chunks.placedChunks().size() != chunks.loadedChunkCount() || changes != 0) {
			state.SkipWithError("a chunk changed or was not placed inside the timed loop");
		}
		state.counters["chunks"] = static_cast<double>(chunks.loadedChunkCount());
	}

	void BM_ChunkUpkeep_HandOver(benchmark::State& state) { runUpkeep(state, false); }

	void BM_ChunkUpkeep_WithManagerUpdate(benchmark::State& state) { runUpkeep(state, true); }

} // namespace

BENCHMARK(BM_ChunkUpkeep_HandOver)->Arg(5)->Arg(15)->Iterations(kFrames)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_ChunkUpkeep_WithManagerUpdate)->Arg(5)->Arg(15)->Iterations(kFrames)->Unit(benchmark::kMicrosecond);
