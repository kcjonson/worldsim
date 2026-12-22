// Worker-thread cost of the waterline build (terrain-polygons-architecture.md
// section 6: "a few tens of ms on the worker"). Two hand-built extended tile fields:
//
//  - Archipelago: water wherever a 40 m value noise exceeds one half, dozens of
//    lakes and islands; the shore-heaviest chunk a real planet would make.
//  - AllOcean: every tile water, so the only ring is the synthetic closure.
//
// Three generated chunks, the tiles from Chunk::generate plus its apron, timing
// the build alone:
//
//  - LakeShore: a lake's shore crossing the chunk as the per-tile biome pick draws
//    it from a planet blend band (LakeShoreTestWorld.h), with its bays and
//    headlands; the shore a lake or coast chunk carries.
//  - RiverSource: the carved-river test world's headwater (RiverNetwork2D geometry
//    through GeneratedWorldSampler), where the trunk starts and its springs and
//    feeders fan out, with its channel rings (D7).
//  - RiverTrunk: ~520 m of the ~10 m wide meandering trunk.
//
// Plus Chunk::generate end to end for an all-land and an all-water chunk, to show
// the builder against the rest of generation. Counters report ring vertex counts.

#include "world/chunk/ApronField.h"
#include "world/chunk/Chunk.h"
#include "world/chunk/ChunkSampleResult.h"
#include "world/chunk/GeneratedWorldSampler.h"
#include "world/chunk/LakeShoreTestWorld.h"
#include "world/chunk/RiverTestWorld.h"
#include "world/chunk/TerrainPolygonBuilder.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <random/HashNoise.h>

