// setPosition for a mover that holds chunks, with the chunk manager it holds them in. NotAHolder: the same writes for
// an entity that holds nothing, the cost of setPosition itself. Staying: every write lands in
// the same chunk spans, the common case for a walking colonist, and costs two span compares and no hash work.
// Crossing: every write moves the mover 1.2 km, so it gives back every chunk it holds and takes as many; a building
// holds both ends, so nothing loads or unloads and the time is the holds' own.

#include "ChunkHolds.h"
#include "EntityPosition.h"
#include "World.h"

#include <ecs/LandingPoints.test.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>
#include <world/coordinates/WorldGrid.h>

#include <benchmark/benchmark.h>

#include <memory>
#include <vector>

namespace {

	using ecs::test::fromLanding;

	constexpr float kColonistRange = 46.0F;

	void runSetPosition(benchmark::State& state, float step, bool holder) {
		world::ChunkManager chunks(std::make_unique<world::SyntheticWorldSampler>(7U, world::SyntheticMap{}));
		chunks.setLoadRadius(0);
		chunks.setUnloadRadius(0);
		chunks.update(fromLanding(-100000.0F, -100000.0F));
		const world::WorldPoint		  home = fromLanding(200.0F, 200.0F);
		const world::WorldPoint		  away = fromLanding(200.0F + step, 200.0F);
		std::vector<world::ChunkCoordinate> building;
		for (const world::WorldPoint end : {home, away}) {
			world::appendSpan(world::WorldGrid::active(), world::chunksWithin(end, world::moverFarRange(kColonistRange)), building);
		}
		chunks.hold(world::HoldKind::Building, building);
		chunks.finishPendingGeneration();
		{
			ecs::World world;
			world.chunkHolds().attach(&chunks);
			const ecs::EntityID mover = world.createEntity();
			ecs::setPosition(world, mover, home);
			if (holder) {
				world.chunkHolds().holdAsMover(mover, home, kColonistRange);
			}
			bool atHome = true;
			for (auto _ : state) {
				atHome = !atHome;
				ecs::setPosition(world, mover, atHome ? home : away);
			}
		}
		chunks.release(world::HoldKind::Building, building);
	}

	void BM_SetPosition_NotAHolder(benchmark::State& state) { runSetPosition(state, 1.0F, false); }

	void BM_SetPosition_Staying(benchmark::State& state) { runSetPosition(state, 1.0F, true); }

	void BM_SetPosition_Crossing(benchmark::State& state) { runSetPosition(state, 1200.0F, true); }

} // namespace

BENCHMARK(BM_SetPosition_NotAHolder)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_SetPosition_Staying)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_SetPosition_Crossing)->Unit(benchmark::kNanosecond);
