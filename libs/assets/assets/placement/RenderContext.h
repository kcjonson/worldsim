#pragma once

// Shared per-frame inputs for the entity render paths. The orchestrator
// (EntityRenderer::renderFrame) builds one RenderContext after bumping the
// frame counter and threads it through every sub-renderer, so they all see the
// same camera, viewport, and frame. Mutable inout state (uniforms, stats) stays
// in separate by-reference params; this struct is read-only.

#include "assets/placement/DrawBound.h"
#include "assets/placement/EntitySprite.h"
#include "assets/placement/PlacementExecutor.h"
#include "assets/placement/RenderFrame.h"
#include "world/camera/WorldCamera.h"
#include "world/chunk/ChunkCoordinate.h"

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace assets {

/// Read-only per-frame render inputs shared by all entity render paths.
struct RenderContext {
	const assets::PlacementExecutor&		   executor;
	// The placed chunks in view (ChunkManager::viewChunks), row by row: the only chunks a frame walks.
	std::span<const world::ChunkCoordinate>	   viewChunks;
	const std::vector<assets::EntitySprite>*   dynamicEntities; // may be null
	const RenderFrame&						   frame;
	// What the frame can show, in the render frame: every path culls against it as it culls against the view.
	const DrawBound&						   drawBound;
	// Where the dynamic entities' positions are measured from, in the render frame.
	glm::vec2								   dynamicOrigin{0.0F, 0.0F};
};

/// The least a visible rect is padded by, so an entity straddling the screen edge isn't culled.
inline constexpr float kMinCullMarginMeters = 2.0F;

/// The padding for culling entities by their origin: the farthest any non-groundcover template
/// draws from its origin (AssetRegistry::maxReachMeters), never under kMinCullMarginMeters.
/// Without the reach, a wide crown whose origin is outside the view is dropped while on screen.
[[nodiscard]] inline float entityCullMarginMeters(float maxReachMeters) {
	return std::max(maxReachMeters, kMinCullMarginMeters);
}

}  // namespace assets
