// A chunk's ground on the same work each time: grassland with no water, semi-desert with one river, and grassland with a
// lake's shore through the middle; and what is asked of places every frame.

#include "ChunkGround.h"
#include "ChunksNear.h"
#include "GroundAnswers.h"
#include "GroundTestWorld.h"

#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <benchmark/benchmark.h>

#include <cstddef>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace {

	using geometry::globe::GroundPatch;
	using geometry::globe::Place;
	using geometry::globe::Planet;
	using world::Biome;
	using namespace world::globe;

	constexpr std::uint64_t kSeed = 424242;

	Planet earth() {
		return Planet::ofRadiusMeters(test_support::kEarthRadiusMeters);
	}

	// A chunk near 45 degrees.
	ChunkName middling(const GroundChunks& chunks) {
		return {.band = chunks.lastBand() / 2, .number = 1000};
	}

	struct MakeArgs {
		const GroundChunks&					 chunks;
		const worldgen::globe::PlanetBiomes& planet;
		std::span<const GroundPatch>		 water;
		ChunkName							 name;
	};
	void runMake(benchmark::State& state, const MakeArgs& args) {
		std::size_t	 bytes = 0;
		std::int64_t samples = 0;
		for (auto _ : state) {
			const ChunkGround ground =
				makeChunkGround({.chunks = args.chunks, .planet = args.planet, .water = args.water, .name = args.name});
			bytes = ground.bytes();
			samples = ground.noiseSamples;
			benchmark::DoNotOptimize(ground.amounts.data());
		}
		state.counters["KB"] = static_cast<double>(bytes) / 1024.0;
		state.counters["noiseSamples"] = static_cast<double>(samples);
	}

	void BM_GlobeChunkGround_OpenLand(benchmark::State& state) {
		const GroundChunks					chunks(earth());
		const worldgen::globe::PlanetBiomes planet(test_support::makeUniform(earth(), Biome::TemperateGrassland));
		runMake(state, {.chunks = chunks, .planet = planet, .water = {}, .name = middling(chunks)});
	}

	void BM_GlobeChunkGround_River(benchmark::State& state) {
		const GroundChunks					chunks(earth());
		const worldgen::globe::PlanetBiomes planet(test_support::makeUniform(earth(), Biome::SemiDesert));
		const ChunkName						name = middling(chunks);
		const Planet						round = earth();
		// Only what comes near the chunk, as a gather would give.
		const std::vector<GroundPatch> river =
			test_support::makeRiver({.planet = round, .middle = chunks.frame(name).origin(), .lengthMeters = 700.0});
		runMake(state, {.chunks = chunks, .planet = planet, .water = river, .name = name});
	}

	void BM_GlobeChunkGround_Shore(benchmark::State& state) {
		const GroundChunks					chunks(earth());
		const worldgen::globe::PlanetBiomes planet(test_support::makeWorld(earth(), 64, [](worldgen::TileId tile) {
			return tile % 2 == 0 ? Biome::Lake : Biome::TemperateGrassland;
		}));
		runMake(
			state, {.chunks = chunks, .planet = planet, .water = {}, .name = test_support::nextShoreChunk(chunks, planet, middling(chunks))}
		);
	}

	// What a plant asks of a spot, and a mover of the ground under it: all over a chunk with a shore.
	void BM_GlobeGroundAnswers(benchmark::State& state) {
		const GroundChunks					chunks(earth());
		const worldgen::globe::PlanetBiomes planet(test_support::makeWorld(earth(), 64, [](worldgen::TileId tile) {
			return tile % 2 == 0 ? Biome::Lake : Biome::TemperateGrassland;
		}));
		const ChunkName						name = test_support::nextShoreChunk(chunks, planet, middling(chunks));
		const ChunkGround					ground = makeChunkGround({.chunks = chunks, .planet = planet, .water = {}, .name = name});
		const GroundAnswers					answers(chunks, ground, world::defaultSurfaceFieldParams(kSeed));
		const geometry::globe::Frame		frame = chunks.frame(name);
		std::vector<Place>					places;
		for (int i = 0; i < 1024; ++i) {
			places.push_back(frame.toPlace(glm::dvec2((i * 379) % 480 - 240.3, (i * 211) % 480 - 240.6)));
		}
		std::size_t next = 0;
		for (auto _ : state) {
			const Place& place = places[next];
			benchmark::DoNotOptimize(answers.isInsideWater(place));
			benchmark::DoNotOptimize(answers.biomeAt(place));
			benchmark::DoNotOptimize(answers.surfaceAt(place));
			next = (next + 1) % places.size();
		}
	}

	// Places all over the planet, one after another.
	void BM_GlobeChunkAt(benchmark::State& state) {
		const GroundChunks chunks(earth());
		std::vector<Place> places;
		for (int i = 0; i < 1024; ++i) {
			places.push_back(
				placeAtLatitudeLongitude(earth(), -89.9 + 0.175 * i, 137.507 * i - 360.0 * static_cast<int>(137.507 * i / 360.0) - 180.0)
			);
		}
		std::size_t next = 0;
		for (auto _ : state) {
			benchmark::DoNotOptimize(chunks.chunkAt(places[next]));
			next = (next + 1) % places.size();
		}
	}

	// The ground a mover needs, asked for from one step to the next: places all over a square of 1.6 km.
	std::vector<Place> placesAbout(const GroundChunks& chunks) {
		const geometry::globe::Frame frame = chunks.frame(middling(chunks));
		std::vector<Place>			 out;
		for (int i = 0; i < 1024; ++i) {
			out.push_back(frame.toPlace(glm::dvec2((i * 379) % 1600 - 800.3, (i * 211) % 1600 - 800.6)));
		}
		return out;
	}

	void BM_GlobeChunksNear(benchmark::State& state) {
		const GroundChunks		 chunks(earth());
		ChunkBorders			 borders(chunks);
		const std::vector<Place> places = placesAbout(chunks);
		std::size_t				 next = 0;
		for (auto _ : state) {
			benchmark::DoNotOptimize(chunksNear(borders, std::span(&places[next], 1), static_cast<double>(state.range(0))));
			next = (next + 1) % places.size();
		}
	}

	void BM_GlobePlaceInChunk(benchmark::State& state) {
		const GroundChunks chunks(earth());
		ChunkBorders	   borders(chunks);
		const ChunkName	   name = middling(chunks);
		double			   east = 0.0;
		for (auto _ : state) {
			east = east < 200.0 ? east + 1.7 : -200.0;
			benchmark::DoNotOptimize(borders.place(name, glm::dvec2(east, 30.0)));
		}
	}

	// Points a few tens of metres apart round the test origin, as a frame of the game has them.
	template <typename Work>
	void overPoints(benchmark::State& state, const Work& work) {
		const world::WorldGrid::Scope  grid{world::test::earth()};
		const world::WorldPoint		   middle = world::test::origin();
		std::vector<world::WorldPoint> points;
		for (int i = 0; i < 1024; ++i) {
			points.push_back(middle + glm::dvec2((i * 379) % 1600 - 800.3, (i * 211) % 1600 - 800.6));
		}
		std::size_t next = 0;
		for (auto _ : state) {
			benchmark::DoNotOptimize(work(points[next], points[(next + 1) % points.size()]));
			next = (next + 1) % points.size();
		}
	}
	void BM_PointOffset(benchmark::State& state) {
		overPoints(state, [](const auto& from, const auto& to) { return offset(from, to); });
	}
	void BM_PointDistance(benchmark::State& state) {
		overPoints(state, [](const auto& from, const auto& to) { return distanceMeters(from, to); });
	}
	void BM_PointChunk(benchmark::State& state) {
		overPoints(state, [](const auto& from, const auto&) { return from.chunk(); });
	}
	void BM_PointAdd(benchmark::State& state) {
		overPoints(state, [](const auto& from, const auto&) { return from + glm::dvec2(1.7, -0.3); });
	}
	void BM_FrameMeters(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earth()};
		const world::Frame			  frame = world::Frame::at(world::test::origin());
		overPoints(state, [&frame](const auto& from, const auto&) { return frame.metersExact(from); });
	}

} // namespace

BENCHMARK(BM_GlobeChunkGround_OpenLand)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_GlobeChunkGround_River)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_GlobeChunkGround_Shore)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_GlobeGroundAnswers)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_GlobeChunkAt)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_PointOffset);
BENCHMARK(BM_PointDistance);
BENCHMARK(BM_PointChunk);
BENCHMARK(BM_PointAdd);
BENCHMARK(BM_FrameMeters);
BENCHMARK(BM_GlobeChunksNear)->Arg(0)->Arg(20)->Arg(128)->Arg(900)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_GlobePlaceInChunk)->Unit(benchmark::kMicrosecond);
