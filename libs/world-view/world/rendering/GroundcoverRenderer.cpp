#include "GroundcoverRenderer.h"

#include "assets/AssetRegistry.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkMemory.h"
#include "world/rendering/GroundcoverUniforms.h"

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
	cache.bounds.reset();
	cache.uprightAtTurn = 0.0;

	const auto* index = executor.getChunkIndex(coord);
	if (index == nullptr) {
		return;
	}
	// Built from the index as it stands, so level with every removal so far
	const auto* edits = executor.staticEdits(coord);
	cache.edits = edits != nullptr ? edits->groundcover : assets::PlacementExecutor::SubRegionCounts{};

	auto&					registry = assets::AssetRegistry::Get();
	const auto				chunkDraws = static_cast<uint32_t>((coord.key() >> 32U) * 0x9E3779B9U + coord.key());
	index->forEach([&](const assets::PlacedEntity& placed) {
		const auto* e = &placed;
		const auto* def = registry.getDefinition(e->defName);
		if (def == nullptr || def->role != assets::AssetRole::Groundcover) {
			return;
		}
		const uint32_t variantCount = std::max<uint32_t>(1, def->variantCount);
		auto&		   buckets = cache.byDef[e->defName];
		if (buckets.size() != variantCount) {
			buckets.resize(variantCount);
		}
		// The variant from the instance's quarter-meter cell in its chunk, so a chunk rebuilds identically.
		// Kept from the chunk's middle, so the list never changes as the camera moves.
		constexpr float kVariantCellMeters = 0.25F;
		const glm::vec2 local(e->offset.meters());
		const auto		hx = static_cast<uint32_t>(static_cast<int32_t>(std::floor(local.x / kVariantCellMeters))) + chunkDraws;
		const auto		hy = static_cast<uint32_t>(static_cast<int32_t>(std::floor(local.y / kVariantCellMeters)));
		const uint32_t	v = ((hx * 73856093u) ^ (hy * 19349663u)) % variantCount;
		if (!cache.bounds.has_value()) {
			cache.bounds = assets::VisibleBounds{local.x, local.x, local.y, local.y};
		}
		cache.bounds->minX = std::min(cache.bounds->minX, local.x);
		cache.bounds->maxX = std::max(cache.bounds->maxX, local.x);
		cache.bounds->minY = std::min(cache.bounds->minY, local.y);
		cache.bounds->maxY = std::max(cache.bounds->maxY, local.y);
		buckets[v].emplace_back(
			cedar::Vec2(local.x, local.y), e->rotation, e->scale, cedar::Color(e->colorTint)
		);
	});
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

void GroundcoverRenderer::standUpright(GroundcoverChunkCache& cache, double turn) {
	const auto since = static_cast<float>(world::turnPast(cache.uprightAtTurn, turn));
	for (auto& [defName, buckets] : cache.byDef) {
		for (auto& instances : buckets) {
			for (cedar::InstanceData& instance : instances) {
				instance.rotation -= since;
			}
		}
	}
	cache.uprightAtTurn = turn;
}

void GroundcoverRenderer::render(const assets::RenderContext& ctx, RenderStats& stats) {
	// Zoom LOD: a tuft is kGroundcoverHeightM tall; below kGroundcoverLodCutoffPx on screen
	// we skip the geometry entirely and let the grass tile texture carry it. Tunable.
	const float bladeScreenPx = kGroundcoverHeightM * ctx.frame.scale();
	const float lodAlpha = std::clamp((bladeScreenPx - kGroundcoverLodCutoffPx) / kGroundcoverLodCutoffPx, 0.0F, 1.0F);
	if (lodAlpha <= 0.0F) {
		return;
	}

	// Each chunk's instances are kept from its middle along its axes (world-coordinates.md 7) and drawn with its camera.
	const assets::VisibleBounds vis = ctx.frame.visible(assets::kMinCullMarginMeters);

	// Full-size clumps at rest, no interaction deform yet (cursor radius 0)
	setGroundcoverUniforms({.enabled = 1, .openness = 1.0F, .reach = kGroundcoverReachM, .cursorRadius = 0.0F});
	cedar::Primitives::setBakedAlpha(lodAlpha);

	for (const world::ChunkCoordinate& coord : ctx.viewChunks) {
		++stats.chunksWalked;
		if (ctx.executor.getChunkIndex(coord) == nullptr) {
			continue; // not placed yet
		}
		auto& cache = m_groundcoverChunkCache[coord];
		if (!cache.built) {
			buildGroundcoverChunk(ctx.executor, coord, cache);
		} else {
			dropRemovedGroundcover(ctx.executor, coord, cache);
		}
		if (!cache.bounds.has_value()) {
			continue;
		}
		const assets::VisibleBounds whole = ctx.frame.boundsFrom(coord, *cache.bounds);
		if (whole.maxX < vis.minX || whole.minX > vis.maxX || whole.maxY < vis.minY || whole.minY > vis.maxY ||
			!ctx.drawBound.meets(whole, std::max(kGroundcoverReachM, assets::kMinCullMarginMeters))) {
			continue;
		}
		// Rewritten a redraw step at a time: between two a tuft leans by less than shows.
		if (const double turn = ctx.frame.ground().of(coord); ctx.frame.ground().redrawDue(turn, cache.uprightAtTurn)) {
			standUpright(cache, ctx.frame.ground().laidFor(turn));
		}
		const cedar::Primitives::WorldCamera camera = ctx.frame.cameraOf(coord);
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
