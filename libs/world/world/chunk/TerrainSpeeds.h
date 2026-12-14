#pragma once

// The walking speed modifier of the terrain at a point, read from the tile there. Each surface's
// modifier is resolved once, when the definitions load (assets::groundSpeedModifiers): a land
// surface's from its ground def, Water's the pace a mover wades a fordable stream at.

#include "world/chunk/Chunk.h"

#include <cedar/math/Types.h>

#include <array>
#include <cstddef>

namespace world {

	class ChunkManager;

	/// A speed modifier for every surface, by its id.
	using SurfaceSpeedModifiers = std::array<float, static_cast<std::size_t>(Surface::Count)>;

	class TerrainSpeeds {
	  public:
		TerrainSpeeds(const ChunkManager& chunks, SurfaceSpeedModifiers modifiers);

		/// The modifier of the tile's own surface under `meters`, with no blending between surfaces; 1 where no
		/// chunk is ready there.
		[[nodiscard]] float speedModifierAt(cedar::Vec2 meters) const;

	  private:
		const ChunkManager&	  chunks;
		SurfaceSpeedModifiers modifiers;
	};

} // namespace world
