// Cutting a field into strips and joining worked ground (docs/technical/ground-state-and-strips.md, Cost). A row's
// arguments are the field's size in square metres, its corners, and what is worked already (Worked). The label gives the
// strips it opens and the corners of the ground worked.

#include "StripCutter.h"

#include "FieldStore.h"
#include "WorkedGround.h"

#include <construction/ConstructionPoints.test.h>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace {

	using namespace fields;
	using Ground = std::vector<geometry::RegionPolygon>;

	constexpr StripSize kStrips{};

	enum Worked : std::int64_t {
		Nothing,
		HalfDone,	// every strip, to a stop somewhere along it
		AnotherWay, // every other strip, at another angle
	};

	// A square, or a wavy outline, a little off the rows so that every stop falls on a slanted edge.
	Field fieldOf(std::int64_t squareMeters, std::int64_t corners) {
		Field field{.frame = construction::test::landingFrame(), .rowMillidegrees = 17'000, .entity = 1};
		if (corners == 4) {
			const auto side = std::llround(1000.0 * std::sqrt(static_cast<double>(squareMeters)));
			field.ring = {{0, 0}, {side, 0}, {side, side}, {0, side}};
			return field;
		}
		const double radius = 1000.0 * std::sqrt(static_cast<double>(squareMeters) / std::numbers::pi);
		for (std::int64_t corner = 0; corner < corners; ++corner) {
			const double turn = 2.0 * std::numbers::pi * static_cast<double>(corner) / static_cast<double>(corners);
			const double reach = radius * (1.0 + 0.05 * std::sin(40.0 * turn));
			field.ring.push_back({std::llround(reach * std::cos(turn)), std::llround(reach * std::sin(turn))});
		}
		return field;
	}

	std::vector<StripKey> openStrips(const Field& field, const WorkedGround& worked) {
		const StripCutter	  cutter(field, worked, kStrips);
		std::vector<StripKey> open;
		const IndexRange	  bands = cutter.bands();
		for (std::int32_t band = bands.first; band < bands.end; ++band) {
			const IndexRange segments = cutter.segments(band);
			for (std::int32_t segment = segments.first; segment < segments.end; ++segment) {
				const StripKey key{
					.field = field.entity, .rowMillidegrees = field.rowMillidegrees, .band = band, .segment = fields::segmentNumber(segment)
				};
				if (!cutter.open(key).empty()) {
					open.push_back(key);
				}
			}
		}
		return open;
	}

	// From the low end of the strip, a third to two thirds of its length by its number.
	Ground partOf(const StripCutter& cutter, const StripKey& key, std::size_t number) {
		const Ground			open = cutter.open(key);
		const geometry::TreeBox box = boxOf(open.front().outer);
		const double			share = (static_cast<double>(number % 11) + 11.0) / 33.0;
		return cutter.openBetween(key, open.front(), std::llround(box.lowX), std::llround(box.lowX + (box.highX - box.lowX) * share));
	}

	struct Subject {
		Field				  field;
		WorkedGround		  worked;
		std::vector<StripKey> open;

		explicit Subject(const benchmark::State& state)
			: field(fieldOf(state.range(0), state.range(1))) {
			if (state.range(2) != Nothing) {
				Field worker = field;
				worker.rowMillidegrees = state.range(2) == AnotherWay ? 71'000 : field.rowMillidegrees;
				const StripCutter			cutter(worker, worked, kStrips);
				const std::vector<StripKey> keys = openStrips(worker, worked);
				Ground						done;
				for (std::size_t at = 0; at < keys.size(); at += state.range(2) == AnotherWay ? 2 : 1) {
					Ground ground = state.range(2) == AnotherWay ? cutter.open(keys[at]) : partOf(cutter, keys[at], at);
					std::ranges::move(ground, std::back_inserter(done));
				}
				worked.join(axesOf(worker), done);
			}
			open = openStrips(field, worked);
		}

		[[nodiscard]] std::string label() const {
			std::size_t corners = 0;
			for (const GroundPatch& patch : worked.patches()) {
				for (const geometry::RegionPolygon& polygon : patch.ground) {
					for (const geometry::Ring& ring : geometry::RegionRings(polygon)) {
						corners += ring.size();
					}
				}
			}
			return std::to_string(open.size()) + " strips, " + std::to_string(corners) + " corners";
		}
	};

	void BM_MakeTheCutter(benchmark::State& state) {
		const Subject subject(state);
		for (auto _ : state) {
			StripCutter cutter(subject.field, subject.worked, kStrips);
			benchmark::DoNotOptimize(cutter);
		}
		state.SetLabel(subject.label());
	}

	void BM_CutOneStrip(benchmark::State& state) {
		const Subject	  subject(state);
		const StripCutter cutter(subject.field, subject.worked, kStrips);
		std::size_t		  next = 0;
		for (auto _ : state) {
			benchmark::DoNotOptimize(cutter.open(subject.open[next]));
			next = (next + 7) % subject.open.size();
		}
		state.SetLabel(subject.label());
	}

	void BM_CutTheField(benchmark::State& state) {
		const Subject subject(state);
		for (auto _ : state) {
			benchmark::DoNotOptimize(openStrips(subject.field, subject.worked));
		}
		state.SetLabel(subject.label());
	}

	void BM_CutAStretch(benchmark::State& state) {
		const Subject	  subject(state);
		const StripCutter cutter(subject.field, subject.worked, kStrips);
		std::size_t		  next = 0;
		for (auto _ : state) {
			benchmark::DoNotOptimize(partOf(cutter, subject.open[next], next));
			next = (next + 7) % subject.open.size();
		}
		state.SetLabel(subject.label());
	}

	// One strip's part into the ground worked so far, from all over the field.
	void BM_JoinAStretch(benchmark::State& state) {
		const Subject		subject(state);
		const StripCutter	cutter(subject.field, subject.worked, kStrips);
		std::vector<Ground> stretches;
		for (std::size_t at = 0; at < subject.open.size(); at += std::max<std::size_t>(1, subject.open.size() / 32)) {
			stretches.push_back(partOf(cutter, subject.open[at], at));
		}
		std::size_t next = 0;
		for (auto _ : state) {
			state.PauseTiming();
			WorkedGround worked = subject.worked;
			state.ResumeTiming();
			worked.join(axesOf(subject.field), stretches[next]);
			benchmark::DoNotOptimize(worked);
			state.PauseTiming();
			next = (next + 1) % stretches.size();
			state.ResumeTiming();
		}
		state.SetLabel(subject.label());
	}

	// Every strip to reap of a field half sown and half ripe, each strip's neighbours of the other planting, with the cutter for it.
	void BM_CutAFieldToReap(benchmark::State& state) {
		constexpr GroundUse kTilled{.state = GroundState::Tilled};
		constexpr GroundUse kGreen{.state = GroundState::Sown, .planting = 1};
		constexpr GroundUse kRipe{.state = GroundState::Sown, .planting = 2};
		const Field			field = fieldOf(state.range(0), state.range(1));
		const RowAxes		rows = axesOf(field);
		WorkedGround		worked;
		Ground				green;
		Ground				ripe;
		{
			const StripCutter cutter(field, worked, kStrips);
			for (const StripKey& key : openStrips(field, worked)) {
				std::ranges::move(cutter.open(key), std::back_inserter((key.band + key.segment) % 2 == 0 ? green : ripe));
			}
		}
		for (const auto& [ground, use] : {std::pair(&green, kGreen), std::pair(&ripe, kRipe)}) {
			worked.join(rows, *ground);
			worked.move(rows, *ground, kTilled, use);
		}
		const auto	found = std::ranges::find(worked.patches(), kRipe, &GroundPatch::use);
		const auto	patch = static_cast<std::size_t>(std::distance(worked.patches().begin(), found));
		std::size_t open = 0;
		for (auto _ : state) {
			const StripCutter cutter(field, worked, patch, kStrips);
			open = 0;
			const IndexRange bands = cutter.bands(StripWork::Reap);
			for (std::int32_t band = bands.first; band < bands.end; ++band) {
				const IndexRange segments = cutter.segments(band, StripWork::Reap);
				for (std::int32_t segment = segments.first; segment < segments.end; ++segment) {
					const StripKey key{
						.field = field.entity,
						.rowMillidegrees = field.rowMillidegrees,
						.band = band,
						.segment = fields::segmentNumber(segment),
						.work = StripWork::Reap,
						.patch = static_cast<std::uint32_t>(patch)
					};
					open += cutter.open(key).empty() ? 0U : 1U;
				}
			}
			benchmark::DoNotOptimize(open);
		}
		state.SetLabel(std::to_string(open) + " strips");
	}

	void fieldsOfEverySize(benchmark::internal::Benchmark* benchmark) {
		benchmark->ArgNames({"m2", "corners", "worked"})->ArgsProduct({{1000, 5000, 10'000, 50'000}, {4, 1000}, {Nothing, HalfDone, AnotherWay}});
	}

} // namespace

BENCHMARK(BM_MakeTheCutter)->Apply(fieldsOfEverySize)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_CutOneStrip)->Apply(fieldsOfEverySize)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_CutAStretch)->Apply(fieldsOfEverySize)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_CutTheField)->Apply(fieldsOfEverySize)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_CutAFieldToReap)
	->ArgNames({"m2", "corners"})
	->ArgsProduct({{1000, 5000, 10'000, 50'000}, {4, 1000}})
	->Unit(benchmark::kMillisecond);
BENCHMARK(BM_JoinAStretch)->Apply(fieldsOfEverySize)->Unit(benchmark::kMicrosecond);
