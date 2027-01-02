// BM_StripSystem: what keeping the open strips of a field with a crop, and its seed in storage, costs an update. range(0)
// the field's square metres, a square with its rows off its sides, range(1) the trees on it, each a body of 0.4 m, range(2)
// what happens first, range(3) how many more fields of 400 square metres with the same crop, and storage containers with its
// seed, there are:
// - 0: nothing was known of the field, and all its tiles come known at once.
// - 1: its rows are turned.
// - 2: nothing, and 1,000 updates are run.
// - 3: twenty at work stop at once, on a field whose every strip is worked for part of its length.
// - 4: seed comes into storage for such a field, so tilling opens once the strips to sow are taken back to wait for it, and
//   then it goes again, and they are put back on offer. The updates are all those.
// - 5: it and the others, all sown, ripen at once.
// - 6: what stands ripe on them all begins to lose its yield at once.
// The time is of all the updates until one cuts nothing. It tells how many those were, the dearest of them in microseconds,
// and the strips open at the end, and fails when none is.

#include "StripSystem.h"

#include "CropSystem.h"
#include "TimeSystem.h"
#include "WeatherSystem.h"

#include "../FieldSeed.test.h"
#include "../GoalTaskRegistry.h"
#include "../TestClimate.test.h"
#include "../TestPlanetClock.test.h"
#include "../World.h"

