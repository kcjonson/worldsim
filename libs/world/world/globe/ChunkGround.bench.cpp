// The globe's chunks against the sheet's on the same work: grassland with no water, semi-desert with one river, and
// grassland with a lake's shore through the middle. The sheet's own open land and river are BM_ChunkGenerate_AllLand and
// BM_ChunkSampleAndGenerate_RiverTrunk (chunk/TerrainPolygonBuilder.bench.cpp). The globe's river is made by hand, as
// nothing gathers the planet's rivers on the globe yet, so take BM_ChunkSample_RiverTrunk off the sheet's.

#include "ChunkGround.h"
#include "ChunksNear.h"
#include "GroundAnswers.h"
#include "GroundTestWorld.h"

#include "world/chunk/Chunk.h"
#include "world/chunk/LakeShoreTestWorld.h"
#include "world/chunk/TerrainSpeeds.h"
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

	void BM_ChunkGenerate_LakeShore(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		for (auto _ : state) {
			auto chunk = std::make_unique<world::Chunk>(
				world::shore_test::kLakeShoreChunk, world::shore_test::lakeShoreSample(), kSeed, world::WorldGrid::active()
			);
			chunk->generate();
			benchmark::DoNotOptimize(chunk->terrainPolygons());
		}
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

	void BM_SheetGroundAnswers(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		auto						  chunk = std::make_unique<world::Chunk>(
			 world::shore_test::kLakeShoreChunk, world::shore_test::lakeShoreSample(), kSeed, world::WorldGrid::active()
		 );
		chunk->generate();
		std::vector<world::WorldPoint> points;
		for (int i = 0; i < 1024; ++i) {
			points.push_back(world::Frame::atCorner(chunk->coordinate()).point(glm::dvec2((i * 379) % 480 + 15.7, (i * 211) % 480 + 15.4)));
		}
		std::size_t next = 0;
		for (auto _ : state) {
			const world::WorldPoint point = points[next];
			benchmark::DoNotOptimize(chunk->isInsideWater(point));
			benchmark::DoNotOptimize(chunk->biomeAt(point));
			benchmark::DoNotOptimize(world::drawnSurfaceAt(*chunk, point));
			next = (next + 1) % points.size();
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

	void BM_SheetChunkAt(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		world::WorldPoint			  point;
		double						  stride = 777.7;
		for (auto _ : state) {
			point = point + glm::dvec2(stride, -stride);
			stride = -stride;
			benchmark::DoNotOptimize(point.chunk());
		}
	}

} // namespace

BENCHMARK(BM_GlobeChunkGround_OpenLand)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_GlobeChunkGround_River)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_GlobeChunkGround_Shore)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ChunkGenerate_LakeShore)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_GlobeGroundAnswers)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_SheetGroundAnswers)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_GlobeChunkAt)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_SheetChunkAt)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_GlobeChunksNear)->Arg(0)->Arg(20)->Arg(128)->Arg(900)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_GlobePlaceInChunk)->Unit(benchmark::kMicrosecond);
