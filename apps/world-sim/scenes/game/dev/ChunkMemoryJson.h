#pragma once

// The JSON of `/api/state?what=chunks`: every loaded chunk with its holds by kind and what it holds in bytes by part,
// the totals (with the chunks things hold and their bytes, overall and by kind), and the process's private bytes beside them, read on demand (world-coordinates.md section 9, what a hold costs). Bytes follow
// world/chunk/ChunkMemory.h's rules.

#include "scenes/game/dev/ChunkDrawMemory.h"

#include <assets/placement/PlacementExecutor.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkHold.h>
#include <world/chunk/ChunkMemory.h>

#include <array>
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

	/// One loaded chunk's row. A chunk still generating has no ground bytes yet (its worker is writing them); a chunk
	/// not yet placed has no index.
	struct ChunkMemoryRow {
		world::ChunkCoordinate				  chunk;
		std::string							  biome; ///< the primary biome at its middle; empty until it is ready
		bool								  ready = false;
		bool								  placed = false;
		bool								  held = false; ///< a thing holds it (heldByThing)
		size_t								  placedEntities = 0;
		std::array<uint64_t, world::kHoldKindCount> holds{}; ///< its holds of each kind, by HoldKind
		world::ChunkMemory					  ground;
		assets::PlacementExecutor::PlacedChunkMemory placement;
		ChunkDrawMemory						  drawing;

		/// Bytes in the process's own memory: everything but what is on the GPU.
		[[nodiscard]] size_t cpu() const { return ground.total() + placement.total() + drawing.cpu(); }
	};

	/// Whether a thing holds the chunk: a hold of any kind but the camera's View.
	[[nodiscard]] bool heldByThing(const world::ChunkManager& chunks, world::ChunkCoordinate chunk);

	/// The loaded chunks a thing holds, the summary view's figure.
	[[nodiscard]] size_t heldChunkCount(const world::ChunkManager& chunks);

	struct ChunkMemorySources {
		const world::ChunkManager*		 chunks = nullptr;
		const assets::PlacementExecutor* placement = nullptr; ///< none: no chunk is placed
		std::function<ChunkDrawMemory(world::ChunkCoordinate)> drawing; ///< none: nothing is drawn
	};

	/// A row for every loaded chunk, in the chunk manager's order, and the bytes of the records placement keeps for
	/// chunks no longer loaded (they outlive the unloading).
	struct ChunkMemoryReport {
		std::vector<ChunkMemoryRow> rows;
		size_t						unloadedRecords = 0;
	};
	[[nodiscard]] ChunkMemoryReport chunkMemoryReport(const ChunkMemorySources& sources);

	/// What the process holds: its private bytes (Windows' PrivateUsage), and of them the bytes its heap has handed out
	/// and not had back, which leaves out what the heap keeps after a free. Either is none on a platform that doesn't
	/// report it yet.
	struct ProcessMemory {
		std::optional<uint64_t> privateBytes;
		std::optional<uint64_t> heapBytes;
	};
	[[nodiscard]] ProcessMemory processMemory();

	/// A figure of `process` that is none prints as null.
	[[nodiscard]] std::string chunkMemoryJson(const ChunkMemoryReport& report, const ProcessMemory& process);

} // namespace world_sim
