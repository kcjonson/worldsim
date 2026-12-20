#pragma once

// What happened to a loaded chunk, as the chunk manager reports it to each reader.

#include "world/chunk/ChunkCoordinate.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace world {

/// What happened to a chunk.
enum class ChunkChangeKind : uint8_t {
	GroundReady,   ///< Generated: getChunk hands it out from now on.
	GroundRebuilt, ///< Its ground was built again in place (ChunkManager::rebuildGround), its polygon version bumped.
	Placed,		   ///< Its placed entities were handed over (ChunkManager::markPlaced).
	Unloaded,	   ///< A generated chunk unloaded, placed or not; its ground and its placed state went with it.
};

struct ChunkChange {
	ChunkCoordinate coordinate;
	ChunkChangeKind kind = ChunkChangeKind::GroundReady;

	bool operator==(const ChunkChange&) const = default;
};

/// One reader's list of chunk changes: the chunk manager adds to it and the reader drains it.
class ChunkChanges {
  public:
	/// The changes since the last take, oldest first.
	[[nodiscard]] std::vector<ChunkChange> take() { return std::exchange(changes, {}); }

  private:
	friend class ChunkManager;
	std::vector<ChunkChange> changes;
};

} // namespace world
