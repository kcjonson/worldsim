#pragma once

// How far the finest part of an edge between land surfaces wanders. The globe's ground (world/globe/GroundWobble.h) and its
// picture both read it.

#include "world/Surface.h"

#include <array>

namespace world {

	struct SurfaceFieldParams {
		/// Metres, by surface id: the upper surface of an edge sets its character.
		std::array<float, kSurfaceCount> warpFineM{};
	};

	/// The picture drops a wave of the edge that is under this many pixels long: it would wiggle an edge by a fraction of a
	/// pixel at a period of a few, which reads as anti-aliasing noise, not shape.
	inline constexpr float kLandLodMinWavelengthPx = 4.0F;

	/// The live tunables (terrain/land/warpFine/<Surface>), registered with their defaults on first use. Game thread only,
	/// like cedar::Tunables.
	struct SurfaceFieldTunables {
		std::array<const float*, kSurfaceCount> warpFineM{};

		static const SurfaceFieldTunables& get();
	};

	/// The defaults the tunables register, without the registry.
	[[nodiscard]] SurfaceFieldParams defaultSurfaceFieldParams();

} // namespace world