#include <benchmark/benchmark.h>

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace {

	using world::Biome;
	using world::BiomeWeights;
	using world::Chunk;
	using world::ChunkCoordinate;
	using world::ChunkTerrainPolygons;
	using world::kExtendedSize;
	using world::TerrainPolygonBuilder;
	using world::TileData;

	constexpr uint64_t kSeed = 424242;

	std::vector<TileData> makeTiles(bool (*isWater)(int32_t ex, int32_t ey), Biome water) {
		std::vector<TileData> tiles(static_cast<size_t>(kExtendedSize) * static_cast<size_t>(kExtendedSize));
		for (int32_t ey = 0; ey < kExtendedSize; ++ey) {
			for (int32_t ex = 0; ex < kExtendedSize; ++ex) {
				TileData& t		 = tiles[static_cast<size_t>(ey) * static_cast<size_t>(kExtendedSize) + static_cast<size_t>(ex)];
				t.primaryBiome	 = isWater(ex, ey) ? water : Biome::TemperateGrassland;
				t.secondaryBiome = t.primaryBiome;
			}
		}
		return tiles;
	}

	bool archipelago(int32_t ex, int32_t ey) {
		return foundation::valueNoise3(static_cast<float>(ex) / 40.0F, static_cast<float>(ey) / 40.0F, 0.0F, 7U) > 0.5F;
	}

	bool allWater(int32_t, int32_t) {
		return true;
	}

	void reportCounts(benchmark::State& state, const ChunkTerrainPolygons& polys) {
		size_t ringVerts = 0;
		size_t navVerts	 = 0;
		for (const auto& r : polys.rings) {
			ringVerts += r.ring.size();
		}
		for (const auto& r : polys.navRings) {
			navVerts += r.ring.size();
		}
		state.counters["rings"]		= static_cast<double>(polys.rings.size());
		state.counters["ringVerts"] = static_cast<double>(ringVerts);
		state.counters["navRings"]	= static_cast<double>(polys.navRings.size());
		state.counters["navVerts"]	= static_cast<double>(navVerts);
	}

	void runBuild(benchmark::State& state, bool (*isWater)(int32_t, int32_t), Biome water) {
		const ChunkCoordinate						 coord{world::Sheet::Main, 3, -2};
		const std::vector<TileData>					 tiles = makeTiles(isWater, water);
		const TerrainPolygonBuilder::ExtendedTileFn fn	  = [&tiles](int32_t ex, int32_t ey) -> const TileData& {
			return tiles[static_cast<size_t>(ey) * static_cast<size_t>(kExtendedSize) + static_cast<size_t>(ex)];
		};
		// Channel-free, so only the extended tiles are ever asked.
		const TerrainPolygonBuilder::BiomeWaterFn waterFn = [&fn](int64_t tx, int64_t ty) {
			return world::isBiomeWater(fn(static_cast<int32_t>(tx + world::kApronTiles), static_cast<int32_t>(ty + world::kApronTiles)));
		};
		ChunkTerrainPolygons polys;
		for (auto _ : state) {
			polys = TerrainPolygonBuilder::build(coord, kSeed, fn, waterFn, {}, {}, world::WorldGrid::active());
			benchmark::DoNotOptimize(polys);
		}
		reportCounts(state, polys);
	}

	void runGeneratedBuild(benchmark::State& state, ChunkCoordinate coord, world::ChunkSampleResult sampled, uint64_t worldSeed) {
		auto chunk = std::make_unique<Chunk>(coord, std::move(sampled), worldSeed, world::WorldGrid::active());
		chunk->generate();
		world::ChunkNeighborhood   neighborhood(coord, chunk->biomeData(), worldSeed, world::WorldGrid::active());
		const world::ApronField	   apron = world::ApronField::build(neighborhood, chunk->biomeData().rasterHydrology(world::WorldGrid::active(), coord));
		const world::ExtendedTiles extended(*chunk, apron);
		const TerrainPolygonBuilder::ExtendedTileFn fn = [&extended](int32_t ex, int32_t ey) -> const TileData& {
			return extended.at(ex, ey);
		};
		const world::ChunkSampleResult& sample = chunk->biomeData();
		const int64_t cornerX = static_cast<int64_t>(coord.column()) * world::kChunkSize;
		const int64_t cornerY = static_cast<int64_t>(coord.row()) * world::kChunkSize;
		const TerrainPolygonBuilder::BiomeWaterFn waterFn = [&neighborhood, cornerX, cornerY](int64_t tx, int64_t ty) {
			return neighborhood.isBiomeWaterAt(cornerX + tx, cornerY + ty);
		};
		const auto rivers = sample.riverSegmentsIn(world::WorldGrid::active(), coord);
		const auto ponds = sample.pondBlobsIn(world::WorldGrid::active(), coord);
		ChunkTerrainPolygons polys;
		for (auto _ : state) {
			polys = TerrainPolygonBuilder::build(coord, worldSeed, fn, waterFn, rivers, ponds, world::WorldGrid::active());
			benchmark::DoNotOptimize(polys);
		}
		reportCounts(state, polys);
		state.counters["segments"] = static_cast<double>(sample.riverSegments.size());
	}

	// The chunk the given steps from the carved river's corner.
	void runRiverBuild(benchmark::State& state, std::int32_t east, std::int32_t south) {
		const world::river_test::CarvedRiverWorld world = world::river_test::makeCarvedRiverWorld();
		const world::GeneratedWorldSampler			sampler(world.world, world::WorldGrid::active());
		const ChunkCoordinate						coord = world.chunk(east, south);
		runGeneratedBuild(state, coord, sampler.sampleChunk(coord), sampler.getWorldSeed());
	}

	void BM_TerrainPolygonBuilder_LakeShore(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		runGeneratedBuild(state, world::shore_test::kLakeShoreChunk, world::shore_test::lakeShoreSample(), kSeed);
	}

	void BM_TerrainPolygonBuilder_Archipelago(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		runBuild(state, archipelago, Biome::Lake);
	}

	void BM_TerrainPolygonBuilder_AllOcean(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		runBuild(state, allWater, Biome::Ocean);
	}

	void BM_TerrainPolygonBuilder_RiverSource(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		runRiverBuild(state, 0, 0);
	}

	void BM_TerrainPolygonBuilder_RiverTrunk(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		runRiverBuild(state, 0, -1);
	}

	void runGenerate(benchmark::State& state, Biome biome) {
		for (auto _ : state) {
			auto chunk = std::make_unique<Chunk>(
				ChunkCoordinate{world::Sheet::Main, 3, -2}, world::makeUniformChunkSampleResult(BiomeWeights::single(biome), 1.0F), kSeed
			, world::WorldGrid::active());
			chunk->generate();
			benchmark::DoNotOptimize(chunk->terrainPolygons());
		}
	}

	void BM_ChunkGenerate_AllLand(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		runGenerate(state, Biome::TemperateGrassland);
	}

	void BM_ChunkGenerate_AllWater(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		runGenerate(state, Biome::Ocean);
	}

	// Sampling (the river and pond gather) plus generation, on the trunk chunk: what
	// the gather margin costs the tile raster, which scans every gathered segment.
	void BM_ChunkSampleAndGenerate_RiverTrunk(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		const world::river_test::CarvedRiverWorld world = world::river_test::makeCarvedRiverWorld();
		const world::GeneratedWorldSampler			sampler(world.world, world::WorldGrid::active());
		const ChunkCoordinate						trunk = world.chunk(0, -1);
		size_t										segments = 0;
		for (auto _ : state) {
			auto chunk = std::make_unique<Chunk>(trunk, sampler.sampleChunk(trunk), sampler.getWorldSeed(), world::WorldGrid::active());
			chunk->generate();
			segments = chunk->biomeData().riverSegments.size();
			benchmark::DoNotOptimize(chunk->terrainPolygons());
		}
		state.counters["segments"] = static_cast<double>(segments);
	}

	// The sampling (river and pond gather) alone, the part of the above the
	// gather margin grows directly.
	void BM_ChunkSample_RiverTrunk(benchmark::State& state) {
		const world::WorldGrid::Scope grid{world::test::earthSheet()};
		const world::river_test::CarvedRiverWorld world = world::river_test::makeCarvedRiverWorld();
		const world::GeneratedWorldSampler			sampler(world.world, world::WorldGrid::active());
		const ChunkCoordinate						trunk = world.chunk(0, -1);
		for (auto _ : state) {
			benchmark::DoNotOptimize(sampler.sampleChunk(trunk));
		}
	}

} // namespace

BENCHMARK(BM_TerrainPolygonBuilder_LakeShore)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_TerrainPolygonBuilder_Archipelago)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_TerrainPolygonBuilder_AllOcean)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_TerrainPolygonBuilder_RiverSource)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_TerrainPolygonBuilder_RiverTrunk)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ChunkGenerate_AllLand)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ChunkGenerate_AllWater)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ChunkSampleAndGenerate_RiverTrunk)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ChunkSample_RiverTrunk)->Unit(benchmark::kMillisecond);
