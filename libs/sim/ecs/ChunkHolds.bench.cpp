// setPosition for a mover that holds chunks, with the ground it holds them in. NotAHolder: the same writes for an entity
// that holds nothing, the cost of setPosition itself. Staying: every write is a metre from the last, the common case for
// a walking colonist, too little for its chunks to be looked for again.
// Crossing: every write moves the mover 1.2 km, so it gives back every chunk it holds and takes as many; a building
// holds both ends, so nothing is made or dropped and the time is the holds' own.

#include "ChunkHolds.h"
#include "EntityPosition.h"
#include "World.h"

#include <ecs/LandingPoints.test.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/MadeUpGround.h>

#include <benchmark/benchmark.h>

namespace {

	using ecs::test::fromLanding;

	constexpr float kColonistRange = 46.0F;

	void runSetPosition(benchmark::State& state, float step, bool holder) {
		world::globe::test_support::MadeUpGround ground(world::WorldGrid::active().planet());
		const world::WorldPoint					 home = fromLanding(200.0F, 200.0F);
		const world::WorldPoint					 away = fromLanding(200.0F + step, 200.0F);
		for (const world::WorldPoint& end : {home, away}) {
			ground.stand(end.place(), 2.0 * static_cast<double>(world::moverFarRange(kColonistRange)), world::HoldKind::Building);
		}
		{
			ecs::World world;
			world.chunkHolds().attach(&ground.keeper());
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
	}

	void BM_SetPosition_NotAHolder(benchmark::State& state) { runSetPosition(state, 1.0F, false); }

	void BM_SetPosition_Staying(benchmark::State& state) { runSetPosition(state, 1.0F, true); }

	void BM_SetPosition_Crossing(benchmark::State& state) { runSetPosition(state, 1200.0F, true); }

} // namespace

BENCHMARK(BM_SetPosition_NotAHolder)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_SetPosition_Staying)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_SetPosition_Crossing)->Unit(benchmark::kNanosecond);
