#pragma once

// AsyncChunkProcessor - Places a generated chunk's entities as a chunk job (world::ChunkJobs)
// Shared between GameLoadingScene (bulk initial loading) and GameScene (runtime streaming)
//
// A job only places: baking a chunk's meshes for drawing is a job of its own, queued when the chunk
// enters the camera's view (worldview::ViewBakes), so a chunk nothing draws is never baked.

#include "PlacementExecutor.h"

#include <assets/AssetRegistry.h>

#include <core/Vec2i64.h>
#include <cedar/utils/Log.h>
#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkJobs.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/RenderTiles.h>
#include <world/chunk/SurfaceField.h>
#include <world/chunk/TerrainPolygonQuery.h>
#include <world/chunk/TileBiomes.h>
#include <world/coordinates/Nanometers.h>

#include <algorithm>
#include <exception>
#include <memory>
#include <unordered_set>
#include <utility>
#include <vector>

namespace assets {

	/// What a placement job reads: the generated chunk itself, shared so it outlives an unload, and the land field's
	/// parameters as the game thread's tunables held them when the job was queued (SurfaceFieldTunables is the game
	/// thread's alone).
	struct PlacementInput {
		std::shared_ptr<const world::Chunk> chunk;
		world::SurfaceFieldParams			landParams;
	};

	/// The input for placing a generated chunk (game thread: it reads the tunables).
	inline PlacementInput placementInput(std::shared_ptr<const world::Chunk> chunk) {
		const world::SurfaceFieldParams landParams = world::SurfaceFieldTunables::get().params(chunk->worldSeed());
		return {.chunk = std::move(chunk), .landParams = landParams};
	}

	/// What placement reads of a generated chunk: its biomes and its neighbours', where water is, and the painted land.
	/// Built where it is used (a worker, a benchmark) and kept for as long as its context is.
	class PlacementReader {
	  public:
		explicit PlacementReader(const PlacementInput& input)
			: chunk(*input.chunk),
			  landParams(input.landParams),
			  water(chunk.terrainPolygons()),
			  land(chunk.renderTiles()),
			  landLattices(world::landWarpLattices(chunk.worldGrid(), landParams)),
			  placementContext{.coord = chunk.coordinate(), .worldSeed = chunk.worldSeed(), .grid = chunk.worldGrid()} {
			placementContext.getBiome = [this](uint16_t x, uint16_t y) {
				return chunk.getTile(x, y).primaryBiome;
			};
			placementContext.neighborBiome = [this](world::ChunkCoordinate neighbor, uint16_t x, uint16_t y) {
				return neighborBiomes(neighbor).at(x, y).primary;
			};
			// The rings are millimetres in the chunk's frame: the spot to the nanometre, then the nearest millimetre, as
			// Frame::millimeters takes a point
			placementContext.isWater = [this](glm::dvec2 metersFromCorner) {
				using world::nanometers::fromMeters;
				using world::nanometers::toMillimeters;
				return water.isInsideWater({toMillimeters(fromMeters(metersFromCorner.x)), toMillimeters(fromMeters(metersFromCorner.y))});
			};
			placementContext.landSurface = [this](glm::dvec2 metersFromCorner) {
				const world::WorldPoint point = world::WorldPoint::fromCorner(chunk.worldGrid(), chunk.coordinate(), metersFromCorner);
				return world::evaluateSurfaceField(land, chunk.renderTileAt(point), landParams, landLattices).surface;
			};
		}

		PlacementReader(const PlacementReader&) = delete;
		PlacementReader& operator=(const PlacementReader&) = delete;
		PlacementReader(PlacementReader&&) = delete;
		PlacementReader& operator=(PlacementReader&&) = delete;
		~PlacementReader() = default;

		[[nodiscard]] const ChunkPlacementContext& context() const { return placementContext; }

