#include "AirTemperature.h"

#include "worldgen/data/GeneratedWorld.h"
#include "worldgen/data/PlanetParams.h"
#include "worldgen/data/WorldData.h"
#include "worldgen/grid/SphereGrid.h"

#include <globe/Place.h>

#include <benchmark/benchmark.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace {

	using geometry::globe::Place;
	using geometry::globe::Planet;

	// Enough cells that scattered places miss the caches, as they do on the game's planets.
	std::shared_ptr<const worldgen::GeneratedWorld> makePlanet() {
		constexpr std::uint32_t kSubdivision = 512;
		auto					world = std::make_shared<worldgen::GeneratedWorld>();
		world->params.gridSubdivision = kSubdivision;
		worldgen::setPlanet(*world, world->params);
		world->grid = std::make_shared<worldgen::SphereGrid>(kSubdivision);
		const worldgen::TileId count = world->grid->tileCount();
		world->data.elevation.resize(count);
		world->data.temperatureMean.resize(count);
		world->data.temperatureRange.resize(count);
		for (worldgen::TileId tile = 0; tile < count; ++tile) {
			const std::uint32_t roll = tile * 2'654'435'761U >> 12U;
			world->data.elevation[tile] = roll % 3U == 0 ? -100.0F : 100.0F;
			world->data.temperatureMean[tile] = static_cast<std::int16_t>(roll % 300U);
			world->data.temperatureRange[tile] = static_cast<std::int16_t>(roll % 200U);
		}
		world->validFields = static_cast<std::uint32_t>(worldgen::WorldField::Elevation) |
							 static_cast<std::uint32_t>(worldgen::WorldField::TemperatureMean) |
							 static_cast<std::uint32_t>(worldgen::WorldField::TemperatureRange);
		return world;
	}

	void BM_AirTemperature_DailyMean(benchmark::State& state) {
		const auto							  world = makePlanet();
		const worldgen::globe::AirTemperature air(world);
		const Planet						  ground = Planet::ofRadiusMeters(world->derived.planetRadiusMeters);
		std::vector<Place>					  places;
		for (int i = 0; i < 4096; ++i) {
			places.push_back(
				geometry::globe::placeAtLatitudeLongitude(ground, (i * 379) % 1790 / 10.0 - 89.5, (i * 2111) % 3600 / 10.0 - 180.0)
			);
		}
		std::size_t next = 0;
		double		seconds = 0.0;
		for (auto _ : state) {
			benchmark::DoNotOptimize(air.dailyMean(places[next], {.startOrbitFraction = 0.3, .secondsSinceStart = seconds}));
			next = (next + 1) % places.size();
			seconds += 86400.0;
		}
	}

	void BM_AirTemperature_Constructor(benchmark::State& state) {
		const auto world = makePlanet();
		for (auto _ : state) {
			const worldgen::globe::AirTemperature air(world);
			benchmark::DoNotOptimize(&air);
			benchmark::ClobberMemory();
		}
	}

	BENCHMARK(BM_AirTemperature_DailyMean);
	BENCHMARK(BM_AirTemperature_Constructor)->Unit(benchmark::kMillisecond);

} // namespace
