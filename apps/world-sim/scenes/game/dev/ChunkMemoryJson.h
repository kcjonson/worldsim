#pragma once

// The JSON of `/api/state?what=chunks`: every loaded chunk with what it holds in bytes by part, the totals, and the
// process's private bytes beside them, read on demand (world-coordinates.md section 9, what a hold costs). Bytes follow
// world/chunk/ChunkMemory.h's rules.

#include <assets/placement/PlacementExecutor.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkMemory.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace world {
	class ChunkManager;
}

namespace world_sim {

	/// What drawing holds for one chunk: its textures and baked mesh on the GPU, and on the CPU the baked mesh waiting
	/// for its upload, its groundcover instance lists, and the depth gather's sorted statics; and whether the last frame
	/// shaded its ground.
	struct ChunkDrawMemory {
		size_t textureGpu = 0;
		size_t bakedGpu = 0;
		size_t bakedPending = 0;
		size_t groundcover = 0;
		size_t depthStatics = 0;
		bool   drawn = false;

		[[nodiscard]] size_t cpu() const { return bakedPending + groundcover + depthStatics; }
		[[nodiscard]] size_t gpu() const { return textureGpu + bakedGpu; }
	};

	/// One loaded chunk's row. A chunk still generating has no ground bytes yet (its worker is writing them); a chunk
	/// not yet placed has no index.
	struct ChunkMemoryRow {
		world::ChunkCoordinate				  chunk;
		std::string							  biome; ///< the primary biome at its middle; empty until it is ready
		bool								  ready = false;
		bool								  placed = false;
		size_t								  placedEntities = 0;
		world::ChunkMemory					  ground;
		assets::PlacementExecutor::ChunkMemory placement;
		ChunkDrawMemory						  drawing;

		/// Bytes in the process's own memory: everything but what is on the GPU.
		[[nodiscard]] size_t cpu() const { return ground.total() + placement.total() + drawing.cpu(); }
	};

	struct ChunkMemorySources {
		const world::ChunkManager*		 chunks = nullptr;
		const assets::PlacementExecutor* placement = nullptr; ///< none: no chunk is placed
		std::function<ChunkDrawMemory(world::ChunkCoordinate)> drawing; ///< none: nothing is drawn
	};

	/// A row for every loaded chunk, in the chunk manager's order.
	[[nodiscard]] std::vector<ChunkMemoryRow> chunkMemoryRows(const ChunkMemorySources& sources);

	/// What the process holds: its private bytes (Windows' PrivateUsage), and of them the bytes its heap has handed out
	/// and not had back, which leaves out what the heap keeps after a free. Either is none on a platform that doesn't
	/// report it yet.
	struct ProcessMemory {
		std::optional<uint64_t> privateBytes;
		std::optional<uint64_t> heapBytes;
	};
	[[nodiscard]] ProcessMemory processMemory();

	/// A figure of `process` that is none prints as null.
	[[nodiscard]] std::string chunkMemoryJson(const std::vector<ChunkMemoryRow>& rows, const ProcessMemory& process);

} // namespace world_sim
