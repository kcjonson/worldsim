// Chunk::memoryBytes counts what a chunk holds: the fixed arrays at their size, its view while it has one, and the water
// a river brings on top.

#include "world/chunk/Chunk.h"
#include "world/chunk/ChunkMemory.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <gtest/gtest.h>

#include <memory>
#include <utility>

using namespace world;

namespace {

	constexpr uint64_t kSeed = 4242;

	// A grassland chunk at the sheet's zero, in view, with a river across it east to west when `river` is set.
	std::unique_ptr<Chunk> grassland(bool river) {
		ChunkSampleResult sample = makeUniformChunkSampleResult(BiomeWeights::single(Biome::TemperateGrassland), 200.0F);
		if (river) {
			sample.riverSegments.push_back({.x0 = -200.0, .y0 = 256.0, .x1 = 712.0, .y1 = 256.0, .halfWidth0 = 6.0F, .halfWidth1 = 6.0F, .s0 = 0.0, .s1 = 912.0});
		}
		auto chunk = std::make_unique<Chunk>(test::chunkAt(0, 0), std::move(sample), kSeed, WorldGrid::active());
		chunk->generate();
		chunk->setView(std::make_shared<const ChunkView>(chunk->buildView()));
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
}

TEST(ChunkMemory, AChunkWithoutItsViewHoldsNoMacroOrDistanceField) {
	const std::unique_ptr<Chunk> chunk = grassland(true);
	const ChunkMemory			 inView = chunk->memoryBytes();
	chunk->dropView();
	const ChunkMemory held = chunk->memoryBytes();
	EXPECT_EQ(held.groundMacro, 0U);
	EXPECT_EQ(held.distanceField, 0U);
	EXPECT_EQ(held.total(), inView.total() - inView.groundMacro - inView.distanceField);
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
