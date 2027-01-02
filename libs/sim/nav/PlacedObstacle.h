#pragma once

// What finds a placed entity's collider by position. The collider's outline itself, the one ring the
// nav mesh cuts, the clear-ground test reads and placed-obstacle collision pushes against, is
// NavInputBuilder.h's placedObstacleOutline.

#include <assets/AssetDefinition.h>
#include <assets/placement/PlacementExecutor.h>

#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace nav {

	// Pad added outward around a placed entity's Rect collider, in mm, in its local frame before
	// scale, so an agent clears it rather than grazing it. A Polygon collider is its points as
	// authored.
	constexpr std::int64_t kPlacedObstaclePadMm = 50;

	// The farthest any placed entity's padded collider can reach from its position, over the defs
	// `registry` holds: its recorded collider reach plus the pad's corner reach at the largest
	// placement scale of a colliding def. What finds placed obstacles by position (nav limits, static
	// collision) must look this far, so no collider is missed by construction.
	[[nodiscard]] float placedObstacleReachMeters(const assets::AssetRegistry& registry);

	// The collider of one filed in a placement index, as `registry` has its def now; null when it blocks nothing. An
	// installed item is in none, and may have several: placedObstacleColliders.
	[[nodiscard]] const assets::CollisionShape* colliderOfIndexedEntity(const assets::AssetRegistry& registry, const assets::PlacedEntity& entity);

	// PlacementExecutor::placedNear's, of those that have one.
	[[nodiscard]] std::vector<assets::PlacementExecutor::PlacedHit> placedObstaclesNear(
		const assets::PlacementExecutor& placement, const assets::AssetRegistry& registry, world::WorldPoint center, float radius
	);

} // namespace nav
