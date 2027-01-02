#pragma once

// CPU-side bake of placed entities into sub-chunk vertex arrays, in metres from the chunk's middle.
// Runs as a chunk job when a placed chunk enters the view (worldview::ViewBakes), or on the
// render thread for the re-bake of one sub-region a short static was removed from or marked in;
// GL upload lives in BakedChunkRenderer. Touches no GL state.

#include "assets/placement/FloraRouting.h"
#include "assets/placement/SpatialIndex.h"
#include "assets/placement/SubChunkGrid.h"
#include "world/chunk/ChunkCoordinate.h"

#include <cedar/graphics/Color.h>
#include <cedar/math/Types.h>
#include <cedar/vector/Tessellator.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace assets {

/// Only statics of a def that routes short (FloraRouting.h) are baked. They can stop
/// rendering as geometry once blades shrink below ~kImpostorCutoffPx on screen; the
/// ground texture carries the appearance at that distance, keeping
/// far-zoom triangle count independent of grass density. Tall occluders
/// (PlacedEntity::isTallOccluder) are excluded from the bake and drawn live in the
/// Y-sorted upright stream (WorldDepthSort) so they interleave with colonists by
/// ground-contact Y.
inline constexpr float kImpostorCutoffPx = 3.0F; // on-screen height where short flora fades out

/// How much of short flora `heightMeters` tall shows, from 0 to 1: whole at twice kImpostorCutoffPx on the screen.
[[nodiscard]] inline float shortFloraAlpha(float heightMeters, float pixelsPerMeter) {
	return std::clamp((heightMeters * pixelsPerMeter - kImpostorCutoffPx) / kImpostorCutoffPx, 0.0F, 1.0F);
}

/// Per-vertex data: position (Vec2) + color (Color) = 24 bytes
struct BakedVertex {
	cedar::Vec2  position; // metres from the middle of its chunk
	cedar::Color color;	// Pre-tinted color
};
static_assert(sizeof(BakedVertex) == 24, "BakedVertex must be 24 bytes");

/// CPU-side mesh for one height bucket of one sub-region
struct BakedMeshCPU {
	std::vector<BakedVertex> vertices;
	std::vector<uint32_t>	 indices;
	uint32_t				 entityCount = 0;
	float					 maxEntityHeight = 0.0F; // tallest entity (meters), drives the zoom cutoff
};

/// CPU-side mesh for one sub-region, ready for GL upload
struct BakedSubChunkCPUData {
	BakedMeshCPU floraMesh;										  // Baked short flora for this sub-region
	float		 minX = 0, minY = 0, maxX = 0, maxY = 0; // culling bounds, metres from the middle of its chunk
};

/// CPU-side meshes for a whole chunk
struct BakedChunkCPUData {
	std::array<BakedSubChunkCPUData, kSubChunkCount> subChunks;
	uint32_t										 totalEntityCount = 0;
};

/// Resolves a placed entity to the template mesh it draws (its templateId), or null to
/// leave it out of the bake. Must be safe to call from the thread running the bake.
using TemplateLookup = std::function<const cedar::TessellatedMesh*(const assets::PlacedEntity&)>;

/// Transform one chunk's placed entities into sub-chunk vertex arrays, measured from the chunk's middle.
[[nodiscard]] BakedChunkCPUData bakeChunkEntities(
	const std::vector<const assets::PlacedEntity*>& entities,
	const TemplateLookup& getTemplate
);

/// One sub-region of a chunk baked again from what its index holds now: the re-bake after a
/// short static in it was removed or marked (PlacementExecutor::staticEdits), a sixty-fourth of the chunk's.
[[nodiscard]] BakedSubChunkCPUData bakeSubChunkEntities(
	const assets::SpatialIndex& index,
	int subIndex,
	const TemplateLookup& getTemplate
);

} // namespace assets
