#pragma once

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkManager.h>
#include <world/coordinates/WorldGrid.h>

#include <cstdint>
#include <optional>

namespace ecs {

	// The chunks round the origin every test fixture's chunk region lies in.
	constexpr std::int32_t kFixtureChunkReach = 4;

	// Every fixture chunk with no placement yet is stored placed with nothing, as the game's placement does for a chunk
	// it generates empty: a mesh limit over it then need not wait for placement. `lo` and `hi` bound the chunks, for
	// a fixture whose region lies beyond the usual one: the chunks are the grid's steps from `lo`, so on a
	// sheet that wraps a bound past the seam names the wrapped column.
	inline void placeNothingElsewhere(assets::PlacementExecutor& executor,
									  world::ChunkCoordinate lo = {world::Sheet::Main, -kFixtureChunkReach, -kFixtureChunkReach},
									  world::ChunkCoordinate hi = {world::Sheet::Main, kFixtureChunkReach, kFixtureChunkReach}) {
		const world::WorldGrid& grid = world::WorldGrid::active();
		for (std::int32_t row = 0; row <= hi.row() - lo.row(); ++row) {
			for (std::int32_t column = 0; column <= hi.column() - lo.column(); ++column) {
				const std::optional<world::ChunkCoordinate> stepped = grid.neighbor(lo, column, row);
				if (!stepped.has_value()) {
					continue;
				}
				const world::ChunkCoordinate chunk = *stepped;
				if (executor.getChunkIndex(chunk) != nullptr) {
					continue;
				}
				assets::AsyncChunkPlacementResult empty{.grid = world::WorldGrid::active()};
				empty.coord = chunk;
				executor.storeChunkResult(std::move(empty));
			}
		}
	}

	// Placement data holding nothing anywhere in the fixture's chunk region, for a test that sets a
	// chunk manager on nav and has no placed obstacles of its own.
	struct EmptyPlacement {
		assets::PlacementExecutor executor{assets::AssetRegistry::Get()};

		EmptyPlacement() { placeNothingElsewhere(executor); }
	};

	// Every generated chunk of `chunks` marked placed (ChunkManager::markPlaced), for a fixture whose placement is an
	// executor of its own: what a chunk has placed is then what the executor stores for it.
	inline void placeEveryChunk(world::ChunkManager& chunks) {
		for (const world::Chunk* chunk : chunks.getLoadedChunks()) {
			chunks.markPlaced(chunk->coordinate());
		}
	}

} // namespace ecs
