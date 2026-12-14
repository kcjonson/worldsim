#pragma once

// Every surface's walking speed modifier, resolved from the loaded definitions once at load, for
// world::TerrainSpeeds to read per mover per frame.

#include <world/chunk/TerrainSpeeds.h>

namespace assets {

	class AssetRegistry;

	/// Each ground def's speedModifier by its surface, and Water's `wadingSpeedModifier` (a mover wades a
	/// fordable stream). A surface no ground def paints walks at 1.
	[[nodiscard]] world::SurfaceSpeedModifiers groundSpeedModifiers(const AssetRegistry& registry, float wadingSpeedModifier);

} // namespace assets
