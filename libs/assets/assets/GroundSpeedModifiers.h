#pragma once

// Every land surface's walking speed modifier, resolved from the loaded definitions once at load, for
// world::TerrainSpeeds to read per mover per frame.

#include <world/chunk/TerrainSpeeds.h>

namespace assets {

	class AssetRegistry;

	/// Each ground def's speedModifier by its surface, the defs taken in name order so the one that paints a
	/// surface is the one that sets its pace when two claim it. A surface no ground def paints walks at 1, and
	/// so does one whose modifier is not a positive number (the asset validator names that def).
	[[nodiscard]] world::SurfaceSpeedModifiers groundSpeedModifiers(const AssetRegistry& registry);

} // namespace assets
