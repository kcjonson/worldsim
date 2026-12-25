// How long a move order over unexplored ground takes to find where the seen ground ends, by how far off its goal is: the colony
// has walked 2 km each way from its landing. Argument: the goal's distance in metres.

#include "SeenGround.h"

#include "../visibility/SightPolygon.h"

#include <benchmark/benchmark.h>

#include <numbers>
#include <span>
#include <vector>

namespace {

	using geometry::globe::Frame;
	using geometry::globe::Place;
	using geometry::globe::Planet;
	using geometry::globe::SeenGround;

	void BM_LastSeenToward(benchmark::State& state) {
		const Planet planet(6'371'000'000);
		const Place	 landing = geometry::globe::placeAtLatitudeLongitude(planet, 14.3, 23.1);
		const Frame	 ground(planet, landing);
		SeenGround	 seen(planet);
		for (double along = -2'000.0; along <= 2'000.0; along += 40.0) {
			for (const glm::dvec2 at : {glm::dvec2(along, 0.0), glm::dvec2(0.0, along)}) {
				const Frame							eye(planet, ground.toPlace(at));
				const std::vector<geometry::Vec2i64> look = geometry::sightPolygon({0, 0}, 30'000);
				seen.add(eye, std::span(&look, 1));
			}
		}
		const double turn = static_cast<double>(state.range(0)) / 6'371'000.0 * 180.0 / std::numbers::pi;
		const Place	 goal = geometry::globe::placeAtLatitudeLongitude(planet, 14.3 - turn, 23.1);
		for ([[maybe_unused]] auto iteration : state) {
			benchmark::DoNotOptimize(seen.lastSeenToward(landing, goal, {}));
		}
	}

} // namespace

BENCHMARK(BM_LastSeenToward)->Arg(1'000)->Arg(100'000)->Arg(11'000'000)->Unit(benchmark::kMicrosecond);
