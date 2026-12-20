#include "GroundcoverRenderer.h"

#include "assets/AssetRegistry.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkMemory.h"
#include "world/rendering/GroundcoverUniforms.h"
#include "world/rendering/TileNoiseLattices.h"

#include <algorithm>
#include <array>
#include <cedar/primitives/Primitives.h>
#include <glm/vec2.hpp>
#include <utility>
#include <vector>

namespace worldview {

// --- Groundcover (grass) GPU-instanced path ---

size_t GroundcoverRenderer::chunkBytes(const world::ChunkCoordinate& chunk) const {
	const auto cached = m_groundcoverChunkCache.find(chunk);
	if (cached == m_groundcoverChunkCache.end()) {
		return 0;
	}
	size_t bytes = world::hashNodeBytes<decltype(m_groundcoverChunkCache)>() + world::hashTableBytes(cached->second.byDef);
	for (const auto& [defName, variants] : cached->second.byDef) {
		bytes += world::stringHeapBytes(defName) + world::vectorBytes(variants);
		for (const std::vector<cedar::InstanceData>& instances : variants) {
			bytes += world::vectorBytes(instances);
		}
	}
	return bytes;
}

void GroundcoverRenderer::evictLRU(const std::unordered_set<world::ChunkCoordinate>& processedChunks) {
	if (m_groundcoverChunkCache.size() <= kMaxCachedChunks) {
		return;
	}
	std::vector<std::pair<world::ChunkCoordinate, uint64_t>> byAge;
	byAge.reserve(m_groundcoverChunkCache.size());
	for (const auto& [coord, cache] : m_groundcoverChunkCache) {
		if (processedChunks.find(coord) == processedChunks.end()) { // never evict visible chunks
			byAge.emplace_back(coord, cache.lastAccessFrame);
		}
	}
	std::sort(byAge.begin(), byAge.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
	const size_t toEvict = std::min(byAge.size(), kEvictionBatchSize);
	for (size_t i = 0; i < toEvict; ++i) {
		m_groundcoverChunkCache.erase(byAge[i].first);
	}
}

namespace {
	// Tunable groundcover constants.
	constexpr float	   kGroundcoverHeightM = 0.5F;	  // blade height used for the zoom LOD
	constexpr float	   kGroundcoverLodCutoffPx = 6.0F; // fade out below this on-screen height (px)
	constexpr float	   kGroundcoverReachM = 0.55F;	  // max tuft reach (deform; flat at rest)
	constexpr uint32_t kGroundcoverMaxInstancesPerVariant = 100000;
} // namespace

const std::vector<cedar::InstancedMeshHandle>& GroundcoverRenderer::ensureGroundcoverVariants(const std::string& defName) {
	auto it = m_groundcoverHandles.find(defName);
	if (it != m_groundcoverHandles.end()) {
		return it->second;
	}

	// Generate the asset's variant tufts via the asset system (one buildMesh per seed) so the
	// look lives entirely in the asset (grass.lua + params), not here.
	std::vector<cedar::InstancedMeshHandle> handles;
	auto&									   registry = assets::AssetRegistry::Get();
	const auto*								   def = registry.getDefinition(defName);
	if (def != nullptr) {
		const uint32_t variantCount = std::max<uint32_t>(1, def->variantCount);
		handles.reserve(variantCount);
		for (uint32_t seed = 0; seed < variantCount; ++seed) {
			cedar::TessellatedMesh mesh;
			if (registry.buildMesh(defName, seed, mesh) && !mesh.vertices.empty()) {
				handles.push_back(cedar::Primitives::uploadInstancedMesh(mesh, kGroundcoverMaxInstancesPerVariant));
			} else {
				handles.emplace_back(); // invalid placeholder keeps variant indices aligned
			}
		}
	}
	auto [insIt, _] = m_groundcoverHandles.emplace(defName, std::move(handles));
	return insIt->second;
}

void GroundcoverRenderer::buildGroundcoverChunk(
	const assets::PlacementExecutor& executor, const world::ChunkCoordinate& coord, GroundcoverChunkCache& cache
) {
	cache.byDef.clear();
	cache.built = true;

	const auto* index = executor.getChunkIndex(coord);
	if (index == nullptr) {
		return;
	}
	// Built from the index as it stands, so level with every removal so far
	const auto* edits = executor.staticEdits(coord);
	cache.edits = edits != nullptr ? edits->groundcover : assets::PlacementExecutor::SubRegionCounts{};

	auto&					registry = assets::AssetRegistry::Get();
	auto					entities = index->queryBox(glm::dvec2(0.0), glm::vec2{world::kChunkWorldSize, world::kChunkWorldSize});
	const world::WorldGrid& grid = world::WorldGrid::active();
	for (const auto* e : entities) {
		const auto* def = registry.getDefinition(e->defName);
		if (def == nullptr || def->role != assets::AssetRole::Groundcover) {
			continue;
		}
		const uint32_t variantCount = std::max<uint32_t>(1, def->variantCount);
		auto&		   buckets = cache.byDef[e->defName];
		if (buckets.size() != variantCount) {
			buckets.resize(variantCount);
		}
		// The variant from the instance's quarter-meter cell, taken round the sheet, so a chunk
		// rebuilds identically and the cell is the same at any distance.
		// Kept from the chunk's corner, so the list never changes as the camera moves.
		const glm::vec2		  local(e->offset.meters());
		const GroundcoverCell cell = groundcoverVariantCell(grid, coord, local);
		const auto hx = static_cast<uint32_t>(cell.column);
		const auto hy = static_cast<uint32_t>(cell.row);
		uint32_t   v = ((hx * 73856093u) ^ (hy * 19349663u)) % variantCount;
		buckets[v].emplace_back(
			cedar::Vec2(local.x, local.y), e->rotation, e->scale, cedar::Color(e->colorTint)
		);
	}
}

void GroundcoverRenderer::dropRemovedGroundcover(
	const assets::PlacementExecutor& executor, const world::ChunkCoordinate& coord, GroundcoverChunkCache& cache
) {
	const auto* edits = executor.staticEdits(coord);
	if (edits == nullptr || edits->groundcover == cache.edits) {
		return;
	}
	const auto* index = executor.getChunkIndex(coord);
	if (index == nullptr) {
		return;
	}
	std::array<bool, assets::kSubChunkCount> edited{};
	for (size_t subIndex = 0; subIndex < edited.size(); ++subIndex) {
		edited[subIndex] = edits->groundcover[subIndex] != cache.edits[subIndex];
	}
	for (auto& [defName, buckets] : cache.byDef) {
		for (auto& instances : buckets) {
			std::erase_if(instances, [&](const cedar::InstanceData& instance) {
				const glm::dvec2 inChunk{instance.worldPosition.x, instance.worldPosition.y};
				return edited[static_cast<size_t>(assets::subChunkIndexOf(inChunk))] && !index->contains(inChunk, defName);
			});
		}
	}
	cache.edits = edits->groundcover;
}

void GroundcoverRenderer::render(const assets::RenderContext& ctx, RenderStats& stats) {
	// Zoom LOD: a tuft is kGroundcoverHeightM tall; below kGroundcoverLodCutoffPx on screen
	// we skip the geometry entirely and let the grass tile texture carry it. Tunable.
	const float bladeScreenPx = kGroundcoverHeightM * ctx.frame.scale();
	const float lodAlpha = std::clamp((bladeScreenPx - kGroundcoverLodCutoffPx) / kGroundcoverLodCutoffPx, 0.0F, 1.0F);
	if (lodAlpha <= 0.0F) {
		return;
	}

	// Each chunk's instances are kept from its corner (world-coordinates.md 13): it is culled where that corner is in the
	// render frame, and drawn with the camera shifted to it.
	const assets::VisibleBounds vis = ctx.frame.visible(assets::kMinCullMarginMeters);
	constexpr float				kSize = world::kChunkWorldSize;

	// Full-size clumps at rest, no interaction deform yet (cursor radius 0)
	setGroundcoverUniforms({.enabled = 1, .openness = 1.0F, .reach = kGroundcoverReachM, .cursorRadius = 0.0F});
	cedar::Primitives::setBakedAlpha(lodAlpha);

	for (const auto& coord : ctx.processedChunks) {
		auto& cache = m_groundcoverChunkCache[coord];
		cache.lastAccessFrame = ctx.frameCounter;
		if (!cache.built) {
			buildGroundcoverChunk(ctx.executor, coord, cache);
		} else {
			dropRemovedGroundcover(ctx.executor, coord, cache);
		}
		const glm::vec2 origin = ctx.frame.origin(coord);
		if (origin.x + kSize < vis.minX || origin.x > vis.maxX || origin.y + kSize < vis.minY || origin.y > vis.maxY ||
			!ctx.drawBound.meets(
				{origin.x, origin.x + kSize, origin.y, origin.y + kSize}, std::max(kGroundcoverReachM, assets::kMinCullMarginMeters)
			)) {
			continue;
		}
		const cedar::Primitives::WorldCamera camera = ctx.frame.cameraFrom(origin);
		for (auto& [defName, buckets] : cache.byDef) {
			const auto&	 handles = ensureGroundcoverVariants(defName);
			const size_t count = std::min(buckets.size(), handles.size());
			for (size_t v = 0; v < count; ++v) {
				auto& inst = buckets[v];
				if (inst.empty() || !handles[v].isValid()) {
					continue;
				}
				cedar::Primitives::drawInstanced(handles[v], inst.data(), static_cast<uint32_t>(inst.size()), camera);
				stats.entities += static_cast<uint32_t>(inst.size());
			}
		}
	}

	// Restore normal (non-grass) instancing state for the rest of the frame.
	setGroundcoverUniforms({});
	cedar::Primitives::setBakedAlpha(1.0F);
}

} // namespace worldview