	  private:
		// Built on first use: a chunk with no relationships to test never asks
		const world::ChunkBiomes& neighborBiomes(world::ChunkCoordinate neighbor) {
			const auto found = std::ranges::find(neighbors, neighbor, &std::pair<world::ChunkCoordinate, world::ChunkBiomes>::first);
			return found != neighbors.end() ? found->second : neighbors.emplace_back(neighbor, chunk.neighborBiomes(neighbor)).second;
		}

		const world::Chunk&								 chunk;
		const world::SurfaceFieldParams					 landParams;
		const world::TerrainPolygonQuery				 water;
		const world::RenderTileView						 land;
		const world::LandWarpLattices					 landLattices;
		std::vector<std::pair<world::ChunkCoordinate, world::ChunkBiomes>> neighbors;
		ChunkPlacementContext							 placementContext;
	};

	/// Queues placement jobs for generated chunks and hands their results to the executor on the game thread, marking
	/// each chunk placed with the chunk manager as it does.
	class AsyncChunkProcessor {
	  public:
		/// Placement is rolled from each chunk's own world seed (Chunk::worldSeed), so a chunk is laid out the same
		/// whichever scene, and whichever load, places it. The jobs run on the manager's queue, and the processor follows
		/// the manager's changes from the chunks it holds now on.
		AsyncChunkProcessor(world::ChunkManager& chunkManager, PlacementExecutor& placement)
			: chunks(chunkManager),
			  jobs(chunkManager.jobs()),
			  executor(placement),
			  changes(chunkManager.subscribe()) {}

		AsyncChunkProcessor(const AsyncChunkProcessor&) = delete;
		AsyncChunkProcessor& operator=(const AsyncChunkProcessor&) = delete;
		AsyncChunkProcessor(AsyncChunkProcessor&&) = delete;
		AsyncChunkProcessor& operator=(AsyncChunkProcessor&&) = delete;

		/// Cancels the queued jobs and waits for the running ones, which read the executor; publishes none of them.
		~AsyncChunkProcessor() {
			for (auto& [coord, job] : pending) {
				if (!jobs.cancel(job)) {
					job.wait();
				}
			}
			for (auto& job : abandoned) {
				job.wait();
			}
		}

		/// Queue placement of a generated chunk not yet placed or being placed.
		void launchTask(std::shared_ptr<const world::Chunk> chunk, world::ChunkJobPriority priority) {
			const world::ChunkCoordinate coord = chunk->coordinate();
			if (executor.getChunkIndex(coord) != nullptr || chunksInProgress.contains(coord)) {
				return;
			}
			chunksInProgress.insert(coord);

			PlacementExecutor* placement = &executor;
			pending.emplace_back(
				coord,
				jobs.submit<AsyncChunkPlacementResult>(priority, [placement, input = placementInput(std::move(chunk))]() {
					const PlacementReader reader(input);
					return placement->computeChunkEntities(reader.context());
				})
			);
		}

		/// Follows the chunk manager's changes since the last call, in order: a chunk that unloaded has its placement
		/// cancelled and its placement data dropped, a chunk whose ground came ready is queued at the priority the
		/// manager gives it, and a chunk whose ground was rebuilt has its placement dropped and queued again. Then the placements that finished are published. Cancelling comes first, so a placement
		/// that finished for a chunk unloaded since is never published. A chunk whose placement failed is not tried
		/// again until it loads again.
		/// @return Number of placements published this call
		size_t update() {
			for (const world::ChunkChange& change : changes->take()) {
				const world::ChunkCoordinate coord = change.coordinate;
				if (change.kind == world::ChunkChangeKind::Unloaded) {
					cancel(coord);
					chunksInProgress.erase(coord);
					if (executor.getChunkIndex(coord) != nullptr) {
						executor.unloadChunk(coord);
						LOG_DEBUG(Engine, "Unloaded placement data for chunk %s", world::chunkText(coord).c_str());
					}
				} else if (change.kind == world::ChunkChangeKind::GroundRebuilt) {
					// Placement read the old ground: drop it and place the rebuilt chunk afresh.
					cancel(coord);
					chunksInProgress.erase(coord);
					if (executor.getChunkIndex(coord) != nullptr) {
						executor.unloadChunk(coord);
					}
					launchTask(chunks.sharedChunk(coord), chunks.priorityOf(coord));
				} else if (change.kind == world::ChunkChangeKind::GroundReady && chunks.groundReady(coord) &&
						   !chunksInProgress.contains(coord) && executor.getChunkIndex(coord) == nullptr) {
					launchTask(chunks.sharedChunk(coord), chunks.priorityOf(coord));
				}
			}
			return pollCompleted();
		}

