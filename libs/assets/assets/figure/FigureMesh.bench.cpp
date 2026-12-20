// One build of the base human's mesh in the Settler outfit, walking, at each of the figure's detail levels
// (skeleton-figures.md, section 5.15). The triangle and vertex counts are reported beside the time.

#include "assets/figure/Figure.test.h"
#include "assets/figure/FigureMesh.h"

#include <benchmark/benchmark.h>

#include <cstdint>

namespace {

	void buildWalkingSettler(benchmark::State& state) {
		const assets::HumanFigure human = assets::loadHumanFigure();
		const auto				  level = static_cast<uint8_t>(state.range(0));
		if (human.figure == nullptr || level >= human.figure->detailLevels.size()) {
			state.SkipWithError("the human figure did not load, or has no such level");
			return;
		}
		const auto build = [&](float phase, float turnRadians) {
			return assets::buildFigureMesh({
				.figure = *human.figure,
				.body = human.body,
				.outfit = human.settler,
				.clip = *human.figure->clip("walk"),
				.phase = phase,
				.turnRadians = turnRadians,
				.level = level,
				.view = human.view,
			});
		};
		// A walker's phase steps on most frames, so each build is a new phase and turn.
		int step = 0;
		for (auto pass : state) {
			const assets::FigureMesh built = build(static_cast<float>(step % 64) / 64.0F, static_cast<float>(step % 24) * 0.2618F);
			benchmark::DoNotOptimize(built.mesh.vertices.data());
			++step;
		}
		// The counts are one frame's, mid-stride and facing the viewer, so they are the same every run.
		const assets::FigureMesh counted = build(0.25F, 0.0F);
		state.counters["pxPerMeter"] = human.figure->detailLevels[level];
		state.counters["triangles"] = static_cast<double>(counted.mesh.indices.size() / 3);
		state.counters["vertices"] = static_cast<double>(counted.mesh.vertices.size());
	}

} // namespace

BENCHMARK(buildWalkingSettler)->DenseRange(0, 4)->Unit(benchmark::kMicrosecond);
