#pragma once

// StandingFlora - A chunk's baked short flora (assets/placement/BakedEntityMesh.h) with what keeps it upright on a
// turned view: each vertex's offset from the spot its plant stands on. The spot turns with the ground and the offset is
// only scaled (cedar::Primitives::BakedVertices::Upright). Touches no GL state, so it runs on a chunk worker.

#include "assets/placement/BakedEntityMesh.h"
#include "assets/placement/SpatialIndex.h"

#include <array>
#include <cstdint>
#include <vector>

namespace worldview {

	/// One entry a vertex of a sub-region's flora, in its order: the vertex's offset from its plant's spot in metres, as
	/// two half floats (glm::packHalf2x16).
	using StandingOffsets = std::vector<uint32_t>;

	struct ChunkFlora {
		assets::BakedChunkCPUData							 mesh;
		std::array<StandingOffsets, assets::kSubChunkCount> offsets;
	};
	[[nodiscard]] ChunkFlora bakeChunkFlora(const std::vector<const assets::PlacedEntity*>& entities, const assets::TemplateLookup& templates);

	struct SubChunkFlora {
		assets::BakedSubChunkCPUData mesh;
		StandingOffsets				 offsets;
	};
	[[nodiscard]] SubChunkFlora bakeSubChunkFlora(const assets::SpatialIndex& index, int subIndex, const assets::TemplateLookup& templates);

} // namespace worldview
