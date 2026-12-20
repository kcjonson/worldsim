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

	/// Queues placement jobs for generated chunks and hands their results to the executor on the game thread.
	class AsyncChunkProcessor {
	  public:
		/// Placement is rolled from each chunk's own world seed (Chunk::worldSeed), so a chunk is laid out the same
		/// whichever scene, and whichever load, places it.
		/// @param jobs The queue the jobs run on (the chunk manager's)
		/// @param executor PlacementExecutor for entity computation
		/// @param processedChunks Set to track which chunks have been processed
		AsyncChunkProcessor(world::ChunkJobs& jobs, PlacementExecutor& executor, std::unordered_set<world::ChunkCoordinate>& processedChunks)
			: m_jobs(jobs),
			  m_executor(executor),
			  m_processedChunks(processedChunks) {}

		AsyncChunkProcessor(const AsyncChunkProcessor&) = delete;
		AsyncChunkProcessor& operator=(const AsyncChunkProcessor&) = delete;
		AsyncChunkProcessor(AsyncChunkProcessor&&) = delete;
		AsyncChunkProcessor& operator=(AsyncChunkProcessor&&) = delete;

		/// Cancels the queued jobs and waits for the running ones, which read the executor; publishes none of them.
		~AsyncChunkProcessor() {
			for (auto& [coord, job] : m_pending) {
				if (!m_jobs.cancel(job)) {
					job.wait();
				}
			}
			for (auto& job : m_abandoned) {
				job.wait();
			}
		}

		/// Queue placement of a generated chunk not yet placed or being placed.
		void launchTask(std::shared_ptr<const world::Chunk> chunk, world::ChunkJobPriority priority) {
			const world::ChunkCoordinate coord = chunk->coordinate();
			if (m_executor.getChunkIndex(coord) != nullptr || m_chunksInProgress.contains(coord)) {
				return;
			}
			m_chunksInProgress.insert(coord);

			PlacementExecutor* executor = &m_executor;
			m_pending.emplace_back(
				coord,
				m_jobs.submit<ChunkTaskResult>(priority, [executor, input = placementInput(std::move(chunk))]() {
					const PlacementReader reader(input);
					ChunkTaskResult		  result{.placement = executor->computeChunkEntities(reader.context())};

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

		/// Follows the chunk manager: cancels the placement of every chunk it no longer has, and queues every generated
		/// chunk not yet placed, at the priority the manager gives it.
		void update(const world::ChunkManager& chunks) {
			for (size_t i = m_pending.size(); i-- > 0;) {
				if (!chunks.isLoaded(m_pending[i].first)) {
					cancel(m_pending[i].first);
				}
			}
			for (const world::Chunk* chunk : chunks.getLoadedChunks()) {
				const world::ChunkCoordinate coord = chunk->coordinate();
				if (!m_chunksInProgress.contains(coord) && m_executor.getChunkIndex(coord) == nullptr) {
					launchTask(chunks.sharedChunk(coord), chunks.priorityOf(coord));
				}
			}
		}

		/// Drop a chunk's placement: a queued job never runs, a running one finishes unpublished.
		void cancel(world::ChunkCoordinate coord) {
			for (auto it = m_pending.begin(); it != m_pending.end(); ++it) {
				if (it->first != coord) {
					continue;
				}
				if (!m_jobs.cancel(it->second)) {
					m_abandoned.push_back(std::move(it->second));
				}
				m_pending.erase(it);
				m_chunksInProgress.erase(coord);
				return;
			}
		}

		/// Poll for completed jobs and integrate results (non-blocking)
		/// @return Number of jobs completed this call
		size_t pollCompleted() {
			std::erase_if(m_abandoned, [](const world::ChunkJob<ChunkTaskResult>& job) { return job.done(); });
			size_t completed = 0;
			for (auto it = m_pending.begin(); it != m_pending.end();) {
				if (it->second.done()) {
					publish(it->first, it->second.take());
					it = m_pending.erase(it);
					++completed;
				} else {
					++it;
				}
			}
			return completed;
		}

		/// Wait for every pending job and integrate its result (blocking)
		void waitAll() {
			for (auto& [coord, job] : m_pending) {
				job.wait();
				publish(coord, job.take());
			}
			m_pending.clear();
		}

		/// Take baked entity meshes ready for GPU upload (call on render thread,
		/// hand each to EntityRenderer::uploadBakedChunk)
		[[nodiscard]] std::vector<std::pair<world::ChunkCoordinate, assets::BakedChunkCPUData>> takeReadyBakes() {
			return std::exchange(m_readyBakes, {});
		}

		/// Get number of jobs currently pending
		[[nodiscard]] size_t pendingCount() const { return m_pending.size(); }

		/// Check if there are any pending jobs
		[[nodiscard]] bool hasPending() const { return !m_pending.empty(); }

		/// Check if a chunk is currently being processed
		[[nodiscard]] bool isProcessing(world::ChunkCoordinate coord) const { return m_chunksInProgress.contains(coord); }

	  private:
		void publish(world::ChunkCoordinate coord, ChunkTaskResult result) {
			m_executor.storeChunkResult(std::move(result.placement));
			m_readyBakes.emplace_back(coord, std::move(result.bakedMesh));
			m_processedChunks.insert(coord);
			m_chunksInProgress.erase(coord);
		}

		world::ChunkJobs&							m_jobs;
		PlacementExecutor&							m_executor;
		std::unordered_set<world::ChunkCoordinate>& m_processedChunks;

		// In launch order, so results are handed over in the same order whatever the map's hash does
		std::vector<std::pair<world::ChunkCoordinate, world::ChunkJob<ChunkTaskResult>>> m_pending;
		std::unordered_set<world::ChunkCoordinate>										 m_chunksInProgress;
		// Cancelled after they started: waited for before the executor they read can go, never published
		std::vector<world::ChunkJob<ChunkTaskResult>>							  m_abandoned;
		std::vector<std::pair<world::ChunkCoordinate, assets::BakedChunkCPUData>> m_readyBakes;
	};

} // namespace assets
