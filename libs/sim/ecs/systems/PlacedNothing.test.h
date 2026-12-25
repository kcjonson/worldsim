#pragma once

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/GroundKeeper.h>

#include <cstdint>
#include <utility>
#include <vector>

namespace ecs {

	// The chunks round the origin every test fixture's chunk region lies in.
	constexpr std::int32_t kFixtureChunkReach = 4;

	// Every fixture chunk with no placement yet is stored placed with nothing, as the game's placement does for a chunk
	// it generates empty: a mover's ground over it then need not wait for placement. `region` is the chunks, for a fixture
	// whose region lies beyond the usual one.
	inline void placeNothingElsewhere(
		assets::PlacementExecutor&					executor,
		const std::vector<world::ChunkCoordinate>& region = world::test::chunksAround(world::test::chunkAt(0, 0), kFixtureChunkReach)
	) {
		for (const world::ChunkCoordinate& chunk : region) {
			if (executor.getChunkIndex(chunk) != nullptr) {
				continue;
			}
			assets::AsyncChunkPlacementResult empty{};
			empty.coord = chunk;
			executor.storeChunkResult(std::move(empty));
		}
	}

	// Placement data holding nothing anywhere in the fixture's chunk region, for a test that sets nav's
	// ground and has no placed obstacles of its own.
	struct EmptyPlacement {
		assets::PlacementExecutor executor{assets::AssetRegistry::Get()};

		EmptyPlacement() { placeNothingElsewhere(executor); }
	};

	// Every chunk of `ground` marked placed, for a fixture whose placement is an executor of its own: what a chunk has
	// placed is then what the executor stores for it.
	inline void placeEveryChunk(world::globe::GroundKeeper& ground) {
		for (const world::globe::GroundChange& change : ground.subscribe(world::globe::GroundScope::All)->take()) {
			if (change.kind == world::globe::GroundChangeKind::Ready) {
				ground.markPlaced(change.name, ground.version(change.name));
			}
		}
	}

} // namespace ecs
