#pragma once

// AsyncChunkProcessor - Places a generated chunk's entities as a chunk job (world::ChunkJobs)
// Shared between GameLoadingScene (bulk initial loading) and GameScene (runtime streaming)
//
// Each job computes entity placement AND bakes the entities into world-space vertex
// arrays (the expensive part of static entity rendering). The render thread only
// uploads the finished arrays to the GPU, so chunks scrolling into view never stall
// the frame on a synchronous bake.

#include "PlacementExecutor.h"

#include <assets/AssetRegistry.h>

#include <assets/placement/BakedEntityMesh.h>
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

#include <array>
#include <exception>
#include <memory>
#include <optional>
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
			placementContext.neighborBiome = [this](int32_t columnSteps, int32_t rowSteps, uint16_t x, uint16_t y) {
				return neighborBiomes(columnSteps, rowSteps).at(x, y).primary;
			};
			// The rings are millimetres in the chunk's frame: the spot to the nanometre, then the nearest millimetre, as
			// Frame::millimeters takes a point
			placementContext.isWater = [this](glm::dvec2 metersInChunk) {
				using world::nanometers::fromMeters;
				using world::nanometers::toMillimeters;
				return water.isInsideWater({toMillimeters(fromMeters(metersInChunk.x)), toMillimeters(fromMeters(metersInChunk.y))});
			};
			// The render tiles are numbered by whole tiles on the sheet: the spot finds its tile in the chunk, and the
			// chunk's corner tile is added in integers
			placementContext.landSurface = [this](glm::dvec2 metersInChunk) {
				world::TilePoint at = world::tilePointOf(metersInChunk.x, metersInChunk.y);
				at.x += static_cast<int64_t>(chunk.coordinate().column()) * world::kChunkSize;
				at.y += static_cast<int64_t>(chunk.coordinate().row()) * world::kChunkSize;
				return world::evaluateSurfaceField(land, at, landParams, landLattices).surface;
			};
		}

		PlacementReader(const PlacementReader&) = delete;
		PlacementReader& operator=(const PlacementReader&) = delete;
		PlacementReader(PlacementReader&&) = delete;
		PlacementReader& operator=(PlacementReader&&) = delete;
		~PlacementReader() = default;

		[[nodiscard]] const ChunkPlacementContext& context() const { return placementContext; }

	  private:
		// Steps each in [-1, 1], numbered row by row from the south-west
		[[nodiscard]] static size_t neighborIndex(int32_t columnSteps, int32_t rowSteps) {
			return static_cast<size_t>((rowSteps + 1) * 3 + columnSteps + 1);
		}

		// A neighbour's tile biomes, picked as the neighbour picks its own (world::ChunkNeighborhood's numbering), from
		// the corner biomes the chunk's sample holds for it, built on first use
		const world::ChunkBiomes& neighborBiomes(int32_t columnSteps, int32_t rowSteps) {
			std::optional<world::ChunkBiomes>& biomes = neighbors[neighborIndex(columnSteps, rowSteps)];
			if (!biomes) {
				const world::ChunkSampleResult& sample = chunk.biomeData();
				const world::ChunkCoordinate	neighbor = chunk.worldGrid().marginNeighbor(chunk.coordinate(), columnSteps, rowSteps);
				biomes.emplace(
					chunk.worldGrid(),
					neighbor,
					columnSteps == 0 && rowSteps == 0 ? sample.cornerBiomes : sample.neighborCornerBiomes(columnSteps, rowSteps),
					chunk.worldSeed()
				);
			}
			return *biomes;
		}

		const world::Chunk&								 chunk;
		const world::SurfaceFieldParams					 landParams;
		const world::TerrainPolygonQuery				 water;
		const world::RenderTileView						 land;
		const world::LandWarpLattices					 landLattices;
		std::array<std::optional<world::ChunkBiomes>, 9> neighbors;
		ChunkPlacementContext							 placementContext;
	};

	/// Result of one placement job: placement plus the CPU-side entity mesh bake.
	struct ChunkTaskResult {
		AsyncChunkPlacementResult placement;
		assets::BakedChunkCPUData  bakedMesh;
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
				jobs.submit<ChunkTaskResult>(priority, [placement, input = placementInput(std::move(chunk))]() {
					const PlacementReader reader(input);
					ChunkTaskResult		  result{.placement = placement->computeChunkEntities(reader.context())};

					// Bake the entity meshes here on the worker: the entity list is
					// task-local and AssetRegistry::getTemplate is thread-safe, so the
					// render thread only has to upload the finished arrays.
					std::vector<const PlacedEntity*> entityPtrs;
					entityPtrs.reserve(result.placement.entities.size());
					for (const auto& entity : result.placement.entities) {
						entityPtrs.push_back(&entity);
					}
					result.bakedMesh = assets::bakeChunkEntities(entityPtrs, [](const PlacedEntity& entity) -> const cedar::TessellatedMesh* {
						if (assets::isGroundcoverDef(entity.defName)) {
							return nullptr; // groundcover renders via the instanced path, not baking
						}
						return AssetRegistry::Get().getTemplate(entity.templateId);
					});

					return result;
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
						LOG_DEBUG(Engine, "Unloaded placement data for chunk (%d, %d)", coord.column(), coord.row());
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
			std::erase_if(abandoned, [](const world::ChunkJob<ChunkTaskResult>& job) { return job.done(); });
			size_t completed = 0;
			for (auto it = pending.begin(); it != pending.end();) {
				if (!it->second.done()) {
					++it;
					continue;
				}
				const world::ChunkCoordinate	  coord = it->first;
				world::ChunkJob<ChunkTaskResult> job = std::move(it->second);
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

		/// Take baked entity meshes ready for GPU upload (call on render thread,
		/// hand each to EntityRenderer::uploadBakedChunk)
		[[nodiscard]] std::vector<std::pair<world::ChunkCoordinate, assets::BakedChunkCPUData>> takeReadyBakes() {
			return std::exchange(readyBakes, {});
		}

		/// Get number of jobs currently pending
		[[nodiscard]] size_t pendingCount() const { return pending.size(); }

		/// Check if there are any pending jobs
		[[nodiscard]] bool hasPending() const { return !pending.empty(); }

		/// Check if a chunk is currently being processed
		[[nodiscard]] bool isProcessing(world::ChunkCoordinate coord) const { return chunksInProgress.contains(coord); }

	  private:
		/// Publish a finished job taken off the pending list; a job that threw is logged and dropped.
		bool publishFinished(world::ChunkCoordinate coord, world::ChunkJob<ChunkTaskResult>& job) {
			try {
				publish(coord, job.take());
				return true;
			} catch (const std::exception& failure) {
				LOG_ERROR(Engine, "Placement of chunk (%d, %d) failed: %s", coord.column(), coord.row(), failure.what());
				return false;
			}
		}

		void publish(world::ChunkCoordinate coord, ChunkTaskResult result) {
			executor.storeChunkResult(std::move(result.placement));
			readyBakes.emplace_back(coord, std::move(result.bakedMesh));
			chunks.markPlaced(coord);
			chunksInProgress.erase(coord);
		}

		world::ChunkManager&				 chunks;
		world::ChunkJobs&					 jobs;
		PlacementExecutor&					 executor;
		std::shared_ptr<world::ChunkChanges> changes;

		// In launch order, so results are handed over in the same order whatever the map's hash does
		std::vector<std::pair<world::ChunkCoordinate, world::ChunkJob<ChunkTaskResult>>> pending;
		std::unordered_set<world::ChunkCoordinate>										 chunksInProgress;
		// Cancelled after they started: waited for before the executor they read can go, never published
		std::vector<world::ChunkJob<ChunkTaskResult>>							  abandoned;
		std::vector<std::pair<world::ChunkCoordinate, assets::BakedChunkCPUData>> readyBakes;
	};

} // namespace assets
