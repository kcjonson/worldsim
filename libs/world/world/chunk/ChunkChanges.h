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
	GroundRebuilt, ///< Its ground was built again in place (ChunkManager::rebuildGround), its polygon version bumped. A chunk
				   ///< in view gets its view built again; a drawing cache rebuilds what it holds for it.
	Placed,		   ///< Its placed entities were handed over (ChunkManager::markPlaced).
	Unloaded,	   ///< A generated chunk unloaded, placed or not; its ground and its placed state went with it.
	/// The camera's View hold took it: it joined viewChunks(), and stays in view or in the camera's trail until ViewLeft.
	/// Its ground may not be ready yet. A drawing cache builds a chunk's draw data from here and keeps it until ViewLeft.
	ViewEntered,
	/// The View hold gave it back: it left the camera's trail, and drawing caches drop what they built for it. Comes before
	/// the chunk's Unloaded when nothing else holds it.
	ViewLeft,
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
