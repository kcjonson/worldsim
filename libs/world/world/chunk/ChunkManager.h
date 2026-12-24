#pragma once

// ChunkManager - Manages chunk loading, unloading, and caching.
// A chunk loads while anything holds it and unloads when nothing does
// (docs/technical/world-coordinates.md section 9).

#include "world/chunk/Chunk.h"
#include "world/chunk/ChunkChanges.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkHold.h"
#include "world/chunk/ChunkJobs.h"
#include "world/chunk/IWorldSampler.h"
#include "world/coordinates/WorldPoint.h"

#include <glm/vec2.hpp>

#include <array>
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

/// Manages chunk loading and caching by counted holds. Each holder takes chunks with hold() and gives them back with
/// release(), and a chunk keeps a count per kind of holder. A chunk loads when its first hold arrives and unloads when
/// its last goes, decided there and then: a chunk still generating is cancelled if its job has not started, and dropped
/// if it has, the job finishing into a chunk nobody keeps. The camera is the View kind: it holds the chunks its view
/// touches and loadRadius() more on each side, those that can show, and keeps them until they are more than
/// unloadRadius() chunks past the view.
///
/// A loaded chunk is ready in two steps, and a reader asks for the one it needs: its ground is ready once it is
/// generated (groundReady), and it is placed once its placed entities are handed over (placed). Both end when it
/// unloads. Every change is reported to each reader's change list (subscribe), so nothing walks the loaded chunks to
/// find what changed.
///
/// A chunk the View hold has gets its view (Chunk::view: the ground macro and the distance field, which only drawing
/// reads) built on a chunk job once its ground is ready, and loses it when the View hold gives it back.
class ChunkManager {
  public:
	/// The camera's load radius while a landing loads, in chunks round the drop's.
	static constexpr int32_t kLandingLoadRadius = 1;

	/// A chunk's work that throws (its generation, its view, a drawing's bake) is tried this many times in all, waiting
	/// retryWaitFrames(attempts made) before each new try: 30 frames after the first failure, 60 after the second, so
	/// work that keeps throwing never fills the queue.
	static constexpr int32_t kRetryAttempts = 3;
	[[nodiscard]] static constexpr int32_t retryWaitFrames(int32_t attemptsMade) { return 30 << (attemptsMade - 1); }

	/// Create a chunk manager with the given world sampler; its chunks lay the forest floor by
	/// `canopyCover` (none by default). Chunk work runs on `workerCount` workers.
	explicit ChunkManager(
		std::unique_ptr<IWorldSampler> worldSampler, grove::CanopyCover canopyCover = {}, size_t workerCount = ChunkJobs::defaultWorkerCount()
	);

	// Non-copyable
	ChunkManager(const ChunkManager&) = delete;
	ChunkManager& operator=(const ChunkManager&) = delete;

	// Not movable: a world's hold registry keeps a pointer to its manager
	ChunkManager(ChunkManager&&) = delete;
	ChunkManager& operator=(ChunkManager&&) = delete;

	~ChunkManager() = default;

	/// Hand out the chunks whose generation finished, try again a failed one whose wait is over, move the camera's
	/// View hold to the view centred on `cameraCenter`, `viewSizeMeters` wide and high (none, the camera's chunk
	/// alone), and hand out the views built. Runs every frame and costs the view's square, not the chunks held: the
	/// View hold lays its square and gives back its trail only when the square moves, with the camera's chunk, its
	/// zoom, or the window's size.
	void update(WorldPoint cameraCenter, glm::dvec2 viewSizeMeters = glm::dvec2(0.0));

	/// Take a hold of `kind` on each chunk, loading a chunk whose first hold this is. A chunk's record exists from its
	/// first hold, before its ground. Not for View, which is the camera's own.
	void hold(HoldKind kind, std::span<const ChunkCoordinate> coordinates);

	/// Give back a hold of `kind` taken on each chunk, unloading a chunk whose last hold this was.
	void release(HoldKind kind, std::span<const ChunkCoordinate> coordinates);

	/// Whether a holder of `kind` holds the chunk. heldBy(coord, Mover) is the nav mesh's question.
	[[nodiscard]] bool heldBy(ChunkCoordinate coordinate, HoldKind kind) const { return holdCount(coordinate, kind) > 0; }

	/// How many holds of `kind` the chunk has.
	[[nodiscard]] uint32_t holdCount(ChunkCoordinate coordinate, HoldKind kind) const;

	/// Whether anything holds the chunk.
	[[nodiscard]] bool held(ChunkCoordinate coordinate) const { return holdRecords.contains(coordinate); }

	/// The number of chunks anything holds, loaded or not yet.
	[[nodiscard]] size_t heldChunkCount() const { return holdRecords.size(); }

