// What crops cost (docs/technical/crops.md, Cost), by the parts that are built: a day's growth of every planting, without
// the temperature it reads; the stands of one patch; and the ground of a stretch moving from one use to another. A hectare
// is a square of 100 m.

#include "CropGrowth.h"
#include "Plantings.h"
#include "StandLayout.h"
#include "WorkedGround.h"

#include <assets/AssetDefinition.h>
#include <construction/ConstructionPoints.test.h>

#include <benchmark/benchmark.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace {

	using namespace fields;
	using Ground = std::vector<geometry::RegionPolygon>;

	constexpr GroundUse	   kTilled{.state = GroundState::Tilled};
	constexpr GroundUse	   kSown{.state = GroundState::Sown, .planting = 1};
	constexpr GroundUse	   kWorked{.state = GroundState::Worked};
	constexpr std::int64_t kBandMm = 1000;
	constexpr std::int64_t kStripMm = 10'000;

	geometry::Ring rectangle(std::int64_t west, std::int64_t north, std::int64_t east, std::int64_t south) {
		return {{west, north}, {east, north}, {east, south}, {west, south}};
	}

	RowAxes rows() {
		return {.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 17'000};
	}

	std::int64_t sideOf(std::int64_t squareMeters) {
		return std::llround(1000.0 * std::sqrt(static_cast<double>(squareMeters)));
	}

	// Every band of a square field from its near side to a stop of its own, which come to half the field between them.
	Ground halfOfEachBand(std::int64_t side) {
		Ground ground;
		for (std::int64_t band = 0; band * kBandMm < side; ++band) {
			const std::int64_t stop = side * (band * 7 % 11 + 11) / 32;
			ground.push_back({rectangle(0, band * kBandMm, stop, (band + 1) * kBandMm), {}});
		}
		return ground;
	}

	assets::Cultivation crop() {
		return {
			.baseC = 0.0F,
			.ceilingC = 30.0F,
			.stages =
				{{.ageClass = 0, .degreeDays = 120.0F},
				 {.ageClass = 1, .degreeDays = 230.0F},
				 {.ageClass = 2, .degreeDays = 450.0F},
				 {.ageClass = 3, .degreeDays = 200.0F},
				 {.ageClass = 4, .degreeDays = 400.0F}},
			.holdsDays = 30.0F,
			.lossPerDay = 0.03F,
		};
	}

	// Ten fields of ten plantings, from just sown to past ripe, through so many days at once.
	void BM_GrowEveryPlanting(benchmark::State& state) {
		const assets::Cultivation plant = crop();
		const GrowthPace		  pace{.rules = {.speed = 3.0}, .daysInYear = 365.0};
		const world::WorldPoint	  place = construction::test::at(0, 0);
		Plantings				  plantings;
		std::vector<Growth>		  before;
		for (ecs::EntityID field = 1; field <= 10; ++field) {
			for (std::int64_t day = 0; day < 10; ++day) {
				plantings.joinOrBegin({.field = field, .crop = 1, .day = day}, place);
				before.push_back({.degreeDays = 160.0 * static_cast<double>(day)});
			}
		}
		for (auto _ : state) {
			std::size_t index = 0;
			for (const Planting& planting : plantings.all()) {
				Growth growth = before[index++];
				for (std::int64_t day = 0; day < state.range(0); ++day) {
					passDay(growth, plant, 12.0 + static_cast<double>(day % 7), pace);
					benchmark::DoNotOptimize(yieldLeft(plant, growth, pace));
				}
				plantings.setGrowth(planting.id, growth);
			}
			benchmark::ClobberMemory();
		}
	}

	void BM_ListTheStands(benchmark::State& state) {
		constexpr std::int64_t kStandMm = 1050;
		const std::int64_t	   side = sideOf(state.range(0));
		WorkedGround		   worked;
		worked.join(rows(), {{rectangle(0, 0, side, side), {}}});
		if (state.range(1) != 0) {
			worked.move(rows(), halfOfEachBand(side), kTilled, kWorked);
		}
		const Ground& ground = worked.patches().front().ground;
		std::size_t	  stands = 0;
		for (auto _ : state) {
			const std::vector<Stand> list = standsIn(ground, 1, kStandMm, blockOver(ground, kStandMm));
			stands = list.size();
			benchmark::DoNotOptimize(list.data());
		}
		state.SetLabel(std::to_string(stands) + " stands");
	}

	// One strip of a field sown that far already, sown on from where its band stops.
	void BM_MoveAStretch(benchmark::State& state) {
		const std::int64_t side = sideOf(state.range(0));
		const Ground	   done = halfOfEachBand(side);
		WorkedGround	   halfSown;
		halfSown.join(rows(), {{rectangle(0, 0, side, side), {}}});
		halfSown.move(rows(), done, kTilled, kSown);
		static_cast<void>(halfSown.takeJoined());
		std::size_t band = 0;
		for (auto _ : state) {
			state.PauseTiming();
			WorkedGround			worked = halfSown;
			const geometry::TreeBox box = boxOf(done[band].outer);
			const auto				from = std::llround(box.highX);
			const auto				north = std::llround(box.lowY);
			const Ground			strip{{rectangle(from, north, from + kStripMm, north + kBandMm), {}}};
			band = (band + 7) % done.size();
			state.ResumeTiming();
			worked.move(rows(), strip, kTilled, kSown);
			benchmark::DoNotOptimize(worked);
		}
	}

	// A whole planting that dies back, into what was Worked beside it.
	void BM_EndAPlanting(benchmark::State& state) {
		const std::int64_t side = sideOf(state.range(0));
		WorkedGround	   sown;
		sown.join(rows(), {{rectangle(0, 0, side, side), {}}});
		sown.move(rows(), halfOfEachBand(side), kTilled, kSown);
		sown.move(rows(), {{rectangle(0, 0, side, side), {}}}, kTilled, kWorked);
		for (auto _ : state) {
			state.PauseTiming();
			WorkedGround worked = sown;
			state.ResumeTiming();
			worked.endPlanting(kSown.planting);
			benchmark::DoNotOptimize(worked);
		}
	}

} // namespace

BENCHMARK(BM_GrowEveryPlanting)->ArgName("days")->Arg(1)->Arg(60)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_ListTheStands)->ArgNames({"m2", "cut"})->ArgsProduct({{10'000, 30'000}, {0, 1}})->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_MoveAStretch)->ArgName("m2")->Arg(10'000)->Arg(30'000)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_EndAPlanting)->ArgName("m2")->Arg(10'000)->Arg(30'000)->Unit(benchmark::kMicrosecond);