		/// Drop a chunk's placement: a queued job never runs, a running one finishes unpublished.
		void cancel(world::ChunkCoordinate coord) {
			for (auto it = pending.begin(); it != pending.end(); ++it) {
				if (it->first != coord) {
					continue;
				}
				if (!jobs.cancel(it->second)) {
					abandoned.push_back(std::move(it->second));
				}
				pending.erase(it);
				chunksInProgress.erase(coord);
				return;
			}
		}

		/// Publish the placements that finished, without following the chunk manager's changes (non-blocking)
		/// @return Number of placements published this call
		size_t pollCompleted() {
			std::erase_if(abandoned, [](const world::ChunkJob<AsyncChunkPlacementResult>& job) { return job.done(); });
			size_t completed = 0;
			for (auto it = pending.begin(); it != pending.end();) {
				if (!it->second.done()) {
					++it;
					continue;
				}
				const world::ChunkCoordinate	  coord = it->first;
				world::ChunkJob<AsyncChunkPlacementResult> job = std::move(it->second);
				it = pending.erase(it);
				completed += publishFinished(coord, job) ? 1 : 0;
			}
			return completed;
		}

		/// Wait for every pending job and integrate its result (blocking)
		void waitAll() {
			auto waiting = std::exchange(pending, {});
			for (auto& [coord, job] : waiting) {
				job.wait();
				publishFinished(coord, job);
			}
		}

		/// Get number of jobs currently pending
		[[nodiscard]] size_t pendingCount() const { return pending.size(); }

		/// Check if there are any pending jobs
		[[nodiscard]] bool hasPending() const { return !pending.empty(); }

		/// Check if a chunk is currently being processed
		[[nodiscard]] bool isProcessing(world::ChunkCoordinate coord) const { return chunksInProgress.contains(coord); }

	  private:
		/// Publish a finished job taken off the pending list; a job that threw is logged and dropped.
		bool publishFinished(world::ChunkCoordinate coord, world::ChunkJob<AsyncChunkPlacementResult>& job) {
			try {
				publish(coord, job.take());
				return true;
			} catch (const std::exception& failure) {
				LOG_ERROR(Engine, "Placement of chunk %s failed: %s", world::chunkText(coord).c_str(), failure.what());
				return false;
			}
		}

		void publish(world::ChunkCoordinate coord, AsyncChunkPlacementResult result) {
			executor.storeChunkResult(std::move(result));
			chunks.markPlaced(coord);
			chunksInProgress.erase(coord);
		}

		world::ChunkManager&				 chunks;
		world::ChunkJobs&					 jobs;
		PlacementExecutor&					 executor;
		std::shared_ptr<world::ChunkChanges> changes;

		// In launch order, so results are handed over in the same order whatever the map's hash does
		std::vector<std::pair<world::ChunkCoordinate, world::ChunkJob<AsyncChunkPlacementResult>>> pending;
		std::unordered_set<world::ChunkCoordinate>										 chunksInProgress;
		// Cancelled after they started: waited for before the executor they read can go, never published
		std::vector<world::ChunkJob<AsyncChunkPlacementResult>> abandoned;
	};

} // namespace assets