	/// What is in view: the chunks of the camera's square (every chunk its view touches, and loadRadius() more on
	/// each side) that its View hold has, row by row. The one answer for everything that asks what the camera loads or
	/// draws: the ground pass draws these.
	[[nodiscard]] const std::vector<ChunkCoordinate>& viewChunks() const { return inView; }

	/// Block until every chunk still generating is generated, a failed one tried again at once until it is made or
	/// its last attempt fails, and every view the View hold's chunks wait for is built. For tests and loading flows;
	/// gameplay uses incremental polling in update().
	void finishPendingGeneration();

	/// Whether a view is being built or waiting to be tried again. A loading flow waits for none, so the first frame
	/// draws every chunk in view whose ground is ready.
	[[nodiscard]] bool viewsBuilding() const { return !viewBuilds.empty() || !viewRetries.empty(); }

	/// How many views have been built and handed to their chunks since the manager was made.
	[[nodiscard]] uint64_t viewsBuilt() const { return builtViewCount; }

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

	/// Build a generated chunk's ground again, on the calling thread, as a new chunk that replaces it with its versions
	/// bumped; a placement job still reading the old one reads it whole. The chunk is no longer placed, and readers hear
	/// GroundRebuilt. A chunk in view keeps drawing its old view until the rebuilt one lands. The one way a loaded
	/// chunk's ground changes; nothing in play rebuilds ground yet.
	/// It samples and generates on the main thread, against section 9: its first caller in play must route it through ChunkJobs.
	void rebuildGround(ChunkCoordinate coord);

	/// A new reader's change list. It starts with the chunks as they stand, GroundReady for each generated chunk, then
	/// Placed for each placed one, then ViewEntered for each the View hold has, each in chunk order, and from then on
	/// gets every change as it happens. The reader owns the list; the manager stops adding to it once the reader lets it
	/// go.
	[[nodiscard]] std::shared_ptr<ChunkChanges> subscribe();

	/// The generated chunks, in chunk order (north to south, then west to east) so every caller sees one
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

	/// A chunk's job priority: View inside the camera's square, Hold outside it.
	[[nodiscard]] ChunkJobPriority priorityOf(ChunkCoordinate coord) const;

	/// Camera radii, in chunks past the view on each side; a change applies at the next update, which asserts the unload
	/// radius is at least the load radius, or the square's own edge would be given back and taken again every frame.
	void setLoadRadius(int32_t radius) {
		cameraLoadRadius = radius;
		viewSquareStale = true;
	}
	void setUnloadRadius(int32_t radius) {
		cameraUnloadRadius = radius;
		viewSquareStale = true;
	}
	[[nodiscard]] int32_t loadRadius() const { return cameraLoadRadius; }
	[[nodiscard]] int32_t unloadRadius() const { return cameraUnloadRadius; }

	/// Which chunks of the camera's square the View hold takes; unset, all of them. The game takes only those
	/// that can show (player-visibility.md 3.9). Other holders load theirs regardless, and a chunk the View hold has is
	/// kept until it leaves the trail.
	void setCameraLoads(std::function<bool(ChunkCoordinate)> loads) { cameraLoads = std::move(loads); }

  private:
	std::unique_ptr<IWorldSampler>								sampler;
	grove::CanopyCover											canopyCover;
	std::unordered_map<ChunkCoordinate, std::shared_ptr<Chunk>> chunks;
	ChunkCoordinate												cameraChunk;

	// Chunks past the view on each side: 2 with no view size is a 5x5 square
	int32_t cameraLoadRadius = 2;

	// Larger than the load radius so a camera pacing a chunk border doesn't thrash
	int32_t cameraUnloadRadius = 4;

	/// A generation that threw, waiting to be tried again: the attempts made so far, and the frames left to wait.
	struct GenerationRetry {
		int32_t attempts = 0;
		int32_t framesLeft = 0;
	};

	/// Held chunks whose generation threw, each waiting for its next attempt; a chunk past its last is not here.
	std::unordered_map<ChunkCoordinate, GenerationRetry> generationRetries;

	std::function<bool(ChunkCoordinate)> cameraLoads;

	/// A held chunk's holds, by kind, and their total.
	struct HoldRecord {
		std::array<uint32_t, kHoldKindCount> counts{};
		uint32_t							 total = 0;
	};

	/// Every held chunk's record, loaded or not yet; a chunk without one is not loaded.
	std::unordered_map<ChunkCoordinate, HoldRecord> holdRecords;

