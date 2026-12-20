#include "BakedChunkRenderer.h"

#include "assets/AssetRegistry.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkMemory.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cedar/primitives/Primitives.h>

namespace worldview {

	// --- Baked Static Mesh Implementation with Sub-Chunk Culling ---
	// CPU bake (vertex transform) lives in BakedEntityMesh.cpp so it can run on
	// worker threads; this file owns only the GL upload and rendering.

	void BakedChunkRenderer::buildBakedChunkMesh(
		const assets::PlacementExecutor& executor, const world::ChunkCoordinate& coord, uint64_t frameCounter
	) {
		const auto* index = executor.getChunkIndex(coord);
		if (index == nullptr) {
			return;
		}

		auto entities = index->queryBox(glm::dvec2(0.0), glm::vec2{world::kChunkWorldSize, world::kChunkWorldSize});

		auto cpuData = assets::bakeChunkEntities(entities, templateLookup());
		uploadBakedChunk(coord, std::move(cpuData), frameCounter);

		// Baked from the index as it stands, so level with every edit so far
		if (const auto* edits = executor.staticEdits(coord)) {
			auto& subChunks = m_bakedChunkCache[coord].subChunks;
			for (int subIndex = 0; subIndex < assets::kSubChunkCount; ++subIndex) {
				subChunks[subIndex].edits = edits->baked[subIndex];
			}
		}
	}

	assets::TemplateLookup BakedChunkRenderer::templateLookup() {
		return [this](const assets::PlacedEntity& entity) -> const cedar::TessellatedMesh* {
			if (assets::isGroundcoverDef(entity.defName)) {
				return nullptr; // groundcover renders via the instanced path, not baking
			}
			return m_templateCache.get(entity.templateId);
		};
	}

	void BakedChunkRenderer::rebakeEditedSubChunks(const assets::PlacementExecutor& executor, const world::ChunkCoordinate& coord) {
		const auto* edits = executor.staticEdits(coord);
		if (edits == nullptr) {
			return;
		}
		const auto	cacheIt = m_bakedChunkCache.find(coord);
		const auto* index = executor.getChunkIndex(coord);
		if (cacheIt == m_bakedChunkCache.end() || index == nullptr) {
			return;
		}
		// A worker bake still uploading would overwrite a sub-region baked again now: wait for it
		if (std::ranges::any_of(m_pendingUploads, [&](const PendingUpload& pending) { return pending.coord == coord; })) {
			return;
		}

		auto& cache = cacheIt->second;
		for (int subIndex = 0; subIndex < assets::kSubChunkCount; ++subIndex) {
			auto& subChunk = cache.subChunks[subIndex];
			if (subChunk.edits == edits->baked[subIndex]) {
				continue;
			}
			auto cpu = assets::bakeSubChunkEntities(*index, subIndex, templateLookup());
			cache.totalEntityCount = cache.totalEntityCount - subChunk.floraMesh.entityCount + cpu.floraMesh.entityCount;
			subChunk.floraMesh = {}; // a sub-region left empty keeps no buffers
			uploadSubChunk(cache, cpu, subIndex);
			subChunk.edits = edits->baked[subIndex];
		}
	}

	BakedChunkRenderer::ChunkBytes BakedChunkRenderer::chunkBytes(const world::ChunkCoordinate& chunk) const {
		ChunkBytes bytes;
		if (const auto cached = m_bakedChunkCache.find(chunk); cached != m_bakedChunkCache.end()) {
			for (const BakedSubChunkData& subChunk : cached->second.subChunks) {
				bytes.gpu += subChunk.floraMesh.bytes;
			}
		}
		for (const PendingUpload& pending : m_pendingUploads) {
			if (pending.coord == chunk) {
				for (const assets::BakedSubChunkCPUData& subChunk : pending.cpuData.subChunks) {
					bytes.pendingCpu += world::vectorBytes(subChunk.floraMesh.vertices) + world::vectorBytes(subChunk.floraMesh.indices);
				}
			}
		}
		return bytes;
	}

