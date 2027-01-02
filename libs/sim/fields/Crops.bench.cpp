// What crops cost (docs/technical/crops.md, Cost), by the parts that are built: a day's growth of every planting, without
// the temperature it reads; an update of CropSystem at the most it does, with it; the stands of one patch; the ground of a
// stretch moving from one use to another; and a planting's end, alone and with what StripSystem does about it. A hectare is
// a square of 100 m.

#include "CropGrowth.h"
#include "FieldStore.h"
#include "FieldTestSupport.h"
#include "Plantings.h"
#include "RowAxes.h"
#include "StandLayout.h"
#include "WorkedGround.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <ecs/FieldSeed.test.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/World.h>
#include <ecs/systems/CropSystem.h>
#include <ecs/systems/StripSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/WeatherSystem.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundTestWorld.h>
#include <worldgen/data/Biome.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/data/WorldData.h>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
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

	// Registers crop() with a seed, and gives its id.
	std::uint32_t defineGrower(float lossPerDay) {
		(void)ecs::test::defineCrop(); // for its seed
		assets::AssetDefinition plant;
		plant.defName = "Bench_Crop";
		plant.cultivation = crop();
		plant.cultivation->seed = {.itemDefName = ecs::test::kSeed, .perSquareMeter = 0.5F};
		plant.cultivation->lossPerDay = lossPerDay;
		auto& registry = assets::AssetRegistry::Get();
		registry.registerTestDefinition(std::move(plant));
		return registry.getDefNameId("Bench_Crop");
	}

	std::shared_ptr<const worldgen::GeneratedWorld> planetWithClimate() {
		using worldgen::WorldField;
		auto made = world::globe::test_support::makeWorld(world::WorldGrid::active().planet(), 256, [](worldgen::TileId) {
			return worldgen::Biome::TemperateDeciduousForest;
		});
		for (worldgen::TileId tile = 0; tile < made->grid->tileCount(); ++tile) {
			const std::uint32_t roll = tile * 2'654'435'761U >> 12U;
			made->data.temperatureMean[tile] = static_cast<std::int16_t>(roll % 300U);
			made->data.temperatureRange[tile] = static_cast<std::int16_t>(roll % 200U);
		}
		made->validFields |= static_cast<std::uint32_t>(WorldField::TemperatureMean) | static_cast<std::uint32_t>(WorldField::TemperatureRange);
		return made;
	}

	// CropSystem's update over a skip that gives so many plantings all the days one update passes, each with its temperature.
	void BM_PassTheMostDays(benchmark::State& state) {
		const auto plantings = static_cast<std::int64_t>(state.range(0));
		const auto days = static_cast<std::int64_t>(ecs::CropSystem::kPlantingDaysPerUpdate) / plantings;
		FieldStore	 store(test::kRules);
		WorkedGround worked;
		ecs::World	 world;
		auto&		 time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		world.registerSystem<ecs::WeatherSystem>(planetWithClimate());
		auto& crops = world.registerSystem<ecs::CropSystem>();
		crops.setFields(&store, &worked);
		const std::uint32_t plant = defineGrower(0.0F); // none ends, or the days would stop there
		for (std::int64_t each = 0; each < plantings; ++each) {
			const std::int64_t west = each % 25 * 30'000;
			const std::int64_t north = each / 25 * 30'000;
			const Field		   field{
					   .frame = construction::test::landingFrame(),
					   .ring = rectangle(west, north, west + 20'000, north + 20'000),
					   .crop = plant,
					   .entity = static_cast<ecs::EntityID>(each + 1),
			   };
			crops.sow(field, {{rectangle(0, 0, 20'000, 20'000), {}}}); // nothing is tilled there, which its growth doesn't ask
		}
		time.skipTime(time.gameDaySeconds());
		crops.update(0.0F); // over the day they were sown on
		for (auto _ : state) {
			state.PauseTiming();
			for (PlantingId id = 1; id < crops.plantings().nextId(); ++id) {
				crops.setGrowth(id, {.degreeDays = 160.0 * static_cast<double>(id % 10)});
			}
			time.skipTime(static_cast<double>(days) * time.gameDaySeconds());
			const std::int64_t last = crops.lastDayPassed();
			state.ResumeTiming();
			crops.update(0.0F);
			if (crops.lastDayPassed() != last + days) {
				state.SkipWithError("it didn't pass all the days");
				break;
			}
		}
		assets::AssetRegistry::Get().clearDefinitions();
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

	// The same in the game: the update it ends in, CropSystem's and then StripSystem's, is what is timed. Counters give
	// CropSystem's part of it, the update after, and the dearest of them all until no strip is left to cut.
	void BM_EndAPlantingInItsField(benchmark::State& state) {
		using Microseconds = std::chrono::duration<double, std::micro>;
		constexpr std::int64_t kTileMm = 20'000;
		constexpr int		   kMostUpdates = 10'000;
		const std::int64_t	   side = sideOf(state.range(0));
		const auto			   placesOf = [](const geometry::Ring& ring) {
			world::PointRing places;
			for (const geometry::Vec2i64& corner : ring) {
				places.push_back(placeOf(rows(), corner));
			}
			return places;
		};
		std::vector<ecs::TileGround> tiles;
		for (std::int64_t north = 0; north < side; north += kTileMm) {
			for (std::int64_t west = 0; west < side; west += kTileMm) {
				tiles.push_back({.corners = placesOf(rectangle(west, north, west + kTileMm, north + kTileMm)), .known = true});
			}
		}
		double cropsPart = 0.0;
		double after = 0.0;
		double dearest = 0.0;
		double updates = 0.0;
		for (auto _ : state) {
			ecs::GoalTaskRegistry::Get().clear();
			FieldStore	 store(test::kRules);
			WorkedGround worked;
			ecs::World	 world;
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			auto& crops = world.registerSystem<ecs::CropSystem>();
			auto& strips = world.registerSystem<ecs::StripSystem>();
			crops.setFields(&store, &worked);
			strips.setFields(&store, &worked);
			strips.setGroundTaken([&tiles](ecs::EntityID) { return std::span<const ecs::TileGround>(tiles); });
			const RowAxes		unturned{.frame = rows().frame, .origin = {}, .rowMillidegrees = 0};
			const FieldId		id = store.add(unturned.frame, inRows(unturned, placesOf(rectangle(0, 0, side, side))), rows().rowMillidegrees).id;
			const ecs::EntityID entity = world.createEntity();
			store.setEntity(id, entity);
			(void)store.setCrop(id, defineGrower(0.03F));
			worked.join(rows(), {{rectangle(0, 0, side, side), {}}});
			const PlantingId planting = crops.sow(*store.get(id), halfOfEachBand(side));
			worked.move(rows(), {{rectangle(0, 0, side, side), {}}}, kTilled, kWorked);
			(void)worked.takeJoined(); // long since
			strips.setStripsCutPerUpdate(1'000'000);
			for (int update = 0; update < kMostUpdates && !strips.percentWorked(entity).has_value(); ++update) {
				strips.update(0.0F);
			}
			strips.setStripsCutPerUpdate(ecs::StripSystem::kStripsCutPerUpdate);
			if (strips.percentWorked(entity).value_or(0) == 0) {
				state.SkipWithError("nothing stands in the field");
				break;
			}
			crops.setGrowth(planting, {.degreeDays = 1500.0, .daysSinceRipe = 1000.0});

			const auto timed = [](ecs::ISystem& system) {
				const auto start = std::chrono::steady_clock::now();
				system.update(0.0F);
				return Microseconds(std::chrono::steady_clock::now() - start).count();
			};
			cropsPart = timed(crops);
			const double ending = cropsPart + timed(strips);
			state.SetIterationTime(ending / 1e6);
			dearest = std::max(dearest, ending);
			updates = 1.0;
			for (std::size_t cut = 0; cut != strips.stripsCut();) {
				cut = strips.stripsCut();
				const double next = timed(crops) + timed(strips);
				after = updates == 1.0 ? next : after;
				dearest = std::max(dearest, next);
				++updates;
			}
			if (!crops.plantings().all().empty() || strips.percentWorked(entity) != 0) {
				state.SkipWithError("its ground is not all open again");
				break;
			}
		}
		state.counters["crops_us"] = cropsPart;
		state.counters["after_us"] = after;
		state.counters["dearest_us"] = dearest;
		state.counters["updates"] = updates;
		ecs::GoalTaskRegistry::Get().clear();
		assets::AssetRegistry::Get().clearDefinitions();
	}

} // namespace

BENCHMARK(BM_GrowEveryPlanting)->ArgName("days")->Arg(1)->Arg(60)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_PassTheMostDays)->ArgName("plantings")->Arg(1)->Arg(100)->Arg(500)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_ListTheStands)->ArgNames({"m2", "cut"})->ArgsProduct({{10'000, 30'000}, {0, 1}})->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_MoveAStretch)->ArgName("m2")->Arg(10'000)->Arg(30'000)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_EndAPlanting)->ArgName("m2")->Arg(10'000)->Arg(30'000)->Unit(benchmark::kMicrosecond);
// Made afresh each time, which costs far more than what is timed.
BENCHMARK(BM_EndAPlantingInItsField)
	->ArgName("m2")
	->Arg(10'000)
	->Arg(30'000)
	->Iterations(10)
	->UseManualTime()
	->Unit(benchmark::kMicrosecond);
