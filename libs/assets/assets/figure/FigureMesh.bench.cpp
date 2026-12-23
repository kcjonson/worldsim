// One build of the base human's mesh in the Settler outfit, walking, at each of the figure's detail levels
// (skeleton-figures.md, section 5.15). The triangle and vertex counts are reported beside the time. The same in clothes
// drawn on slots from neck to foot, and the cutting of a jacket, which is once a load (garment-slots.md). Then a sleeper
// under the Straw Bed's blanket: readying the cover's script, which is once an asset load; one run of it, which is
// once each time he lies down; and one build of his mesh over the cloth it gave, which is once a detail level
// (section 5.16).

#include "assets/figure/Figure.test.h"
#include "assets/figure/FigureCover.h"
#include "assets/figure/FigureMesh.h"
#include "assets/figure/GarmentCut.h"
#include "assets/figure/GarmentDrawings.test.h"

#include <benchmark/benchmark.h>
#include <test-support/TempFolder.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

	void buildWalker(benchmark::State& state, const assets::HumanFigure& human, const std::vector<assets::FigureWorn>& outfit) {
		const auto level = static_cast<uint8_t>(state.range(0));
		if (human.figure == nullptr || level >= human.figure->detailLevels.size()) {
			state.SkipWithError("the human figure did not load, or has no such level");
			return;
		}
		const auto build = [&](float phase, float turnRadians) {
			return assets::buildFigureMesh({
				.figure = *human.figure,
				.body = human.body,
				.outfit = outfit,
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

	void buildWalkingSettler(benchmark::State& state) {
		const assets::HumanFigure human = assets::loadHumanFigure();
		buildWalker(state, human, human.settler);
	}

	[[nodiscard]] assets::HumanFigure withDrawnGarments() {
		assets::HumanFigure			   human = assets::loadHumanFigure();
		const test_support::TempFolder folder{"garment-bench"};
		if (human.figure != nullptr) {
			assets::addTestGarments(human, folder.path());
		}
		return human;
	}

	void buildWalkingInDrawnClothes(benchmark::State& state) {
		const assets::HumanFigure		human = withDrawnGarments();
		std::vector<assets::FigureWorn> outfit;
		for (const char* name : {"TuxedoShirt", "SlotTrousers", "SlotGloves", "SlotBoots", "TuxedoJacket"}) {
			if (!human.garments.contains(name)) {
				state.SkipWithError("a drawn garment did not load");
				return;
			}
			outfit.push_back(assets::wornGarment(*human.garments.at(name), {.garment = name, .colors = {}}));
		}
		buildWalker(state, human, outfit);
	}

	void cutAJacket(benchmark::State& state) {
		const assets::HumanFigure human = withDrawnGarments();
		if (!human.garments.contains("TuxedoJacket")) {
			state.SkipWithError("a drawn garment did not load");
			return;
		}
		for (auto pass : state) {
			std::vector<assets::DrawingIssue> issues;
			benchmark::DoNotOptimize(assets::cutGarment(*human.garments.at("TuxedoJacket"), *human.figure, issues));
		}
	}

	[[nodiscard]] assets::UseCover blanket() {
		const std::filesystem::path scripts = test_support::repoRoot() / "assets" / "shared" / "scripts";
		assets::UseCover			cover{
					   .scriptPath = "@shared/blanket.lua",
					   .script = scripts / "blanket.lua",
					   .preludeDir = scripts / "lib",
					   .outline = {{-0.41F, -0.18F}, {0.41F, -0.18F}, {0.41F, 1.69F}, {-0.41F, 1.69F}},
		   };
		cover.params.setString("color", "#6B7A56");
		cover.params.setString("hemColor", "#8A9670");
		cover.params.setString("hemWidth", "0.05");
		cover.params.setString("hemLod", "24");
		cover.params.setString("upTo", "0.62");
		cover.params.setString("hang", "0.14");
		return cover;
	}

	void readyABlanketScript(benchmark::State& state) {
		const assets::UseCover cover = blanket();
		for (auto pass : state) {
			assets::CoverScript script(cover);
			benchmark::DoNotOptimize(&script);
		}
	}

	// Arg 0 runs a script that does nothing, so its time is a run's fixed cost: the inputs made and the call.
	void spreadABlanket(benchmark::State& state) {
		const assets::HumanFigure human = assets::loadHumanFigure();
		if (human.figure == nullptr) {
			state.SkipWithError("the human figure did not load");
			return;
		}
		const test_support::TempFolder temporary{"cover-bench"};
		assets::UseCover			   cover = blanket();
		if (state.range(0) == 0) {
			cover.script = temporary.path() / "nothing.lua";
			std::ofstream(cover.script) << "";
		}
		assets::CoverScript		   script(cover);
		const assets::CoverSleeper sleeper = assets::coverSleeper(*human.figure, human.body, human.settler, *human.figure->clip("sleep"), {.restTop = 0.36F});
		uint32_t				   seed = 0;
		size_t					   shapes = 0;
		for (auto pass : state) {
			shapes = script.spread(sleeper, ++seed).cloth.shapes.size();
			benchmark::DoNotOptimize(shapes);
		}
		state.counters["shapes"] = static_cast<double>(shapes);
	}

	void poseASleeperForACover(benchmark::State& state) {
		const assets::HumanFigure human = assets::loadHumanFigure();
		if (human.figure == nullptr) {
			state.SkipWithError("the human figure did not load");
			return;
		}
		for (auto pass : state) {
			const assets::CoverSleeper sleeper = assets::coverSleeper(*human.figure, human.body, human.settler, *human.figure->clip("sleep"), {.restTop = 0.36F});
			benchmark::DoNotOptimize(sleeper.parts.data());
		}
	}

	void buildACoveredSleeper(benchmark::State& state) {
		const assets::HumanFigure human = assets::loadHumanFigure();
		const auto				  level = static_cast<uint8_t>(state.range(0));
		if (human.figure == nullptr || level >= human.figure->detailLevels.size()) {
			state.SkipWithError("the human figure did not load, or has no such level");
			return;
		}
		const assets::CoverSleeper sleeper = assets::coverSleeper(*human.figure, human.body, human.settler, *human.figure->clip("sleep"), {.restTop = 0.36F});
		const assets::CoverSpread  spread = assets::CoverScript(blanket()).spread(sleeper, 1);
		size_t					   triangles = 0;
		int						   step = 0;
		for (auto pass : state) {
			const assets::FigureMesh built = assets::buildFigureMesh({
				.figure = *human.figure,
				.body = human.body,
				.outfit = human.settler,
				.clip = *human.figure->clip("sleep"),
				.turnRadians = static_cast<float>(step++ % 24) * 0.2618F,
				.pins = {.restTop = 0.36F},
				.cloth = &spread.cloth,
				.level = level,
				.view = human.view,
			});
			triangles = built.mesh.indices.size() / 3;
			benchmark::DoNotOptimize(built.mesh.vertices.data());
		}
		state.counters["pxPerMeter"] = human.figure->detailLevels[level];
		state.counters["triangles"] = static_cast<double>(triangles);
	}

} // namespace

BENCHMARK(buildWalkingSettler)->DenseRange(0, 4)->Unit(benchmark::kMicrosecond);
BENCHMARK(buildWalkingInDrawnClothes)->DenseRange(0, 4)->Unit(benchmark::kMicrosecond);
BENCHMARK(cutAJacket)->Unit(benchmark::kMillisecond);
BENCHMARK(readyABlanketScript)->Unit(benchmark::kMicrosecond);
BENCHMARK(spreadABlanket)->Arg(0)->Arg(1)->Unit(benchmark::kMicrosecond);
BENCHMARK(poseASleeperForACover)->Unit(benchmark::kMicrosecond);
BENCHMARK(buildACoveredSleeper)->DenseRange(0, 4)->Unit(benchmark::kMicrosecond);
