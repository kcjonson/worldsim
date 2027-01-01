// What a painted outline of the most points a field may have costs to judge, which the Paint tool does each time the
// pointer has moved: its shape, and what it overlaps or touches, alone and beside a field of as many points.

#include "FieldStore.h"

#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <construction/DrawnAreas.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <benchmark/benchmark.h>

#include <cmath>
#include <cstdint>
#include <numbers>

namespace {

	constexpr int		   kPoints = 1000;
	constexpr double	   kRadiusMm = 60'000.0;
	constexpr double	   kWaveMm = 2000.0;
	constexpr std::int64_t kGapMm = 1000;

	// A wavy outline round `center`, so no two edges in a row run the same way.
	geometry::Ring wavyOutline(geometry::Vec2i64 center) {
		geometry::Ring ring;
		for (int index = 0; index < kPoints; ++index) {
			const double angle = 2.0 * std::numbers::pi * index / kPoints;
			const double radius = kRadiusMm + kWaveMm * std::sin(angle * 40.0);
			ring.push_back({center.x + std::llround(std::cos(angle) * radius), center.y + std::llround(std::sin(angle) * radius)});
		}
		return ring;
	}

	// The neighbour is to the north-east, so that the two boxes meet and the outlines have to be read.
	void BM_VerdictOnAFullOutline(benchmark::State& state) {
		const world::Frame				frame = construction::test::drawing::landingFrame();
		construction::ConstructionWorld foundations;
		fields::FieldStore				store(
			 {.outline = {.maxPoints = kPoints, .leastPointDistanceMm = 500, .leastAreaSquareMeters = 4.0}, .rowLineSpacingMeters = 1.0}
		 );
		const construction::DrawnAreas areas(foundations, store);
		if (state.range(0) == 1) {
			const auto away = std::llround((2.0 * (kRadiusMm + kWaveMm) + static_cast<double>(kGapMm)) / std::numbers::sqrt2);
			if (!store.add(frame, wavyOutline({away, away}), 0).refusal.empty()) {
				state.SkipWithError("the neighbour was refused");
				return;
			}
		}
		const geometry::Ring outline = wavyOutline({0, 0});
		if (!store.shapeRefusal(outline).empty() || !areas.overlapRefusal(frame, outline).empty() ||
			!areas.touchRefusal(frame, outline).empty()) {
			state.SkipWithError("the outline was refused, so not all of it was judged");
			return;
		}
		for (auto _ : state) {
			benchmark::DoNotOptimize(store.shapeRefusal(outline));
			benchmark::DoNotOptimize(areas.overlapRefusal(frame, outline));
			benchmark::DoNotOptimize(areas.touchRefusal(frame, outline));
		}
	}

} // namespace

BENCHMARK(BM_VerdictOnAFullOutline)->ArgName("neighbours")->Arg(0)->Arg(1)->Unit(benchmark::kMillisecond);
