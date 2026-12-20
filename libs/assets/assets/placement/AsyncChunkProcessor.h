#pragma once

// AsyncChunkProcessor - Manages async entity placement tasks
// Shared between GameLoadingScene (bulk initial loading) and GameScene (runtime streaming)
//
// Each worker task computes entity placement AND bakes the entities into
// world-space vertex arrays (the expensive part of static entity rendering).
// The render thread only uploads the finished arrays to the GPU, so chunks
// scrolling into view never stall the frame on a synchronous bake.

#include "PlacementExecutor.h"

#include <assets/AssetRegistry.h>

#include <assets/placement/BakedEntityMesh.h>
#include <core/Vec2i64.h>
#include <cedar/utils/Log.h>
#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/RenderTiles.h>
#include <world/chunk/SurfaceField.h>
#include <world/chunk/TerrainPolygonQuery.h>
#include <world/chunk/TileBiomes.h>
#include <world/coordinates/Nanometers.h>

#include <array>
#include <chrono>
#include <future>
#include <memory>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

namespace assets {

	/// The corner biomes of a chunk and its eight neighbours, as each would sample its own, from the chunk's sample.
	struct NeighborhoodCorners {
		/// Index (rowSteps + 1) * 3 + columnSteps + 1, steps each in [-1, 1]; NW, NE, SW, SE.
		std::array<std::array<world::BiomeWeights, 4>, 9> corners{};

		[[nodiscard]] static size_t indexOf(int32_t columnSteps, int32_t rowSteps) {
			return static_cast<size_t>((rowSteps + 1) * 3 + columnSteps + 1);
		}
	};

	/// Snapshot of chunk data for thread-safe async processing, so async tasks
	/// don't access the Chunk (it may unload first): the seed of the world the
	/// chunk belongs to, which placement is rolled from; biomes by tile; the render
	/// tiles and parameters the land field reads (SurfaceField, D16), the
	/// parameters as the game thread's tunables hold them; the terrain polygons
	/// that say where water is (D1), shared rather than copied; the sheet the
	/// chunk is laid on; and the corner biomes of the chunk's 3x3 neighbourhood,
	/// from which a neighbour's tiles are picked as that neighbour picks them.
	struct ChunkDataSnapshot {
		world::ChunkCoordinate							   coord;
		world::WorldGrid								   grid = world::WorldGrid::active();
		uint64_t										   worldSeed = 0;
		std::vector<world::Biome>						   biomes;
		NeighborhoodCorners								   neighborhood;
		std::vector<world::TileRenderData>				   renderTiles;
		world::SurfaceFieldParams						   landParams;
		std::shared_ptr<const world::ChunkTerrainPolygons> terrainPolygons;
	};

	/// Capture chunk data for thread-safe async processing (game thread).
	inline ChunkDataSnapshot captureChunkData(const world::Chunk* chunk) {
		ChunkDataSnapshot snapshot;
		snapshot.coord = chunk->coordinate();
		snapshot.grid = chunk->worldGrid();
		snapshot.worldSeed = chunk->worldSeed();

		const size_t tileCount = world::kChunkSize * world::kChunkSize;
		snapshot.biomes.reserve(tileCount);

		for (uint16_t y = 0; y < world::kChunkSize; ++y) {
			for (uint16_t x = 0; x < world::kChunkSize; ++x) {
				snapshot.biomes.push_back(chunk->getTile(x, y).primaryBiome);
			}
		}

		const world::TileRenderData* renderTiles = chunk->renderData();
		snapshot.renderTiles.assign(renderTiles, renderTiles + static_cast<size_t>(world::kRenderTilesSide) * world::kRenderTilesSide);
		snapshot.landParams = world::SurfaceFieldTunables::get().params(snapshot.worldSeed);
		snapshot.terrainPolygons = chunk->sharedTerrainPolygons();
		for (int32_t rowSteps = -1; rowSteps <= 1; ++rowSteps) {
			for (int32_t columnSteps = -1; columnSteps <= 1; ++columnSteps) {
				snapshot.neighborhood.corners[NeighborhoodCorners::indexOf(columnSteps, rowSteps)] =
					columnSteps == 0 && rowSteps == 0 ? chunk->biomeData().cornerBiomes
													  : chunk->biomeData().neighborCornerBiomes(columnSteps, rowSteps);
			}
		}
		return snapshot;
	}

