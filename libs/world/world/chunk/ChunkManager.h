#pragma once

// ChunkManager - Manages chunk loading, unloading, and caching.
// Chunks load around the camera and around simulation anchors (every active
// mover), and unload only when neither the camera nor any anchor holds them.

#include "world/chunk/Chunk.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkJobs.h"
#include "world/chunk/IWorldSampler.h"
#include "world/coordinates/WorldPoint.h"

#include <glm/vec2.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace world {

/// A simulation anchor: a mover and its own range in metres (its sight distance plus a buffer).
struct ChunkAnchor {
	WorldPoint position;
	float	   rangeMeters = 0.0F;
};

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

/// Manages chunk loading and caching around the camera and simulation anchors.
/// The camera loads chunks within loadRadius() chunks of its own and keeps them
/// within unloadRadius(). Each anchor loads every chunk within anchorLoadRange()
/// of its range and keeps every chunk within anchorKeepRange(). A chunk unloads
/// when nothing holds it: a chunk still generating is cancelled if its job has not
/// started, and dropped if it has, the job finishing into a chunk nobody keeps.
///
/// A loaded chunk is ready in two steps, and a reader asks for the one it needs: its ground is ready once it is
/// generated (groundReady), and it is placed once its placed entities are handed over (placed). Both end when it
/// unloads. Every change is reported to each reader's change list (subscribe), so nothing walks the loaded chunks to
/// find what changed.
class ChunkManager {
  public:
	/// Floors of an anchor's load and keep ranges: chunks hold the placement data read
	/// for remembered targets, so no anchor holds less than this.
	static constexpr float kMinAnchorLoadRangeMeters = 128.0F;
	static constexpr float kMinAnchorKeepRangeMeters = 256.0F;

	/// The camera's load radius while a landing loads, in chunks round the drop's.
	static constexpr int32_t kLandingLoadRadius = 1;

	/// The metres an anchor of range R loads (the larger of the floor and R) and keeps
	/// (the larger of the floor and 2R), so keep is never below load.
	[[nodiscard]] static float anchorLoadRange(float rangeMeters) { return std::max(kMinAnchorLoadRangeMeters, rangeMeters); }
	[[nodiscard]] static float anchorKeepRange(float rangeMeters) { return std::max(kMinAnchorKeepRangeMeters, 2.0F * rangeMeters); }

	/// Create a chunk manager with the given world sampler; its chunks lay the forest floor by
	/// `canopyCover` (none by default). Chunk work runs on `workerCount` workers.
	explicit ChunkManager(
		std::unique_ptr<IWorldSampler> worldSampler, grove::CanopyCover canopyCover = {}, size_t workerCount = ChunkJobs::defaultWorkerCount()
	);

	// Non-copyable
	ChunkManager(const ChunkManager&) = delete;
	ChunkManager& operator=(const ChunkManager&) = delete;

	// Movable by construction only: assigning over a manager would free its sampler while its workers run
	ChunkManager(ChunkManager&&) = default;
	ChunkManager& operator=(ChunkManager&&) = delete;

	~ChunkManager() = default;

	/// Load what the camera and the anchors reach, unload what none of them holds.
	/// Sampling and generation run as chunk jobs; a chunk is handed out by getChunk
	/// from the first update after its job finishes. Runs every frame; the anchors
	/// are reduced to the chunks they cover before any map lookup, so many anchors in
	/// one chunk cost one.
	/// @param cameraCenter The camera's centre
	/// @param anchors The simulation anchors (movers), each with its own range
	void update(WorldPoint cameraCenter, std::span<const ChunkAnchor> anchors = {});

	/// Block until every chunk still generating is generated.
	/// For tests and loading flows; gameplay uses incremental polling in update().
	void finishPendingGeneration();

	/// A generated chunk by coordinate (nullptr if it is not loaded or still generating)
	[[nodiscard]] const Chunk* getChunk(ChunkCoordinate coord) const;

	/// The same chunk, shared with a job that reads it after it may have unloaded.
	[[nodiscard]] std::shared_ptr<const Chunk> sharedChunk(ChunkCoordinate coord) const;

	/// Whether the chunk is loaded, generated or still generating.
	[[nodiscard]] bool isLoaded(ChunkCoordinate coord) const { return chunks.contains(coord) || generating.contains(coord); }

	/// Whether the chunk's ground is ready: it is generated, and getChunk hands it out.
	[[nodiscard]] bool groundReady(ChunkCoordinate coord) const { return chunks.contains(coord); }

	/// Whether the chunk's placed entities have been handed over (markPlaced) since it last loaded.
	[[nodiscard]] bool placed(ChunkCoordinate coord) const { return placedChunkSet.contains(coord); }

	/// The placed chunks, for a reader wired with them rather than with the manager.
	[[nodiscard]] const std::unordered_set<ChunkCoordinate>& placedChunks() const { return placedChunkSet; }

	/// Hand over a generated chunk's placed entities: it is placed from now until it unloads, and readers hear Placed.
	/// A chunk whose ground isn't ready, or that is placed already, is left as it is.
	void markPlaced(ChunkCoordinate coord);

