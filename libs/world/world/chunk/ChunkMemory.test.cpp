// Chunk::memoryBytes counts what a chunk holds: the fixed arrays at their size, and the water a river brings on top.

#include "world/chunk/Chunk.h"
#include "world/chunk/ChunkMemory.h"
#include "world/coordinates/WorldGrid.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

using namespace world;

namespace {

	constexpr uint64_t kSeed = 4242;

	// A grassland chunk at the sheet's zero, with a river across it east to west when `river` is set.
	std::unique_ptr<Chunk> grassland(bool river) {
		ChunkSampleResult sample = makeUniformChunkSampleResult(BiomeWeights::single(Biome::TemperateGrassland), 200.0F);
		if (river) {
			sample.riverSegments.push_back({.x0 = -200.0, .y0 = 256.0, .x1 = 712.0, .y1 = 256.0, .halfWidth0 = 6.0F, .halfWidth1 = 6.0F, .s0 = 0.0, .s1 = 912.0});
		}
		auto chunk = std::make_unique<Chunk>(ChunkCoordinate{Sheet::Main, 0, 0}, std::move(sample), kSeed, WorldGrid::active());
		chunk->generate();
		return chunk;
	}

} // namespace

TEST(ChunkMemory, FixedArraysAreCountedAtTheirSize) {
	const ChunkMemory memory = grassland(false)->memoryBytes();
	EXPECT_EQ(memory.tiles, size_t{262'144} * sizeof(TileData));
	EXPECT_EQ(memory.renderTiles, static_cast<size_t>(kRenderTilesSide) * kRenderTilesSide * sizeof(TileRenderData));
	EXPECT_EQ(memory.groundMacro, kGroundMacroBytes);
	EXPECT_EQ(memory.total(), memory.tiles + memory.renderTiles + memory.groundMacro + memory.distanceField + memory.terrainPolygons +
								  memory.hydrology + memory.other);
	EXPECT_LT(memory.other, sizeof(Chunk));
}

TEST(ChunkMemory, ARiverAddsItsWater) {
	const ChunkMemory dry = grassland(false)->memoryBytes();
	const ChunkMemory wet = grassland(true)->memoryBytes();
	EXPECT_GT(wet.hydrology, dry.hydrology);
	EXPECT_GT(wet.terrainPolygons, dry.terrainPolygons);
	EXPECT_GT(wet.distanceField, dry.distanceField);
	EXPECT_EQ(wet.tiles, dry.tiles);
	EXPECT_GT(wet.total(), dry.total());
}

TEST(ChunkMemory, StringsCountOnlyTheirHeap) {
	EXPECT_EQ(stringHeapBytes(std::string("Grass")), 0U);
	const std::string longName(64, 'x');
	EXPECT_GE(stringHeapBytes(longName), 65U);
}

TEST(ChunkMemory, HashTablesGrowWithTheirElements) {
	std::unordered_map<int, std::vector<int>> table;
	const size_t empty = hashTableBytes(table);
	for (int i = 0; i < 100; ++i) {
		table[i];
	}
	EXPECT_GE(hashTableBytes(table), empty + 100 * sizeof(std::unordered_map<int, std::vector<int>>::value_type));
}