	/// The camera's square as a span round its chunk, and its chunks row by row, as of the last update that laid it.
	ChunkSpan					 viewSpan;
	std::vector<ChunkCoordinate> viewSquare;
	/// Every chunk the View hold has: the square's chunks that could show, and the trail they leave.
	std::vector<ChunkCoordinate> viewHeld;
	/// The square's chunks the View hold has (viewChunks).
	std::vector<ChunkCoordinate> inView;
	/// The square's chunks the View hold lacks, asked of the filter again each frame; a still camera's update walks
	/// only these, the edge chunks the filter refused.
	std::vector<ChunkCoordinate> viewWaiting;
	/// Set until the first update, and when a radius changes, so the next update lays the square and the trail again
	/// even if the span is the same.
	bool viewSquareStale = true;

	/// A chunk being sampled and generated: the job makes the chunk.
	struct Generation {
		ChunkJob<std::shared_ptr<Chunk>>	  job;
		std::chrono::steady_clock::time_point requested;
		int32_t								  attempts = 1; // this one included
	};

	/// Chunks loaded and not yet generated; each moves to `chunks` when its job is done.
	std::unordered_map<ChunkCoordinate, Generation> generating;

	/// A chunk's view being built from the chunk the job reads, which must still be the one loaded when it is done.
	struct ViewBuild {
		ChunkJob<std::shared_ptr<const ChunkView>> job;
		std::shared_ptr<Chunk>					   chunk;
		int32_t									   attempts = 1; // this one included
	};

	/// The views being built, one for each chunk the View hold has whose ground is ready and whose view isn't yet.
	std::unordered_map<ChunkCoordinate, ViewBuild> viewBuilds;
	/// Chunks in view whose view build threw, each waiting for its next attempt, on generation's schedule.
	std::unordered_map<ChunkCoordinate, GenerationRetry> viewRetries;
	/// Where each loaded chunk's first generation job sorted, so its view job sorts beside it, not behind every
	/// generation queued since.
	std::unordered_map<ChunkCoordinate, ChunkJobs::Clock::time_point> groundOrder;
	uint64_t									   builtViewCount = 0;

	/// The generated chunks whose placed entities are handed over.
	std::unordered_set<ChunkCoordinate> placedChunkSet;

	/// Every reader's change list, dropped once its reader has let it go.
	std::vector<std::weak_ptr<ChunkChanges>> readers;

	/// Add a change to every reader's list
	void report(ChunkCoordinate coord, ChunkChangeKind kind);

	/// Report one pass's changes in chunk order, not the hash order the pass found them in, so every reader
	/// sees the same order on every compiler.
	void reportInOrder(std::vector<ChunkCoordinate>& coords, ChunkChangeKind kind);

	/// Last, so it is destroyed first: its workers are joined before the sampler they read goes.
	std::unique_ptr<ChunkJobs> jobQueue;

	/// Queue a single chunk's sampling and generation, its `attempt`th
	void loadChunk(ChunkCoordinate coord, ChunkJobPriority priority, int32_t attempt = 1);

	/// Hand out the chunks whose generation finished; a job that threw is logged and tried again (retryGeneration)
	void pollGeneratedChunks();

	/// Queue a held chunk whose generation threw for another attempt after a wait that doubles with each, or give up on
	/// it after the last: it stays held and unloaded, logged, until every hold goes, and a hold after that tries
	/// afresh. Readers waiting on its ground wait that long.
	void retryGeneration(ChunkCoordinate coord, int32_t attemptsMade);

	/// Count down the waiting retries and queue those whose wait is over; with `now` set, every one at once.
	void startDueRetries(bool now);

	/// Move the View hold with the camera: lay its square and give back its trail when the square moved, take the
	/// square's chunks that can show, and list what is in view.
	void moveViewHold(WorldPoint center, glm::dvec2 viewSizeMeters);

	/// Queue a generated chunk's view, its `attempt`th, replacing one queued for it already; a chunk still generating is
	/// left for its GroundReady.
	void buildView(ChunkCoordinate coordinate, int32_t attempt = 1);

	/// Count down the view builds waiting to be tried again and queue those due; with `now` set, every one at once.
	void startDueViewRetries(bool now);

	/// Cancel a chunk's view build and drop the view it has.
	void dropView(ChunkCoordinate coordinate);

	/// Hand each built view to its chunk.
	void pollViewBuilds();

	void holdChunks(HoldKind kind, std::span<const ChunkCoordinate> coordinates);
	void releaseChunks(HoldKind kind, std::span<const ChunkCoordinate> coordinates);

	/// Unload a chunk nothing holds now, cancelling or dropping its generation; a generated one joins `unloaded`.
	void unload(ChunkCoordinate coordinate, std::vector<ChunkCoordinate>& unloaded);
};

} // namespace world