	size_t BakedChunkRenderer::uploadSubChunk(BakedChunkData& bakedData, assets::BakedSubChunkCPUData& cpu, int subIndex) {
		auto&  subChunk = bakedData.subChunks[subIndex];
		size_t bytesUploaded = 0;

		subChunk.minX = cpu.minX;
		subChunk.minY = cpu.minY;
		subChunk.maxX = cpu.maxX;
		subChunk.maxY = cpu.maxY;

		auto& cpuMesh = cpu.floraMesh;
		auto& gpuMesh = subChunk.floraMesh;

		gpuMesh.entityCount = cpuMesh.entityCount;
		gpuMesh.maxEntityHeight = cpuMesh.maxEntityHeight;

		if (cpuMesh.vertices.empty()) {
			gpuMesh.indexCount = 0;
			return bytesUploaded;
		}
		gpuMesh.indexCount = static_cast<uint32_t>(cpuMesh.indices.size());

		gpuMesh.vao = cedar::GLVertexArray::create();
		gpuMesh.vao.bind();

		gpuMesh.vertexVBO = cedar::GLBuffer(
			GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(cpuMesh.vertices.size() * sizeof(assets::BakedVertex)), cpuMesh.vertices.data(),
			GL_STATIC_DRAW
		);

		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(assets::BakedVertex), reinterpret_cast<void*>(0));
		glEnableVertexAttribArray(2);
		glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(assets::BakedVertex), reinterpret_cast<void*>(offsetof(assets::BakedVertex, color)));

		gpuMesh.indexIBO = cedar::GLBuffer(
			GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(cpuMesh.indices.size() * sizeof(uint32_t)), cpuMesh.indices.data(),
			GL_STATIC_DRAW
		);

		cedar::GLVertexArray::unbind();

		bytesUploaded += cpuMesh.vertices.size() * sizeof(assets::BakedVertex) + cpuMesh.indices.size() * sizeof(uint32_t);
		gpuMesh.bytes = bytesUploaded;

		// Release CPU-side arrays as they're consumed
		cpuMesh.vertices = {};
		cpuMesh.indices = {};

		return bytesUploaded;
	}

	void BakedChunkRenderer::uploadBakedChunk(const world::ChunkCoordinate& coord, assets::BakedChunkCPUData&& cpuData, uint64_t frameCounter) {
		BakedChunkData bakedData;
		bakedData.lastAccessFrame = frameCounter;
		bakedData.totalEntityCount = cpuData.totalEntityCount;

		for (int subIndex = 0; subIndex < assets::kSubChunkCount; ++subIndex) {
			uploadSubChunk(bakedData, cpuData.subChunks[subIndex], subIndex);
		}

		m_bakedChunkCache[coord] = std::move(bakedData);
	}

	void BakedChunkRenderer::queueBakedChunk(const world::ChunkCoordinate& coord, assets::BakedChunkCPUData&& cpuData, uint64_t frameCounter) {
		// Create the cache entry up front (bounds valid, buffers filled over the
		// next few frames); renderBakedChunks skips sub-chunks with indexCount 0
		BakedChunkData bakedData;
		bakedData.lastAccessFrame = frameCounter;
		bakedData.totalEntityCount = cpuData.totalEntityCount;
		m_bakedChunkCache[coord] = std::move(bakedData);

		m_pendingUploads.push_back(PendingUpload{coord, std::move(cpuData), 0});
	}

	void BakedChunkRenderer::processPendingUploads() {
		const size_t budgetBytes = kUploadBudgetBytesPerFrame;
		size_t bytesUploaded = 0;
		while (bytesUploaded < budgetBytes && !m_pendingUploads.empty()) {
			auto& pending = m_pendingUploads.front();
			auto  cacheIt = m_bakedChunkCache.find(pending.coord);
			if (cacheIt == m_bakedChunkCache.end()) {
				// Cache entry evicted before upload finished; drop the bake
				m_pendingUploads.erase(m_pendingUploads.begin());
				continue;
			}

			while (bytesUploaded < budgetBytes && pending.nextSubChunk < assets::kSubChunkCount) {
				// Defer a sub-chunk that would blow the remaining budget, unless
				// nothing was uploaded yet this frame (avoids starving oversized
				// sub-chunks; worst-case overshoot is then one sub-chunk)
				auto&		cpu = pending.cpuData.subChunks[pending.nextSubChunk];
				const auto& mesh = cpu.floraMesh;
				size_t		estimatedBytes = mesh.vertices.size() * sizeof(assets::BakedVertex) + mesh.indices.size() * sizeof(uint32_t);
				if (bytesUploaded > 0 && bytesUploaded + estimatedBytes > budgetBytes) {
					return;
				}

				bytesUploaded += uploadSubChunk(cacheIt->second, cpu, pending.nextSubChunk);
				pending.nextSubChunk++;
			}

			if (pending.nextSubChunk >= assets::kSubChunkCount) {
				m_pendingUploads.erase(m_pendingUploads.begin());
			}
		}
	}

	void BakedChunkRenderer::releaseBakedChunkCache(const world::ChunkCoordinate& coord) {
		// RAII wrappers automatically release GPU resources when destroyed
		m_bakedChunkCache.erase(coord);
	}

	void BakedChunkRenderer::renderBakedChunks(const assets::RenderContext& ctx, RenderStats& stats) {
		// Flush any pending batched geometry before drawing baked entities
		cedar::Primitives::flush();

		// The baked pass projects from the Primitives viewport
		cedar::Primitives::setViewport(ctx.frame.viewportWidth(), ctx.frame.viewportHeight());

		const assets::VisibleBounds frameView = ctx.frame.visible(assets::kMinCullMarginMeters);
		const float					reachMargin = assets::entityCullMarginMeters(assets::AssetRegistry::Get().maxReachMeters());

		// Far-zoom impostor handoff: pixels of on-screen height per meter of
		// entity height; short flora fades out below kImpostorCutoffPx because
		// the grass tile texture carries the appearance at that distance
		float pixelsPerWorldMeter = ctx.frame.scale();
		float currentAlpha = 1.0F;

		// Draw visible sub-chunks from each cached chunk
		for (const auto& coord : ctx.processedChunks) {
			auto cacheIt = m_bakedChunkCache.find(coord);
			if (cacheIt == m_bakedChunkCache.end()) {
				continue; // Not cached yet - will be built next frame
			}

			auto& cache = cacheIt->second;
			cache.lastAccessFrame = ctx.frameCounter; // Update LRU timestamp

			// A chunk's meshes are measured from its corner: culled there, and drawn with the camera shifted to there.
			const glm::vec2				meshOrigin = ctx.frame.origin(coord);
			const assets::VisibleBounds vis{
				frameView.minX - meshOrigin.x, frameView.maxX - meshOrigin.x, frameView.minY - meshOrigin.y, frameView.maxY - meshOrigin.y
			};
			bool passBegun = false;

			// Check each sub-chunk for visibility
			for (const auto& subChunk : cache.subChunks) {
				// AABB intersection test: is sub-chunk visible?
				if (subChunk.maxX < vis.minX || subChunk.minX > vis.maxX || subChunk.maxY < vis.minY || subChunk.minY > vis.maxY) {
					continue; // Sub-chunk is completely off-screen
				}
				// Its flora reaches past the sub-region by up to the reach of a template.
				if (!ctx.drawBound.meets(
						{subChunk.minX + meshOrigin.x, subChunk.maxX + meshOrigin.x, subChunk.minY + meshOrigin.y, subChunk.maxY + meshOrigin.y}, reachMargin
					)) {
					continue;
				}

				const auto& mesh = subChunk.floraMesh;
				if (mesh.indexCount == 0) {
					continue; // Empty sub-region
				}

				// Cutoff with a fade band from kImpostorCutoffPx to 2x that: short
				// flora hands off to the grass tile texture at that zoom.
				float screenHeightPx = mesh.maxEntityHeight * pixelsPerWorldMeter;
				float alpha = std::clamp((screenHeightPx - assets::kImpostorCutoffPx) / assets::kImpostorCutoffPx, 0.0F, 1.0F);
				if (alpha <= 0.0F) {
					continue;
				}
				if (!passBegun) {
					// The base shader in baked world-space mode, blending on; the VAO draws below are ours
					cedar::Primitives::beginBakedPass(ctx.frame.cameraFrom(meshOrigin));
					passBegun = true;
					currentAlpha = 1.0F;
				}
				if (alpha != currentAlpha) {
					cedar::Primitives::setBakedAlpha(alpha);
					currentAlpha = alpha;
				}

				stats.entities += mesh.entityCount;
				stats.drawCalls++;
				stats.triangles += mesh.indexCount / 3;
				mesh.vao.bind();
				glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.indexCount), GL_UNSIGNED_INT, nullptr);
			}
			if (passBegun) {
				// Alpha back to 1 for the dynamic instanced path (same shader branch), VAO
				// unbound, blending off: the state every batch draw leaves behind
				cedar::Primitives::endBakedPass();
			}
		}
	}

	void BakedChunkRenderer::evictLRU(const std::unordered_set<world::ChunkCoordinate>& processedChunks) {
		// Keep recently-used chunks cached even when not visible, to avoid re-uploading
		// when panning back and forth. Only evict oldest when cache exceeds threshold.
		if (m_bakedChunkCache.size() > kMaxCachedChunks) {
			// Collect all chunks with their last access frame
			std::vector<std::pair<world::ChunkCoordinate, uint64_t>> chunksByAge;
			chunksByAge.reserve(m_bakedChunkCache.size());
			for (const auto& [coord, cache] : m_bakedChunkCache) {
				// Don't evict currently visible chunks
				if (processedChunks.find(coord) == processedChunks.end()) {
					chunksByAge.emplace_back(coord, cache.lastAccessFrame);
				}
			}

			// Sort by age (oldest first = lowest frame number)
			std::sort(chunksByAge.begin(), chunksByAge.end(), [](const auto& a, const auto& b) { return a.second < b.second; });

			// Evict oldest chunks to get back under limit
			size_t toEvictCount = std::min(chunksByAge.size(), kEvictionBatchSize);
			for (size_t i = 0; i < toEvictCount; ++i) {
				releaseBakedChunkCache(chunksByAge[i].first);
			}
		}
	}

} // namespace worldview
