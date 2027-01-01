// BM_StripSystem: what keeping a field's open strips costs an update. range(0) the field's square metres, a square with its
// rows off its sides, range(1) the trees on it, each a body of 0.4 m, range(2) what happens first:
// - 0: nothing was known of the field, and all its tiles come known at once.
// - 1: its rows are turned.
// - 2: nothing, and 1,000 updates are run.
// The time is of all the updates until one cuts nothing. It tells how many those were, the dearest of them in microseconds,
// and the strips open at the end, and fails when none is.

#include "StripSystem.h"

#include "../GoalTaskRegistry.h"
#include "../World.h"

#include <construction/ConstructionPoints.test.h>
#include <core/Vec2i64.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/WorkedGround.h>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace {

	using namespace ecs;
	using Microseconds = std::chrono::duration<double, std::micro>;

	enum class Before : std::uint8_t { Nothing, RowsTurned, Settled };

	constexpr std::int64_t kTileMm = 20'000;
	constexpr std::int64_t kTrunkMm = 200; // from its middle to each side
	constexpr int		   kSettledUpdates = 1000;

	geometry::Ring square(const geometry::Vec2i64& low, std::int64_t side) {
		return {low, low + geometry::Vec2i64{side, 0}, low + geometry::Vec2i64{side, side}, low + geometry::Vec2i64{0, side}};
	}

	std::vector<TileGround> tilesOf(const world::Frame& frame, std::int64_t side, std::int64_t trees) {
		std::mt19937								random(1);
		std::uniform_int_distribution<std::int64_t> along(0, side);
		std::vector<geometry::Vec2i64>				trunks;
		for (std::int64_t tree = 0; tree < trees; ++tree) {
			const std::int64_t x = along(random);
			trunks.push_back({x, along(random)});
		}
		std::vector<TileGround> tiles;
		for (std::int64_t y = 0; y < side; y += kTileMm) {
			for (std::int64_t x = 0; x < side; x += kTileMm) {
				TileGround tile{.corners = frame.ring(square({x, y}, kTileMm)), .known = true};
				for (const geometry::Vec2i64& trunk : trunks) {
					if (trunk.x + kTrunkMm > x && trunk.x - kTrunkMm < x + kTileMm && trunk.y + kTrunkMm > y && trunk.y - kTrunkMm < y + kTileMm) {
						const geometry::Vec2i64 corner = trunk - geometry::Vec2i64{kTrunkMm, kTrunkMm};
						tile.taken.push_back({.position = frame.point(trunk), .outline = frame.ring(square(corner, 2 * kTrunkMm))});
					}
				}
				std::ranges::sort(tile.taken);
				tiles.push_back(std::move(tile));
			}
		}
		return tiles;
	}

	void BM_StripSystem(benchmark::State& state) {
		const auto					  side = std::llround(1000.0 * std::sqrt(static_cast<double>(state.range(0))));
		const auto					  before = static_cast<Before>(state.range(2));
		const world::Frame			  frame = construction::test::landingFrame();
		const std::vector<TileGround> tiles = tilesOf(frame, side, state.range(1));
		double						  dearest = 0.0;
		double						  updates = 0.0;
		double						  open = 0.0;
		for (auto _ : state) {
			GoalTaskRegistry::Get().clear();
			World				 world;
			fields::FieldStore	 store(fields::test::kRules);
			fields::WorkedGround worked;
			const fields::FieldId id = store.add(frame, square({0, 0}, side), 17'000).id;
			const EntityID		  field = world.createEntity();
			store.setEntity(id, field);
			auto& strips = world.registerSystem<StripSystem>();
			strips.setFields(&store, &worked);
			strips.setGroundTaken([&tiles](EntityID) { return std::span<const TileGround>(tiles); });

			updates = 0.0;
			const auto run = [&](int least) {
				double total = 0.0;
				for (std::size_t cut = 0; updates < least || cut != strips.stripsCut();) {
					cut = strips.stripsCut();
					const auto start = std::chrono::steady_clock::now();
					strips.update(0.0F);
					const double micros = Microseconds(std::chrono::steady_clock::now() - start).count();
					dearest = std::max(dearest, micros);
					total += micros;
					++updates;
				}
				return total;
			};
			double micros = run(1);
			if (before != Before::Nothing) {
				if (before == Before::RowsTurned) {
					(void)store.setRows(id, 61'000);
				}
				dearest = 0.0;
				updates = 0.0;
				micros = run(before == Before::Settled ? kSettledUpdates : 1);
			}
			state.SetIterationTime(micros / 1e6);
			open = static_cast<double>(strips.openStrips(field).size());
		}
		if (open == 0.0) {
			state.SkipWithError("no strip is open");
		}
		state.counters["updates"] = updates;
		state.counters["dearest_us"] = dearest;
		state.counters["open"] = open;
		GoalTaskRegistry::Get().clear();
	}
	BENCHMARK(BM_StripSystem)
		->Args({10'000, 500, static_cast<std::int64_t>(Before::Nothing)})
		->Args({10'000, 500, static_cast<std::int64_t>(Before::RowsTurned)})
		->Args({10'000, 500, static_cast<std::int64_t>(Before::Settled)})
		->Args({100'000, 5000, static_cast<std::int64_t>(Before::Nothing)})
		->Args({100'000, 5000, static_cast<std::int64_t>(Before::Settled)})
		->UseManualTime()
		->Unit(benchmark::kMillisecond);

} // namespace
