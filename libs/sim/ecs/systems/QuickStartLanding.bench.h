#pragma once

// The benches' one way to the Quick Start landing: the shipped planet (WORLDSIM_PLANET names the
// .wsplanet, else the project's planets/quickstart.wsplanet) with the world asset definitions loaded once.

#include <world/coordinates/WorldPoint.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/sampling/LandingSite.h>

#include <benchmark/benchmark.h>
#include <glm/vec2.hpp>

#include <memory>

namespace bench {

	struct QuickStartLanding {
		std::shared_ptr<const worldgen::GeneratedWorld> planet;
		worldgen::LandingSite							landing;
		world::WorldPoint								drop; // the landing's spawn on the active grid, the planet's main sheet
	};

	// Quick Start's landing, found once. Null when there is none, the bench then skipped (no planet file) or
	// failed (a planet or asset definitions that won't load, or no site) with the reason.
	const QuickStartLanding* quickStartLanding(benchmark::State& state);

} // namespace bench