	/// What placement reads of a captured chunk: its biomes and its neighbours', where water is, and the
	/// painted land. Built where it is used (a worker, a benchmark) and kept for as long as its context is.
	class SnapshotPlacement {
	  public:
		explicit SnapshotPlacement(const ChunkDataSnapshot& captured)
			: data(captured),
			  water(*captured.terrainPolygons),
			  land(world::chunkRenderTiles(captured.coord, captured.renderTiles)),
			  landLattices(world::landWarpLattices(captured.grid, captured.landParams)) {
			placementContext.coord = data.coord;
			placementContext.grid = data.grid;
			placementContext.worldSeed = data.worldSeed;
			placementContext.getBiome = [this](uint16_t x, uint16_t y) {
				return data.biomes[y * world::kChunkSize + x];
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
				at.x += static_cast<int64_t>(data.coord.column()) * world::kChunkSize;
				at.y += static_cast<int64_t>(data.coord.row()) * world::kChunkSize;
				return world::evaluateSurfaceField(land, at, data.landParams, landLattices).surface;
			};
		}

		SnapshotPlacement(const SnapshotPlacement&) = delete;
		SnapshotPlacement& operator=(const SnapshotPlacement&) = delete;
		SnapshotPlacement(SnapshotPlacement&&) = delete;
		SnapshotPlacement& operator=(SnapshotPlacement&&) = delete;
		~SnapshotPlacement() = default;

		[[nodiscard]] const ChunkPlacementContext& context() const { return placementContext; }

	  private:
		// A neighbour's tile biomes, picked as the neighbour picks its own (world::ChunkNeighborhood's numbering), built
		// on first use
		const world::ChunkBiomes& neighborBiomes(int32_t columnSteps, int32_t rowSteps) {
			std::optional<world::ChunkBiomes>& biomes = neighbors[NeighborhoodCorners::indexOf(columnSteps, rowSteps)];
			if (!biomes) {
				const world::ChunkCoordinate chunk(data.coord.sheet(), data.coord.column() + columnSteps, data.coord.row() + rowSteps);
				biomes.emplace(data.grid, chunk, data.neighborhood.corners[NeighborhoodCorners::indexOf(columnSteps, rowSteps)], data.worldSeed);
			}
			return *biomes;
		}

		const ChunkDataSnapshot&						 data;
		const world::TerrainPolygonQuery				 water;
		const world::RenderTileView						 land;
		const world::LandWarpLattices					 landLattices;
		std::array<std::optional<world::ChunkBiomes>, 9> neighbors;
		ChunkPlacementContext							 placementContext;
	};

	/// Result of one worker task: placement plus the CPU-side entity mesh bake.
	struct ChunkTaskResult {
		AsyncChunkPlacementResult placement;
		assets::BakedChunkCPUData  bakedMesh;
	};

	/// Manages async entity placement tasks for chunk processing.
	/// Handles launching, polling, and integrating async computation results.
	class AsyncChunkProcessor {
	  public:
		/// Create processor with references to placement system. Placement is rolled
		/// from each chunk's own world seed (Chunk::worldSeed), so a chunk is laid out
		/// the same whichever scene, and whichever load, places it.
		/// @param executor PlacementExecutor for entity computation
		/// @param processedChunks Set to track which chunks have been processed
		AsyncChunkProcessor(PlacementExecutor& executor, std::unordered_set<world::ChunkCoordinate>& processedChunks)
			: m_executor(executor),
			  m_processedChunks(processedChunks) {}

