#pragma once

// The JSON of `/api/state?what=chunks`: every chunk that is made with the kinds of holder it has and what it holds in bytes by part,
// the totals (with the chunks things hold and their bytes, overall and by kind), and the process's private bytes
// beside them, read on demand (world-coordinates.md section 9, what a hold costs).

#include "scenes/game/dev/ChunkDrawMemory.h"

#include <assets/placement/PlacementExecutor.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/HoldKind.h>
#include <world/globe/GroundKeeper.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	/// One made chunk's row. One not yet placed has no index.
	struct ChunkMemoryRow {
		world::ChunkCoordinate				  chunk;
		std::string							  biome; ///< at its middle
		bool								  placed = false;
		bool								  held = false; ///< a hold of any kind but the camera's View
		size_t								  placedEntities = 0;
		std::array<bool, world::kHoldKindCount> holds{}; ///< whether a holder of each kind has it, by HoldKind
		size_t								  ground = 0;
		assets::PlacementExecutor::PlacedChunkMemory placement;
		ChunkDrawMemory						  drawing;

		/// Bytes in the process's own memory: everything but what is on the GPU.
		[[nodiscard]] size_t cpu() const { return ground + placement.total() + drawing.cpu(); }
	};

	/// The made chunks a thing holds, the summary view's figure.
	[[nodiscard]] size_t thingHeldChunkCount(const world::globe::GroundKeeper& ground);

	struct ChunkMemorySources {
		const world::globe::GroundKeeper* ground = nullptr;
		const assets::PlacementExecutor* placement = nullptr; ///< none: no chunk is placed
		std::function<ChunkDrawMemory(world::ChunkCoordinate)> drawing; ///< none: nothing is drawn
	};

	/// A row for every made chunk, in the order of their names, and the bytes of the records placement keeps for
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
