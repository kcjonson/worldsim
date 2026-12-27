#pragma once

// The grid of sub-regions a chunk's short statics are grouped by: what the baked mesh is culled
// and re-baked by, what PlacementExecutor counts its edits by, and what the groundcover lists are
// in order of (GroundcoverRenderer).

#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>

namespace assets {

/// A chunk is cut into 8 x 8 squares round its middle, those at the edge going on as far as the chunk does.
/// They are the granularity of view-frustum culling for baked entities.
inline constexpr int kSubChunkGridSize = 8;
inline constexpr float kSubChunkWorldSize = 64.0F;
inline constexpr int kSubChunkCount = kSubChunkGridSize * kSubChunkGridSize;

/// The sub-region a static `inChunk` metres from its chunk's middle belongs to.
[[nodiscard]] inline int subChunkIndexOf(glm::dvec2 inChunk) {
	const auto along = [](double meters) {
		return std::clamp(static_cast<int>(std::floor(meters / kSubChunkWorldSize)) + kSubChunkGridSize / 2, 0, kSubChunkGridSize - 1);
	};
	return along(inChunk.y) * kSubChunkGridSize + along(inChunk.x);
}

/// Where one lies along an axis, by its column or its row.
struct SubChunkSpan {
	float low = 0.0F;
	float high = 0.0F;
};
[[nodiscard]] inline SubChunkSpan subChunkSpan(int columnOrRow) {
	constexpr float kPastAnyChunk = 2000.0F;
	const float		low = static_cast<float>(columnOrRow - kSubChunkGridSize / 2) * kSubChunkWorldSize;
	return {
		.low = columnOrRow == 0 ? -kPastAnyChunk : low,
		.high = columnOrRow == kSubChunkGridSize - 1 ? kPastAnyChunk : low + kSubChunkWorldSize,
	};
}

} // namespace assets
