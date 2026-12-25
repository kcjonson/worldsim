#include "BakedChunkRenderer.h"

#include "assets/AssetRegistry.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkMemory.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cedar/primitives/Primitives.h>

namespace worldview {

	namespace {
		// Where a cedar::Primitives::BakedVertices::Upright pass reads a vertex's offset from its base point.
		constexpr GLuint kStandingOffsetAttribute = 14;

		// What the mesh uploads: its vertices, each with its StandingOffsets entry, and its indices.
		size_t floraBytes(const assets::BakedMeshCPU& mesh) {
			return mesh.vertices.size() * (sizeof(assets::BakedVertex) + sizeof(StandingOffsets::value_type)) + mesh.indices.size() * sizeof(uint32_t);
		}
	} // namespace

	// --- Baked Static Mesh Implementation with Sub-Chunk Culling ---
	// CPU bake (vertex transform) lives in BakedEntityMesh.cpp so it can run on
	// worker threads; this file owns only the GL upload and rendering.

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
			auto flora = bakeSubChunkFlora(*index, subIndex, templates);
			cache.totalEntityCount = cache.totalEntityCount - subChunk.floraMesh.entityCount + flora.mesh.floraMesh.entityCount;
			subChunk.floraMesh = {}; // a sub-region left empty keeps no buffers
			uploadSubChunk(cache, flora.mesh, flora.offsets, subIndex);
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
				for (const assets::BakedSubChunkCPUData& subChunk : pending.flora.mesh.subChunks) {
					bytes.pendingCpu += world::vectorBytes(subChunk.floraMesh.vertices) + world::vectorBytes(subChunk.floraMesh.indices);
				}
				for (const StandingOffsets& offsets : pending.flora.offsets) {
					bytes.pendingCpu += world::vectorBytes(offsets);
				}
			}
		}
		return bytes;
	}

	size_t BakedChunkRenderer::uploadSubChunk(BakedChunkData& bakedData, assets::BakedSubChunkCPUData& cpu, StandingOffsets& offsets, int subIndex) {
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

		gpuMesh.offsetVBO =
			cedar::GLBuffer(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(offsets.size() * sizeof(uint32_t)), offsets.data(), GL_STATIC_DRAW);
		glEnableVertexAttribArray(kStandingOffsetAttribute);
		glVertexAttribPointer(kStandingOffsetAttribute, 2, GL_HALF_FLOAT, GL_FALSE, sizeof(uint32_t), nullptr);

		gpuMesh.indexIBO = cedar::GLBuffer(
			GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(cpuMesh.indices.size() * sizeof(uint32_t)), cpuMesh.indices.data(),
			GL_STATIC_DRAW
		);

		cedar::GLVertexArray::unbind();

		bytesUploaded += floraBytes(cpuMesh);
		gpuMesh.bytes = bytesUploaded;

		// Release CPU-side arrays as they're consumed
		cpuMesh.vertices = {};
		cpuMesh.indices = {};
		offsets = {};

		return bytesUploaded;
	}

	void BakedChunkRenderer::queueBakedChunk(ViewBake&& bake) {
		forgetChunk(bake.coordinate);
		// Create the cache entry up front (bounds valid, buffers filled over the
		// next few frames); renderBakedChunks skips sub-chunks with indexCount 0.
		// Level with the index's edits when the bake was queued: an edit since bakes its sub-region again.
		BakedChunkData bakedData;
		bakedData.totalEntityCount = bake.flora.mesh.totalEntityCount;
		for (int subIndex = 0; subIndex < assets::kSubChunkCount; ++subIndex) {
			bakedData.subChunks[subIndex].edits = bake.edits[subIndex];
		}
		m_bakedChunkCache[bake.coordinate] = std::move(bakedData);

		m_pendingUploads.push_back(PendingUpload{bake.coordinate, std::move(bake.flora), 0});
	}

	void BakedChunkRenderer::forgetChunk(const world::ChunkCoordinate& coord) {
		// RAII wrappers release the GPU resources
		m_bakedChunkCache.erase(coord);
		std::erase_if(m_pendingUploads, [&coord](const PendingUpload& pending) { return pending.coord == coord; });
	}

	void BakedChunkRenderer::processPendingUploads(size_t budgetBytes) {
		size_t bytesUploaded = 0;
		while (bytesUploaded < budgetBytes && !m_pendingUploads.empty()) {
			auto& pending = m_pendingUploads.front();
			auto  cacheIt = m_bakedChunkCache.find(pending.coord);
			assert(cacheIt != m_bakedChunkCache.end() && "forgetChunk drops a chunk's pending upload with its entry");

			while (bytesUploaded < budgetBytes && pending.nextSubChunk < assets::kSubChunkCount) {
				// Defer a sub-chunk that would blow the remaining budget, unless
				// nothing was uploaded yet this frame (avoids starving oversized
				// sub-chunks; worst-case overshoot is then one sub-chunk)
				auto&		cpu = pending.flora.mesh.subChunks[pending.nextSubChunk];
				const size_t estimatedBytes = floraBytes(cpu.floraMesh);
				if (bytesUploaded > 0 && bytesUploaded + estimatedBytes > budgetBytes) {
					return;
				}

				bytesUploaded += uploadSubChunk(cacheIt->second, cpu, pending.flora.offsets[static_cast<size_t>(pending.nextSubChunk)], pending.nextSubChunk);
				pending.nextSubChunk++;
			}

			if (pending.nextSubChunk >= assets::kSubChunkCount) {
				m_pendingUploads.erase(m_pendingUploads.begin());
			}
		}
	}

	void BakedChunkRenderer::renderBakedChunks(const assets::RenderContext& ctx, RenderStats& stats) {
		// Flush any pending batched geometry before drawing baked entities
		cedar::Primitives::flush();

		// The baked pass projects from the Primitives viewport
		cedar::Primitives::setViewport(ctx.frame.viewportWidth(), ctx.frame.viewportHeight());

		const float					reachMargin = assets::entityCullMarginMeters(assets::AssetRegistry::Get().maxReachMeters());

		// Far-zoom impostor handoff: pixels of on-screen height per meter of
		// entity height; short flora fades out below kImpostorCutoffPx because
		// the grass tile texture carries the appearance at that distance
		float pixelsPerWorldMeter = ctx.frame.scale();
		float currentAlpha = 1.0F;

		// Draw visible sub-chunks from each cached chunk
		for (const world::ChunkCoordinate& coord : ctx.viewChunks) {
			++stats.chunksWalked;
			auto cacheIt = m_bakedChunkCache.find(coord);
			if (cacheIt == m_bakedChunkCache.end()) {
				continue; // its bake has not arrived
			}

			const auto& cache = cacheIt->second;

			// A chunk's meshes are measured from its corner along its axes: culled there, and drawn with its camera.
			const assets::VisibleBounds vis = ctx.frame.visibleIn(coord, assets::kMinCullMarginMeters);
			bool passBegun = false;

			// Check each sub-chunk for visibility
			for (const auto& subChunk : cache.subChunks) {
				// AABB intersection test: is sub-chunk visible?
				if (subChunk.maxX < vis.minX || subChunk.minX > vis.maxX || subChunk.maxY < vis.minY || subChunk.minY > vis.maxY) {
					continue; // Sub-chunk is completely off-screen
				}
				// Its flora reaches past the sub-region by up to the reach of a template.
				if (!ctx.drawBound.meets(
						ctx.frame.boundsFrom(coord, {subChunk.minX, subChunk.maxX, subChunk.minY, subChunk.maxY}), reachMargin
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
					cedar::Primitives::beginBakedPass(ctx.frame.cameraOf(coord), cedar::Primitives::BakedVertices::Upright);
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

} // namespace worldview