	/// Build a generated chunk's ground again in place, on the calling thread, which bumps its polygon version; readers
	/// hear GroundRebuilt. The one way a loaded chunk's ground changes; nothing in play rebuilds ground yet, and no
	/// placement job may be reading the chunk while it runs.
	void rebuildGround(ChunkCoordinate coord);

	/// A new reader's change list. It starts with the chunks as they stand, GroundReady for each generated chunk and
	/// then Placed for each placed one, both in chunk order, and from then on gets every change as it happens. The
	/// reader owns the list; the manager stops adding to it once the reader lets it go.
	[[nodiscard]] std::shared_ptr<ChunkChanges> subscribe();

	/// The generated chunks, sorted by (sheet, row, column) so every caller sees one
	/// order whatever the map's hash does
	[[nodiscard]] std::vector<const Chunk*> getLoadedChunks() const;

	/// The generated chunks a box touches, edges included: its low corner and its size in metres, row by row
	[[nodiscard]] std::vector<const Chunk*> getVisibleChunks(WorldPoint low, glm::dvec2 sizeMeters) const;

	/// The number of loaded chunks, generated or still generating
	[[nodiscard]] size_t loadedChunkCount() const { return chunks.size() + generating.size(); }

	/// The number of loaded chunks whose generation has finished
	[[nodiscard]] size_t generatedChunkCount() const { return chunks.size(); }

	/// The seed the world sampler generates from
	[[nodiscard]] uint64_t worldSeed() const { return sampler->getWorldSeed(); }

	/// The camera's chunk as of the last update
	[[nodiscard]] ChunkCoordinate centerChunk() const { return cameraChunk; }

	/// The queue every chunk job runs on: generation here, placement beside it.
	[[nodiscard]] ChunkJobs& jobs() { return *jobQueue; }

	/// A chunk's job priority: View inside the camera's load square, Hold outside it.
	[[nodiscard]] ChunkJobPriority priorityOf(ChunkCoordinate coord) const;

	/// Camera radii, in chunks (Chebyshev). Anchor ranges are in world metres,
	/// measured per axis from the anchor to the chunk's square.
	void setLoadRadius(int32_t radius) { cameraLoadRadius = radius; }
	void setUnloadRadius(int32_t radius) { cameraUnloadRadius = radius; }
	[[nodiscard]] int32_t loadRadius() const { return cameraLoadRadius; }
	[[nodiscard]] int32_t unloadRadius() const { return cameraUnloadRadius; }

	/// Which chunks within the camera's load radius the camera loads; unset, all of them. The game
	/// loads only those that can show (player-visibility.md 3.9). Anchors load theirs regardless, and
	/// a chunk already loaded is kept as before.
	void setCameraLoads(std::function<bool(ChunkCoordinate)> loads) { cameraLoads = std::move(loads); }

  private:
	std::unique_ptr<IWorldSampler>								sampler;
	grove::CanopyCover											canopyCover;
	std::unordered_map<ChunkCoordinate, std::shared_ptr<Chunk>> chunks;
	ChunkCoordinate												cameraChunk;

	// Default 2 chunks in each direction = 5x5 grid
	int32_t cameraLoadRadius = 2;

	// Larger than the load radius so a camera pacing a chunk border doesn't thrash
	int32_t cameraUnloadRadius = 4;

	std::function<bool(ChunkCoordinate)> cameraLoads;

	/// Chunks the anchors load and keep this update, sorted and unique. Members so
	/// the per-frame reduction reuses its storage.
	std::vector<ChunkCoordinate> anchorLoadChunks;
	std::vector<ChunkCoordinate> anchorKeepChunks;

	/// A chunk being sampled and generated: the job makes the chunk.
	struct Generation {
		ChunkJob<std::shared_ptr<Chunk>>	  job;
		std::chrono::steady_clock::time_point requested;
	};

	/// Chunks loaded and not yet generated; each moves to `chunks` when its job is done.
	std::unordered_map<ChunkCoordinate, Generation> generating;

	/// The generated chunks whose placed entities are handed over.
	std::unordered_set<ChunkCoordinate> placedChunkSet;

	/// Every reader's change list, dropped once its reader has let it go.
	std::vector<std::weak_ptr<ChunkChanges>> readers;

	/// Add a change to every reader's list
	void report(ChunkCoordinate coord, ChunkChangeKind kind);

	/// Last, so it is destroyed first: its workers are joined before the sampler they read goes.
	std::unique_ptr<ChunkJobs> jobQueue;

	/// Queue a single chunk's sampling and generation
	void loadChunk(ChunkCoordinate coord, ChunkJobPriority priority);

	/// Hand out the chunks whose generation finished; a job that threw is logged and its chunk dropped
	void pollGeneratedChunks();

	/// Reduce the anchors to anchorLoadChunks and anchorKeepChunks
	void gatherAnchorChunks(const WorldGrid& grid, std::span<const ChunkAnchor> anchors);

	/// Whether the camera or an anchor still holds the chunk
	[[nodiscard]] bool held(const WorldGrid& grid, ChunkCoordinate coord) const;

	/// Unload chunks neither the camera nor an anchor holds, cancelling or dropping their generation
	void unloadUnheldChunks();
};

}  // namespace world
