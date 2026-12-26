#include "world/chunk/SurfaceFieldParams.h"

#include <debug/Tunables.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace world {

	namespace {

		constexpr uint8_t kWater = static_cast<uint8_t>(Surface::Water);

		// By surface id. Grass and soil edges wobble at the bank scale, rock outcrops keep a harder, lower-amplitude edge.
		constexpr std::array<float, kSurfaceCount> kWarpFineM = {{
			0.55F, // Grass
			0.55F, // Dirt
			0.55F, // Sand
			0.2F,  // Rock
			0.0F,  // Water, never painted
			0.45F, // Snow
			0.55F, // Mud
			0.55F, // GrassTall
			0.55F, // GrassShort
			0.55F, // GrassMeadow
		}};

	} // namespace

	const SurfaceFieldTunables& SurfaceFieldTunables::get() {
		static const SurfaceFieldTunables tunables = [] {
			SurfaceFieldTunables out;
			for (size_t id = 0; id < kSurfaceCount; ++id) {
				out.warpFineM[id] = id == kWater ? &kWarpFineM[id]
												 : cedar::Tunables::instance().add(
													   std::string("terrain/land/warpFine/") + surfaceToString(static_cast<Surface>(id)),
													   std::span<const float>(&kWarpFineM[id], 1)
												   );
			}
			return out;
		}();
		return tunables;
	}

	SurfaceFieldParams defaultSurfaceFieldParams() {
		return {.warpFineM = kWarpFineM};
	}

} // namespace world
