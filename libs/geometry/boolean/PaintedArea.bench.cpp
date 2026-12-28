// What one step of a brush costs: a move that turns, so that it is fixed into the painted ground, and the outline after it, as a
// frame of dragging asks. Passes side by side first, their edges a millimetre apart over 30 m, since cutting such edges is
// what could change how the painting works. Argument: the passes made before the timed ones, or the outline's points, and then
// the bends a frame brings.

#include "PaintedArea.h"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace {

	using geometry::BrushShape;
	using geometry::PaintedArea;
	using geometry::PaintedAreaArgs;
	using geometry::Vec2i64;

	constexpr std::int64_t kWidthMm = 4000;
	constexpr std::int64_t kPassMm = 30'000;
	constexpr std::int64_t kStepMm = 250;

	PaintedAreaArgs brush(BrushShape shape) {
		return {.shape = shape, .widthMm = kWidthMm, .touchMm = 4, .maxPoints = 2000};
	}

	// Pass number `pass` of a stroke that goes back and forth, each `spacingMm` beside the last. It weaves by more than the path's
	// tolerance, so that it takes corners.
	std::vector<Vec2i64> passBeside(std::int64_t pass, std::int64_t spacingMm) {
		std::vector<Vec2i64> points;
		for (std::int64_t along = 0; along <= kPassMm; along += kStepMm) {
			const std::int64_t weave = std::abs((along / kStepMm) % 8 - 4) * 12;
			points.emplace_back(pass % 2 == 0 ? along : kPassMm - along, pass * spacingMm + weave);
		}
		return points;
	}

	// The same pass with a bend at every step.
	std::vector<Vec2i64> bendsBeside(std::int64_t pass, std::int64_t spacingMm) {
		std::vector<Vec2i64> points = passBeside(pass, spacingMm);
		for (std::size_t step = 0; step < points.size(); ++step) {
			points[step].y = pass * spacingMm + (step % 2 == 0 ? 0 : 48);
		}
		return points;
	}

	void timeSteps(benchmark::State& state, const PaintedArea& before, const std::vector<Vec2i64>& steps, std::size_t stepsPerOutline = 1) {
		std::size_t points = 0;
		double		worst = 0.0;
		for ([[maybe_unused]] auto iteration : state) {
			PaintedArea area = before;
			double		total = 0.0;
			std::size_t outlines = 0;
			for (std::size_t next = 0; next < steps.size(); ++outlines) {
				const std::size_t end = std::min(next + stepsPerOutline, steps.size());
				const auto		  start = std::chrono::steady_clock::now();
				for (; next < end; ++next) {
					area.moveTo(steps[next]);
				}
				const geometry::PaintedOutline outline = area.outline();
				const double				   seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
				points = outline.ring.size();
				total += seconds;
				worst = std::max(worst, seconds);
			}
			state.SetIterationTime(total / static_cast<double>(outlines));
		}
		state.counters["points"] = static_cast<double>(points);
		state.counters["worstStepMs"] = worst * 1000.0;
	}

	void passes(benchmark::State& state, BrushShape shape, std::int64_t spacingMm) {
		PaintedArea area(brush(shape), {0, 0});
		for (std::int64_t pass = 0; pass < state.range(0); ++pass) {
			for (const Vec2i64& point : passBeside(pass, spacingMm)) {
				area.moveTo(point);
			}
		}
		timeSteps(state, area, passBeside(state.range(0), spacingMm));
	}

	// A brush's width and a millimetre apart, leaving a slit, and one millimetre apart, edge along edge.
	void BM_PaintStepPassesABrushApart(benchmark::State& state) {
		passes(state, BrushShape::Circle, kWidthMm + 1);
	}
	void BM_PaintStepPassesABrushApartSquare(benchmark::State& state) {
		passes(state, BrushShape::Square, kWidthMm + 1);
	}
	void BM_PaintStepPassesAMillimetreApart(benchmark::State& state) {
		passes(state, BrushShape::Circle, 1);
	}

	// Rows with bare ground between, until the outline has the points asked for.
	constexpr std::int64_t kRowsMm = kWidthMm + 1000;
	std::int64_t paintRows(PaintedArea& area, std::size_t points) {
		std::int64_t row = 0;
		for (; row < 200 && area.outline().ring.size() < points; ++row) {
			for (const Vec2i64& point : passBeside(row, kRowsMm)) {
				area.moveTo(point);
			}
		}
		return row;
	}

	void BM_PaintStepAtPoints(benchmark::State& state) {
		PaintedArea		   area(brush(BrushShape::Circle), {0, 0});
		const std::int64_t row = paintRows(area, static_cast<std::size_t>(state.range(0)));
		timeSteps(state, area, passBeside(row, kRowsMm));
	}

	// As a frame that brings several pointer events: a bend at each, and one outline after them.
	void BM_PaintFrameOfBendsAtPoints(benchmark::State& state) {
		PaintedArea		   area(brush(BrushShape::Circle), {0, 0});
		const std::int64_t row = paintRows(area, static_cast<std::size_t>(state.range(0)));
		timeSteps(state, area, bendsBeside(row, kRowsMm), static_cast<std::size_t>(state.range(1)));
	}

} // namespace

BENCHMARK(BM_PaintStepPassesABrushApart)->Arg(1)->Arg(4)->Arg(12)->Iterations(5)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_PaintStepPassesABrushApartSquare)->Arg(1)->Arg(4)->Arg(12)->Iterations(5)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_PaintStepPassesAMillimetreApart)->Arg(1)->Arg(4)->Arg(12)->Iterations(5)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_PaintStepAtPoints)->Arg(100)->Arg(500)->Arg(1000)->Iterations(5)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_PaintFrameOfBendsAtPoints)
	->ArgNames({"points", "bends"})
	->ArgsProduct({{100, 1000}, {1, 4, 16}})
	->Iterations(5)
	->UseManualTime()
	->Unit(benchmark::kMillisecond);