		/// Launch an async task for a single chunk
		/// @param chunk The chunk to process
		void launchTask(const world::Chunk* chunk) {
			// Tile generation may still be running on a worker; try again next frame
			if (!chunk->isReady()) {
				return;
			}

			auto coord = chunk->coordinate();

			// Skip if already processed or in progress
			if (m_executor.getChunkIndex(coord) != nullptr) {
				return;
			}
			if (m_chunksInProgress.find(coord) != m_chunksInProgress.end()) {
				return;
			}

			m_chunksInProgress.insert(coord);

			// Capture chunk data for thread safety
			auto chunkData = captureChunkData(chunk);

			// Capture by value for the async lambda
			auto* executor = &m_executor;

			auto future = std::async(std::launch::async, [executor, chunkData = std::move(chunkData)]() {
				const SnapshotPlacement placement(chunkData);
				ChunkTaskResult			result;
				result.placement = executor->computeChunkEntities(placement.context());

				// Bake the entity meshes here on the worker: the entity list is
				// task-local and AssetRegistry::getTemplate is thread-safe, so the
				// render thread only has to upload the finished arrays.
				std::vector<const PlacedEntity*> entityPtrs;
				entityPtrs.reserve(result.placement.entities.size());
				for (const auto& entity : result.placement.entities) {
					entityPtrs.push_back(&entity);
				}
				result.bakedMesh = assets::bakeChunkEntities(
					entityPtrs,
					[](const PlacedEntity& entity) -> const cedar::TessellatedMesh* {
						if (assets::isGroundcoverDef(entity.defName)) {
							return nullptr; // groundcover renders via the instanced path, not baking
						}
						return AssetRegistry::Get().getTemplate(entity.templateId);
					}
				);

				return result;
			});

			m_pendingFutures.emplace_back(coord, std::move(future));
		}

		/// Launch async tasks for multiple chunks
		/// @param chunks List of chunks to process
		void launchTasks(const std::vector<const world::Chunk*>& chunks) {
			for (const auto* chunk : chunks) {
				launchTask(chunk);
			}
		}

		/// Poll for completed async tasks and integrate results (non-blocking)
		/// @return Number of tasks completed this call
		size_t pollCompleted() {
			size_t completed = 0;

			for (auto it = m_pendingFutures.begin(); it != m_pendingFutures.end();) {
				auto& [coord, future] = *it;

				// Skip invalid futures (should not happen, but defensive)
				if (!future.valid()) {
					m_chunksInProgress.erase(coord);
					it = m_pendingFutures.erase(it);
					continue;
				}

				// Non-blocking check if future is ready
				if (future.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
					// Get result and store on main thread
					auto result = future.get();
					m_executor.storeChunkResult(std::move(result.placement));
					m_readyBakes.emplace_back(coord, std::move(result.bakedMesh));
					m_processedChunks.insert(coord);
					m_chunksInProgress.erase(coord);
					completed++;

					it = m_pendingFutures.erase(it);
				} else {
					++it;
				}
			}

			return completed;
		}

		/// Wait for all pending tasks to complete (blocking)
		void waitAll() {
			for (auto& [coord, future] : m_pendingFutures) {
				if (future.valid()) {
					auto result = future.get();
					m_executor.storeChunkResult(std::move(result.placement));
					m_readyBakes.emplace_back(coord, std::move(result.bakedMesh));
					m_processedChunks.insert(coord);
					m_chunksInProgress.erase(coord);
				}
			}
			m_pendingFutures.clear();
		}

		/// Take baked entity meshes ready for GPU upload (call on render thread,
		/// hand each to EntityRenderer::uploadBakedChunk)
		[[nodiscard]] std::vector<std::pair<world::ChunkCoordinate, assets::BakedChunkCPUData>> takeReadyBakes() {
			return std::exchange(m_readyBakes, {});
		}

		/// Clear all pending tasks (waits for completion to avoid dangling references)
		void clear() {
			waitAll();
			m_chunksInProgress.clear();
		}

		/// Get number of tasks currently pending
		[[nodiscard]] size_t pendingCount() const { return m_pendingFutures.size(); }

		/// Check if there are any pending tasks
		[[nodiscard]] bool hasPending() const { return !m_pendingFutures.empty(); }

		/// Check if a chunk is currently being processed
		[[nodiscard]] bool isProcessing(world::ChunkCoordinate coord) const {
			return m_chunksInProgress.find(coord) != m_chunksInProgress.end();
		}

	  private:
		PlacementExecutor&							m_executor;
		std::unordered_set<world::ChunkCoordinate>& m_processedChunks;

		// Async state
		std::unordered_set<world::ChunkCoordinate>									 m_chunksInProgress;
		std::vector<std::pair<world::ChunkCoordinate, std::future<ChunkTaskResult>>> m_pendingFutures;
		std::vector<std::pair<world::ChunkCoordinate, assets::BakedChunkCPUData>>	 m_readyBakes;
	};

} // namespace assets
