#pragma once

// The walking speed modifier of the terrain at a point, as the player sees it: inside the waterline
// rings (the water nav reads) a mover wades, and elsewhere he walks at the pace of the land surface
// drawn there. Each surface's modifier is resolved once, when the definitions load
// (assets::groundSpeedModifiers); the wading pace comes from the terrain config.

#include "world/chunk/Chunk.h"
#include "world/chunk/SurfaceField.h"
#include "world/coordinates/WorldPoint.h"

#include <cedar/math/Types.h>

#include <array>

namespace world {

	class ChunkManager;

	/// A walking speed modifier for every land surface, by its id. Water's entry is never read: wading is
	/// being inside the waterline, not a surface.
	using SurfaceSpeedModifiers = std::array<float, kSurfaceCount>;

	/// The land surface drawn at `meters`, a point of `chunk`'s square: the surface field the ground is
	/// painted from, so it is never Water. `meters` are in the play frame. Game thread only (the field's tunables).
	[[nodiscard]] Surface drawnSurfaceAt(const Chunk& chunk, cedar::Vec2 meters);

	class TerrainSpeeds {
	  public:
		TerrainSpeeds(const ChunkManager& chunks, SurfaceSpeedModifiers landModifiers, float wadingModifier);

		/// The wading modifier inside the waterline at `point`, else the drawn surface's; 1 where no chunk
		/// is ready there. Game thread only.
		[[nodiscard]] float speedModifierAt(WorldPoint point) const;

	  private:
		const ChunkManager&	  chunks;
		SurfaceSpeedModifiers landModifiers;
		float				  wadingModifier;
	};

} // namespace world
