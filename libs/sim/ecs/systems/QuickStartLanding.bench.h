#pragma once

// The benches' one way to the Quick Start landing: the shipped planet (WORLDSIM_PLANET names the
// .wsplanet, else the project's planets/quickstart.wsplanet) with the world asset definitions loaded once.

#include <world/coordinates/WorldPoint.h>
#include <world/planet/PlanetGround.h>
#include <worldgen/data/GeneratedWorld.h>

#include <benchmark/benchmark.h>

#include <memory>

namespace bench {

	struct QuickStartLanding {
		std::shared_ptr<const worldgen::GeneratedWorld> planet;
		world::WorldPoint								drop;
	};

	// Quick Start's landing, found once. Null when there is none, the bench then skipped (no planet file) or
	// failed (a planet or asset definitions that won't load, or no site) with the reason.
	const QuickStartLanding* quickStartLanding(benchmark::State& state);

} // namespace bench
