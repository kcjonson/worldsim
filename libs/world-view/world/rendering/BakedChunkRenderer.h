#pragma once

// BakedChunkRenderer - Baked static-entity path with sub-chunk culling.
// Entity vertices are pre-transformed once per chunk, on a chunk worker when
// the chunk enters the view (ViewBakes). Sub-regions are culled against the viewport.
// CPU bake types/constants live in BakedEntityMesh.h.

#include "assets/placement/BakedEntityMesh.h"
#include "assets/placement/PlacementExecutor.h"
#include "assets/placement/RenderContext.h"
#include <cedar/backend/gl/GLBuffer.h>
#include <cedar/backend/gl/GLVertexArray.h>
#include "world/chunk/ChunkCoordinate.h"
#include "world/rendering/RenderStats.h"
#include "world/rendering/ViewBakes.h"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include <GL/glew.h>

namespace worldview {

/// Renders static placed entities using baked per-chunk meshes (glDrawElements,
/// no instancing). Owns the baked GPU cache and the budgeted upload queue; a chunk's
/// meshes are kept while it is in the view's trail (ViewBakes).
class BakedChunkRenderer {
  public:
	/// `templates` gives the mesh each static bakes from, here and on the chunk workers (ViewBakes).
	explicit BakedChunkRenderer(assets::TemplateLookup templates)
		: templates(std::move(templates)) {}

	/// Bake again each sub-region of a cached chunk where a short static was removed or marked
	/// since its mesh was made (PlacementExecutor::staticEdits), so a cleared bush stops being
	/// drawn and a marked one draws its mark. However many changed since the last frame, each
	/// sub-region bakes once. One hash lookup for a chunk nothing changed in.
	void rebakeEditedSubChunks(const assets::PlacementExecutor& executor, const world::ChunkCoordinate& coord);

	/// Queue a worker bake for budgeted upload (a few sub-chunks per frame, processed inside render), replacing what
	/// the chunk had. Avoids multi-ms frame spikes when several bakes complete at once while scrolling.
	void queueBakedChunk(ViewBake&& bake);

	/// Upload pending sub-chunks until `budgetBytes` is spent (render thread); a loading scene passes no limit.
	void processPendingUploads(size_t budgetBytes = kUploadBudgetBytesPerFrame);

	/// Whether no bake waits for its upload.
	[[nodiscard]] bool uploadsDone() const { return m_pendingUploads.empty(); }

	/// Drop a chunk's meshes and any upload still pending for it: it left the view's trail, or was placed again.
	void forgetChunk(const world::ChunkCoordinate& coord);

	/// Render static entities using baked per-chunk meshes (glDrawElements, no instancing).
	void renderBakedChunks(const assets::RenderContext& ctx, RenderStats& stats);

	/// Bytes the chunk's baked mesh holds: on the GPU, and on the CPU while it waits for its upload.
	struct ChunkBytes {
		size_t gpu = 0;
		size_t pendingCpu = 0;
	};
	[[nodiscard]] ChunkBytes chunkBytes(const world::ChunkCoordinate& chunk) const;

  private:
	/// Max bytes of baked vertex/index data uploaded per frame. A byte budget
	/// (rather than a sub-chunk count) keeps the per-frame cost flat as flora
	/// density grows; 2MB is well under 1ms of PCIe transfer.
	static constexpr size_t kUploadBudgetBytesPerFrame = 2 * 1024 * 1024;

	/// GPU resources for one height bucket of one sub-region.
	struct BakedMeshGPU {
		cedar::GLVertexArray vao;     // VAO with baked vertex data
		cedar::GLBuffer vertexVBO;    // Pre-transformed vertices (metres from the chunk's middle)
		cedar::GLBuffer offsetVBO;    // Each vertex's offset from its plant's spot (StandingOffsets)
		cedar::GLBuffer indexIBO;     // Combined indices
		uint32_t indexCount = 0;         // Total indices in IBO
		uint32_t entityCount = 0;        // For debugging/metrics
		float maxEntityHeight = 0.0F;    // Drives the far-zoom short-flora cutoff
		size_t bytes = 0;                // Vertex, offset, and index bytes the buffers hold
	};

	/// GPU resources for a single sub-region's baked short flora.
	struct BakedSubChunkData {
		BakedMeshGPU floraMesh;          // Baked short flora for this sub-region
		float minX = 0, minY = 0;        // Bounds for culling, from the chunk's middle
		float maxX = 0, maxY = 0;
		uint32_t edits = 0;              // The sub-region's edit count this mesh was made at
	};

	/// GPU resources for a chunk, subdivided into sub-regions.
	struct BakedChunkData {
		std::array<BakedSubChunkData, assets::kSubChunkCount> subChunks;
		uint32_t totalEntityCount = 0;   // For debugging/metrics
	};

	/// Cache of baked per-chunk meshes.
	std::unordered_map<world::ChunkCoordinate, BakedChunkData> m_bakedChunkCache;

	/// CPU bakes waiting for budgeted GPU upload (FIFO; partially uploaded
	/// chunks track progress via nextSubChunk)
	struct PendingUpload {
		world::ChunkCoordinate coord;
		ChunkFlora flora;
		int nextSubChunk = 0;
	};
	std::vector<PendingUpload> m_pendingUploads;

	/// Upload a single sub-chunk's buffers into an existing cache entry.
	/// @return Bytes of vertex, offset, and index data uploaded
	size_t uploadSubChunk(BakedChunkData& bakedData, assets::BakedSubChunkCPUData& cpu, StandingOffsets& offsets, int subIndex);

	/// The template each static bakes from; null leaves it out (groundcover is instanced)
	assets::TemplateLookup templates;
};

}  // namespace worldview