#include <construction/ConstructionPoints.test.h>
#include <core/BoxTree.h>
#include <core/Vec2i64.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/RowAxes.h>
#include <fields/StripCutter.h>
#include <fields/StripKey.h>
#include <fields/WorkedGround.h>
#include <polygon/Region.h>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace {

	using namespace ecs;
	using Microseconds = std::chrono::duration<double, std::micro>;

	enum class Before : std::uint8_t { Nothing, RowsTurned, Settled, WorkStopped, TillingOpens, Ripens, TurnsPastRipe };

	constexpr std::int64_t kTileMm = 20'000;
	constexpr std::int64_t kTrunkMm = 200; // from its middle to each side
	constexpr int		   kSettledUpdates = 1000;
	constexpr int		   kMostUpdatesToSort = 10'000;
	constexpr std::size_t  kWorkers = 20;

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

	geometry::Vec2i64 cornerOfOther(std::int64_t other) {
		return {(other % 10) * 30'000, -(other / 10 + 2) * 30'000};
	}

	// Each strip from its low end, a third to two thirds of its length.
	void workInPart(const fields::Field& field, const fields::StripSize& size, fields::WorkedGround& worked) {
		const fields::StripCutter			 cutter(field, worked, size);
		std::vector<geometry::RegionPolygon> done;
		std::size_t							 number = 0;
		const fields::IndexRange			 bands = cutter.bands();
		for (std::int32_t band = bands.first; band < bands.end; ++band) {
			const fields::IndexRange segments = cutter.segments(band);
			for (std::int32_t segment = segments.first; segment < segments.end; ++segment) {
				const fields::StripKey key{
					.field = field.entity, .rowMillidegrees = field.rowMillidegrees, .band = band, .segment = fields::segmentNumber(segment)
				};
				for (const geometry::RegionPolygon& piece : cutter.open(key)) {
					const geometry::TreeBox box = fields::boxOf(piece.outer);
					const double			share = (static_cast<double>(number++ % 11) + 11.0) / 33.0;
					const auto				low = std::llround(box.lowX);
					std::ranges::move(
						cutter.openBetween(key, piece, low, std::llround(box.lowX + (box.highX - box.lowX) * share)),
						std::back_inserter(done)
					);
				}
			}
		}
		worked.join(fields::axesOf(field), done);
	}

	// From all over the field, each after two metres, and none of them claims a strip, so the next update ends them all.
	void stopWork(StripSystem& strips, fields::WorkedGround& worked, EntityID field, EntityID worker) {
		const std::vector<OpenStrip> open(strips.openStrips(field).begin(), strips.openStrips(field).end());
		for (std::size_t each = 0; each < kWorkers; ++each) {
			const OpenStrip& strip = open[each * open.size() / kWorkers];
			(void)strips.beginStretch(worker, strip.key, strip.startFor(strip.firstEnd));
			(void)worked.moveOn(worker, strip.key, 2000.0);
		}
	}

	// All of each field, a planting to each.
	void sowAll(const fields::FieldStore& store, fields::WorkedGround& worked, CropSystem& crops) {
		for (const fields::Field& field : store.all()) {
			const fields::RowAxes					   drawn{.frame = field.frame, .origin = {}, .rowMillidegrees = 0};
			const std::vector<geometry::RegionPolygon> whole{fields::movedToRows(drawn, fields::axesOf(field), field.ring).value()};
			worked.join(fields::axesOf(field), whole);
			(void)crops.sow(field, whole);
		}
	}

	void setAllGrowth(CropSystem& crops, const fields::Growth& growth) {
		std::vector<fields::PlantingId> sown;
		std::ranges::transform(crops.plantings().all(), std::back_inserter(sown), &fields::Planting::id);
		for (const fields::PlantingId planting : sown) {
			crops.setGrowth(planting, growth);
		}
	}

	void BM_StripSystem(benchmark::State& state) {
		const auto					  side = std::llround(1000.0 * std::sqrt(static_cast<double>(state.range(0))));
		const auto					  before = static_cast<Before>(state.range(2));
		const world::Frame			  frame = construction::test::landingFrame();
		const std::int64_t			  others = state.range(3);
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
			(void)store.setCrop(id, ecs::test::defineCrop(0.5F, 1.05F));
			const bool	   opens = before == Before::TillingOpens;
			const bool	   ripens = before == Before::Ripens || before == Before::TurnsPastRipe;
			const EntityID seed = ecs::test::seedStoreAt(world, frame.point(geometry::Vec2i64{-5000, 0}), opens ? 0 : 1'000'000);
			if (opens || ripens) {
				world.registerSystem<TimeSystem>(testPlanetClock());
				world.registerSystem<WeatherSystem>(ecs::test::planetAt(120, 0));
				world.registerSystem<CropSystem>().setFields(&store, &worked);
			}
			auto& strips = world.registerSystem<StripSystem>();
			strips.setFields(&store, &worked);
			std::map<EntityID, std::vector<TileGround>> tilesOn{{field, tiles}};
			for (std::int64_t other = 0; other < others; ++other) {
				const geometry::Vec2i64 corner = cornerOfOther(other);
				const fields::FieldId	otherId = store.add(frame, square(corner, kTileMm), 17'000).id;
				const EntityID			entity = world.createEntity();
				store.setEntity(otherId, entity);
				(void)store.setCrop(otherId, store.get(id)->crop);
				ecs::test::seedStoreAt(world, frame.point(corner - geometry::Vec2i64{5000, 0}), 1000);
				tilesOn[entity] = {{.corners = frame.ring(square(corner, kTileMm)), .known = true}};
			}
			strips.setGroundTaken([&tilesOn](EntityID on) { return std::span<const TileGround>(tilesOn.at(on)); });
			if (before == Before::WorkStopped || opens) {
				workInPart(store.all().front(), store.config().strips, worked);
				(void)worked.takeJoined(); // long since
			}
			if (ripens) {
				sowAll(store, worked, world.getSystem<CropSystem>());
				(void)worked.takeJoined(); // long since
			}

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
			if (opens) {
				const auto		  onOffer = [&] { return strips.openStrips(field, fields::StripWork::Sow).size(); };
				const std::size_t all = onOffer();
				dearest = 0.0;
				updates = 0.0;
				micros = 0.0;
				ecs::test::setSeedIn(world, seed, 1'000'000);
				while (!strips.mayBeginStrip(field) && updates < kMostUpdatesToSort) {
					micros += run(static_cast<int>(updates) + 1);
				}
				const std::size_t left = onOffer();
				ecs::test::setSeedIn(world, seed, 0);
				while (onOffer() < all && updates < kMostUpdatesToSort) {
					micros += run(static_cast<int>(updates) + 1);
				}
				if (all == 0 || left > all / 2 || onOffer() < all) {
					state.SkipWithError("the strips to sow weren't taken back and put on offer again");
					break;
				}
			} else if (before != Before::Nothing) {
				if (before == Before::RowsTurned) {
					(void)store.setRows(id, 61'000);
				} else if (before == Before::WorkStopped) {
					stopWork(strips, worked, field, world.createEntity());
				} else if (ripens) {
					constexpr fields::Growth kRipe{.degreeDays = static_cast<double>(ecs::test::kRipeDegreeDays)};
					setAllGrowth(world.getSystem<CropSystem>(), kRipe);
					if (before == Before::TurnsPastRipe) {
						run(1);
						setAllGrowth(world.getSystem<CropSystem>(), {.degreeDays = kRipe.degreeDays, .daysSinceRipe = 6.0});
					}
				}
				dearest = 0.0;
				updates = 0.0;
				micros = run(before == Before::Settled ? kSettledUpdates : 1);
			}
			state.SetIterationTime(micros / 1e6);
			open = static_cast<double>(strips.openStrips(field, ripens ? fields::StripWork::Reap : fields::StripWork::Till).size());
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
		->Args({10'000, 500, static_cast<std::int64_t>(Before::Nothing), 0})
		->Args({10'000, 500, static_cast<std::int64_t>(Before::RowsTurned), 0})
		->Args({10'000, 500, static_cast<std::int64_t>(Before::WorkStopped), 0})
		->Args({50'000, 2500, static_cast<std::int64_t>(Before::WorkStopped), 0})
		->Args({100'000, 5000, static_cast<std::int64_t>(Before::Nothing), 0})
		->Args({30'000, 0, static_cast<std::int64_t>(Before::TillingOpens), 0})
		->Args({10'000, 0, static_cast<std::int64_t>(Before::Ripens), 9})
		->Args({30'000, 0, static_cast<std::int64_t>(Before::Ripens), 9})
		->Args({10'000, 0, static_cast<std::int64_t>(Before::TurnsPastRipe), 9})
		->Args({30'000, 0, static_cast<std::int64_t>(Before::TurnsPastRipe), 9})
		->UseManualTime()
		->Unit(benchmark::kMillisecond);
	// So little of a settled run is timed that the library, left to choose, would cut the field afresh thousands of times.
	BENCHMARK(BM_StripSystem)
		->Args({10'000, 500, static_cast<std::int64_t>(Before::Settled), 0})
		->Args({10'000, 500, static_cast<std::int64_t>(Before::Settled), 50})
		->Args({100'000, 5000, static_cast<std::int64_t>(Before::Settled), 0})
		->Iterations(5)
		->UseManualTime()
		->Unit(benchmark::kMillisecond);

} // namespace
