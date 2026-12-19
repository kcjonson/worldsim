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
#include <unordered_set>
#include <vector>

namespace assets {

/// Read-only per-frame render inputs shared by all entity render paths.
struct RenderContext {
	const assets::PlacementExecutor&		   executor;
	const std::unordered_set<world::ChunkCoordinate>& processedChunks;
	const std::vector<assets::EntitySprite>*   dynamicEntities; // may be null
	const RenderFrame&						   frame;
	uint64_t								   frameCounter = 0;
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

/// Compute the visible world rect from camera + viewport, padded by `margin`
/// meters so entities straddling the screen edge aren't culled. Identical math
/// across all render paths (was copy-pasted; now one source of truth).
[[nodiscard]] inline VisibleBounds
computeVisibleBounds(const world::WorldCamera& camera, int vpW, int vpH, float pixelsPerMeter, float margin = kMinCullMarginMeters) {
	const float camX = camera.position().x;
	const float camY = camera.position().y;
	const float scale = pixelsPerMeter * camera.zoom();
	const float viewWorldW = static_cast<float>(vpW) / scale;
	const float viewWorldH = static_cast<float>(vpH) / scale;
	return {
		camX - (viewWorldW * 0.5F) - margin,
		camX + (viewWorldW * 0.5F) + margin,
		camY - (viewWorldH * 0.5F) - margin,
		camY + (viewWorldH * 0.5F) + margin
	};
}

}  // namespace assets
