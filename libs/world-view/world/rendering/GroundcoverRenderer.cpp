#include "GroundcoverRenderer.h"

#include "assets/AssetRegistry.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkMemory.h"
#include "world/rendering/GroundcoverUniforms.h"

#include <algorithm>
#include <array>
#include <cedar/primitives/Primitives.h>
#include <cmath>
#include <cstddef>
#include <glm/vec2.hpp>
#include <numeric>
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

	/// The variant of the tuft at `place`, in metres from its chunk's middle: from its quarter-metre cell in the chunk,
	/// so a chunk rebuilds identically and a removed tuft is found again.
	size_t variantAt(const world::ChunkCoordinate& chunk, glm::vec2 place, size_t variantCount) {
		constexpr float kVariantCellMeters = 0.25F;
		const auto		chunkDraws = static_cast<uint32_t>((chunk.key() >> 32U) * 0x9E3779B9U + chunk.key());
		const auto		column = static_cast<uint32_t>(static_cast<int32_t>(std::floor(place.x / kVariantCellMeters))) + chunkDraws;
		const auto		row = static_cast<uint32_t>(static_cast<int32_t>(std::floor(place.y / kVariantCellMeters)));
		return ((column * 73856093U) ^ (row * 19349663U)) % static_cast<uint32_t>(variantCount);
	}

	/// Always from the place as an instance holds it: the offset it was made from can round over a border.
	size_t subRegionAt(glm::vec2 place) {
		return static_cast<size_t>(assets::subChunkIndexOf(glm::dvec2(place)));
	}
} // namespace

GroundcoverRenderer::GroundcoverRenderer(assets::PlacementExecutor& placement)
	: executor(placement),
	  removals(placement.followRemovals()) {}

void GroundcoverRenderer::VariantTufts::groupBySubRegion() {
	starts.fill(0);
	for (const cedar::InstanceData& instance : instances) {
		++starts[subRegionAt(instance.worldPosition) + 1];
	}
	std::partial_sum(starts.begin(), starts.end(), starts.begin());
	auto							 next = starts;
	std::vector<cedar::InstanceData> grouped(instances.size());
	for (const cedar::InstanceData& instance : instances) {
		grouped[next[subRegionAt(instance.worldPosition)]++] = instance;
	}
	instances = std::move(grouped);
}

void GroundcoverRenderer::VariantTufts::take(glm::vec2 place) {
	const size_t region = subRegionAt(place);
	for (uint32_t tuft = starts[region]; tuft < starts[region + 1]; ++tuft) {
		if (instances[tuft].worldPosition == place && std::ranges::find(taken, tuft) == taken.end()) {
			taken.push_back(tuft);
			return;
		}
	}
}

void GroundcoverRenderer::VariantTufts::closeGaps() {
	if (taken.empty()) {
		return;
	}
	std::ranges::sort(taken);
	uint32_t takenBefore = 0;
	for (uint32_t& start : starts) {
		while (takenBefore < taken.size() && taken[takenBefore] < start) {
			++takenBefore;
		}
		start -= takenBefore;
	}
	size_t kept = taken.front();
	for (size_t gap = 0; gap < taken.size(); ++gap) {
		const size_t nextGap = gap + 1 < taken.size() ? taken[gap + 1] : instances.size();
		for (size_t tuft = static_cast<size_t>(taken[gap]) + 1; tuft < nextGap; ++tuft) {
			instances[kept++] = instances[tuft];
		}
	}
	instances.resize(kept);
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
	auto& registry = assets::AssetRegistry::Get();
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
		// Kept from the chunk's middle, so the list never changes as the camera moves.
		const glm::vec2 local(e->offset.meters());
		if (!cache.bounds.has_value()) {
			cache.bounds = assets::VisibleBounds{local.x, local.x, local.y, local.y};
		}
		cache.bounds->minX = std::min(cache.bounds->minX, local.x);
		cache.bounds->maxX = std::max(cache.bounds->maxX, local.x);
		cache.bounds->minY = std::min(cache.bounds->minY, local.y);
		cache.bounds->maxY = std::max(cache.bounds->maxY, local.y);
		buckets[variantAt(coord, local, buckets.size())].instances.emplace_back(
			cedar::Vec2(local.x, local.y), e->rotation, e->scale, cedar::Color(e->colorTint)
		);
	});
	for (auto& [defName, buckets] : cache.byDef) {
		for (VariantTufts& tufts : buckets) {
			tufts.groupBySubRegion();
		}
	}
}

void GroundcoverRenderer::dropRemovedTufts() {
	// Closed up once each however many went, since a bared site takes thousands at once.
	std::vector<VariantTufts*> gapped;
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
		VariantTufts&	tufts = variants->second[variantAt(removed.coord, place, variants->second.size())];
		if (tufts.taken.empty()) {
			gapped.push_back(&tufts);
		}
		tufts.take(place);
	});
	for (VariantTufts* tufts : gapped) {
		tufts->closeGaps();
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
