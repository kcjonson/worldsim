#include "GroundcoverRenderer.h"

#include "assets/AssetRegistry.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkMemory.h"
#include "world/rendering/GroundcoverUniforms.h"

#include <algorithm>
#include <cedar/primitives/Primitives.h>
#include <cmath>
#include <cstddef>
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
		for (const VariantTufts& tufts : variants) {
			bytes += world::vectorBytes(tufts.instances) + world::vectorBytes(tufts.taken);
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

	/// The chunk's share of the draw variantAt() makes, the same for all its tufts.
	uint32_t chunkDrawsOf(const world::ChunkCoordinate& chunk) {
		return static_cast<uint32_t>((chunk.key() >> 32U) * 0x9E3779B9U + chunk.key());
	}

	/// The variant of the tuft at `place`, in metres from its chunk's middle: from its quarter-metre cell in the chunk,
	/// so a chunk rebuilds identically and a removed tuft is found again.
	uint32_t variantAt(uint32_t chunkDraws, glm::vec2 place, uint32_t variantCount) {
		constexpr float kVariantCellMeters = 0.25F;
		const auto		column = static_cast<uint32_t>(static_cast<int32_t>(std::floor(place.x / kVariantCellMeters))) + chunkDraws;
		const auto		row = static_cast<uint32_t>(static_cast<int32_t>(std::floor(place.y / kVariantCellMeters)));
		return ((column * 73856093U) ^ (row * 19349663U)) % variantCount;
	}
} // namespace

GroundcoverRenderer::GroundcoverRenderer(assets::PlacementExecutor& placement)
	: executor(placement),
	  removals(placement.followRemovals()) {}

void GroundcoverRenderer::VariantTufts::dropTaken() {
	const auto before = [](glm::vec2 one, glm::vec2 other) {
		return one.x != other.x ? one.x < other.x : one.y < other.y;
	};
	std::ranges::sort(taken, before);
	std::vector<bool> dropped(taken.size()); // two tufts can stand on one spot, and each removal takes one of them
	std::erase_if(instances, [&](const cedar::InstanceData& instance) {
		const glm::vec2 place = instance.worldPosition;
		for (auto at = std::ranges::lower_bound(taken, place, before); at != taken.end() && *at == place; ++at) {
			if (const auto removal = static_cast<size_t>(at - taken.begin()); !dropped[removal]) {
				dropped[removal] = true;
				return true;
			}
		}
		return false;
	});
	taken.clear();
}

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

void GroundcoverRenderer::buildGroundcoverChunk(const world::ChunkCoordinate& coord, GroundcoverChunkCache& cache) {
	const auto* index = executor.getChunkIndex(coord);
	if (index == nullptr) {
		return;
	}
	auto&		   registry = assets::AssetRegistry::Get();
	const uint32_t chunkDraws = chunkDrawsOf(coord);
	// Looked up only where the name changes: a chunk can hold 150,000 tufts, nearly all of one def
	const std::string*		   lookedUp = nullptr;
	std::vector<VariantTufts>* variants = nullptr; // null where `lookedUp` isn't groundcover
	index->forEach([&](const assets::PlacedEntity& placed) {
		const auto* e = &placed;
		if (lookedUp == nullptr || *lookedUp != e->defName) {
			lookedUp = &e->defName;
			const auto* def = registry.getDefinition(e->defName);
			variants = def != nullptr && def->role == assets::AssetRole::Groundcover ? &cache.byDef[e->defName] : nullptr;
			if (variants != nullptr) {
				variants->resize(std::max<uint32_t>(1, def->variantCount));
			}
		}
		if (variants == nullptr) {
			return;
		}
		// Kept from the chunk's middle, so the list never changes as the camera moves.
		const glm::vec2 local(e->offset.meters());
		if (!cache.bounds.has_value()) {
			cache.bounds = assets::VisibleBounds{local.x, local.x, local.y, local.y};
		}
		cache.bounds->minX = std::min(cache.bounds->minX, local.x);
		cache.bounds->maxX = std::max(cache.bounds->maxX, local.x);
		cache.bounds->minY = std::min(cache.bounds->minY, local.y);
		cache.bounds->maxY = std::max(cache.bounds->maxY, local.y);
		(*variants)[variantAt(chunkDraws, local, static_cast<uint32_t>(variants->size()))].instances.emplace_back(
			cedar::Vec2(local.x, local.y), e->rotation, e->scale, cedar::Color(e->colorTint)
		);
	});
}

void GroundcoverRenderer::dropRemovedTufts() {
	// Each list is swept once however many went from it, since a bared site takes thousands at once.
	std::vector<VariantTufts*> toSweep;
	executor.readRemovals(removals, [&](const assets::PlacementExecutor::RemovedEntity& removed) {
		const auto chunk = m_groundcoverChunkCache.find(removed.coord);
		if (chunk == m_groundcoverChunkCache.end()) {
			return;
		}
		const auto variants = chunk->second.byDef.find(removed.defName);
		if (variants == chunk->second.byDef.end()) {
			return;
		}
		const glm::vec2 place(removed.storedOffset.meters());
		VariantTufts&	tufts = variants->second[variantAt(chunkDrawsOf(removed.coord), place, static_cast<uint32_t>(variants->second.size()))];
		if (tufts.taken.empty()) {
			toSweep.push_back(&tufts);
		}
		tufts.taken.push_back(place);
	});
	for (VariantTufts* tufts : toSweep) {
		tufts->dropTaken();
	}
}

void GroundcoverRenderer::standUpright(GroundcoverChunkCache& cache, double turn) {
	const auto since = static_cast<float>(world::turnPast(cache.uprightAtTurn, turn));
	for (auto& [defName, buckets] : cache.byDef) {
		for (VariantTufts& tufts : buckets) {
			for (cedar::InstanceData& instance : tufts.instances) {
				instance.rotation -= since;
			}
		}
	}
	cache.uprightAtTurn = turn;
}

void GroundcoverRenderer::render(const assets::RenderContext& ctx, RenderStats& stats) {
	// Before anything can return, so the removals are read at every zoom and wherever the view is.
	dropRemovedTufts();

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
		if (executor.getChunkIndex(coord) == nullptr) {
			continue; // not placed yet
		}
		const auto [kept, added] = m_groundcoverChunkCache.try_emplace(coord);
		GroundcoverChunkCache& cache = kept->second;
		if (added) {
			buildGroundcoverChunk(coord, cache);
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
				const std::vector<cedar::InstanceData>& inst = buckets[v].instances;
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
