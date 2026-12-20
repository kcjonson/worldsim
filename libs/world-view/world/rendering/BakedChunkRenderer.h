#pragma once

// BakedChunkRenderer - Baked static-entity path with sub-chunk culling.
// Entity vertices are pre-transformed to world space once per chunk (on a
// worker thread via AsyncChunkProcessor, or on the render thread when an
// evicted chunk is revisited). Sub-regions are culled against the viewport.
// CPU bake types/constants live in BakedEntityMesh.h.

#include "assets/placement/BakedEntityMesh.h"
#include "assets/placement/PlacementExecutor.h"
#include "assets/placement/RenderContext.h"
#include <cedar/backend/gl/GLBuffer.h>
#include <cedar/backend/gl/GLVertexArray.h>
#include "world/chunk/ChunkCoordinate.h"
#include "world/rendering/RenderStats.h"
#include "world/rendering/TemplateMeshCache.h"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <GL/glew.h>

namespace worldview {

/// Renders static placed entities using baked per-chunk meshes (glDrawElements,
/// no instancing). Owns the baked GPU cache, the budgeted upload queue, and the
/// LRU eviction policy.
class BakedChunkRenderer {
  public:
	/// Re-bake a chunk from the executor's spatial index on the render thread.
	/// Only used when a still-loaded chunk's baked mesh was LRU-evicted; new
	/// chunks arrive pre-baked via uploadBakedChunk.
	void buildBakedChunkMesh(const assets::PlacementExecutor& executor, const world::ChunkCoordinate& coord, uint64_t frameCounter);

	/// Bake again each sub-region of a cached chunk where a short static was removed or marked
	/// since its mesh was made (PlacementExecutor::staticEdits), so a cleared bush stops being
	/// drawn and a marked one draws its mark. However many changed since the last frame, each
	/// sub-region bakes once. One hash lookup for a chunk nothing changed in.
	void rebakeEditedSubChunks(const assets::PlacementExecutor& executor, const world::ChunkCoordinate& coord);

	/// Upload a CPU-baked chunk mesh (from a worker thread bake) to the GPU.
	/// Call on the render thread; replaces any existing baked data for the chunk.
	void uploadBakedChunk(const world::ChunkCoordinate& coord, assets::BakedChunkCPUData&& cpuData, uint64_t frameCounter);

	/// Queue a CPU-baked chunk mesh for budgeted upload (a few sub-chunks per
	/// frame, processed inside render). Avoids multi-ms frame spikes when
	/// several chunk bakes complete at once while scrolling.
	void queueBakedChunk(const world::ChunkCoordinate& coord, assets::BakedChunkCPUData&& cpuData, uint64_t frameCounter);

	/// Upload pending sub-chunks until the per-frame byte budget is exhausted (render thread)
	void processPendingUploads();

	/// True if the chunk has no baked cache entry (needs a synchronous re-bake).
	[[nodiscard]] bool needsBake(const world::ChunkCoordinate& coord) const {
		return m_bakedChunkCache.find(coord) == m_bakedChunkCache.end();
	}

	/// Render static entities using baked per-chunk meshes (glDrawElements, no instancing).
	void renderBakedChunks(const assets::RenderContext& ctx, RenderStats& stats);

	/// Bytes the chunk's baked mesh holds: on the GPU, and on the CPU while it waits for its upload.
	struct ChunkBytes {
		size_t gpu = 0;
		size_t pendingCpu = 0;
	};
	[[nodiscard]] ChunkBytes chunkBytes(const world::ChunkCoordinate& coord) const;

	/// LRU cache eviction. Keep recently-used chunks cached even when not visible,
	/// to avoid re-uploading when panning back and forth. Only evict oldest when
	/// cache exceeds threshold.
	void evictLRU(const std::unordered_set<world::ChunkCoordinate>& processedChunks);

  private:
	// --- LRU Cache Configuration ---
	// Keep recently-used chunks cached even when not visible, to avoid re-uploading
	// when panning back and forth. Only evict oldest when cache exceeds threshold.
	static constexpr size_t kMaxCachedChunks = 64;     // Max chunks to keep in cache
	static constexpr size_t kEvictionBatchSize = 8;    // How many to evict when over limit

	/// Max bytes of baked vertex/index data uploaded per frame. A byte budget
	/// (rather than a sub-chunk count) keeps the per-frame cost flat as flora
	/// density grows; 2MB is well under 1ms of PCIe transfer.
	static constexpr size_t kUploadBudgetBytesPerFrame = 2 * 1024 * 1024;

	/// GPU resources for one height bucket of one sub-region.
	struct BakedMeshGPU {
		cedar::GLVertexArray vao;     // VAO with baked vertex data
		cedar::GLBuffer vertexVBO;    // Pre-transformed vertices (world-space)
		cedar::GLBuffer indexIBO;     // Combined indices
		uint32_t indexCount = 0;         // Total indices in IBO
		size_t bytes = 0;                // Vertex and index bytes the buffers hold
		uint32_t entityCount = 0;        // For debugging/metrics
		float maxEntityHeight = 0.0F;    // Drives the far-zoom short-flora cutoff
	};

	/// GPU resources for a single sub-region's baked short flora.
	struct BakedSubChunkData {
		BakedMeshGPU floraMesh;          // Baked short flora for this sub-region
		float minX = 0, minY = 0;        // World-space bounds for culling
		float maxX = 0, maxY = 0;
		uint32_t edits = 0;              // The sub-region's edit count this mesh was made at
	};

	/// GPU resources for a chunk, subdivided into sub-regions.
	struct BakedChunkData {
		std::array<BakedSubChunkData, assets::kSubChunkCount> subChunks;
		uint32_t totalEntityCount = 0;   // For debugging/metrics
		uint64_t lastAccessFrame = 0;    // For LRU eviction
	};

	/// Cache of baked per-chunk meshes.
	std::unordered_map<world::ChunkCoordinate, BakedChunkData> m_bakedChunkCache;

	/// CPU bakes waiting for budgeted GPU upload (FIFO; partially uploaded
	/// chunks track progress via nextSubChunk)
	struct PendingUpload {
		world::ChunkCoordinate coord;
		assets::BakedChunkCPUData cpuData;
		int nextSubChunk = 0;
	};
	std::vector<PendingUpload> m_pendingUploads;

	// Memoized template meshes (by template id)
	TemplateMeshCache m_templateCache;

	/// Upload a single sub-chunk's buffers into an existing cache entry.
	/// @return Bytes of vertex+index data uploaded
	size_t uploadSubChunk(BakedChunkData& bakedData, assets::BakedSubChunkCPUData& cpu, int subIndex);

	/// Drop a chunk's baked mesh and its GPU resources; a processed chunk without one is baked
	/// again from its index on the next render.
	void releaseBakedChunkCache(const world::ChunkCoordinate& coord);

	/// The template each static bakes from; null leaves it out (groundcover is instanced)
	[[nodiscard]] assets::TemplateLookup templateLookup();
};

}  // namespace worldview
