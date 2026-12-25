#include "world/chunk/SurfaceFieldParams.h"

#include <debug/Tunables.h>
#include <random/HashNoise.h>

#include <algorithm>
#include <cmath>
#include <span>
#include <string>

namespace world {

	namespace {

		constexpr uint8_t kWater = static_cast<uint8_t>(Surface::Water);

		struct EdgeDefaults {
			float fineM;
			float lowM;
		};

		// By surface id. Grass and soil edges wobble at the bank scale, rock
		// outcrops keep a harder, lower-amplitude edge. The waterline's 0.25 m at 6 m
		// (D6) barely bends a 2-4 tile straight run of a small patch; 0.55 m at 4 m
		// does, and the low term moves whole edges less than the shore's 1.2 m.
		constexpr std::array<EdgeDefaults, kSurfaceCount> kEdgeDefaults = {{
			{0.55F, 0.7F}, // Grass
			{0.55F, 0.7F}, // Dirt
			{0.55F, 0.7F}, // Sand
			{0.2F, 0.4F},  // Rock
			{0.0F, 0.0F},  // Water, never painted
			{0.45F, 0.7F}, // Snow
			{0.55F, 0.7F}, // Mud
			{0.55F, 0.7F}, // GrassTall
			{0.55F, 0.7F}, // GrassShort
			{0.55F, 0.7F}, // GrassMeadow
		}};
		// The scalar defaults are SurfaceFieldParams' own initializers.
		constexpr SurfaceFieldParams kDefaults{};
		constexpr int32_t			 kMaxWavelengthM = 4096;

		// Distinct from the waterline's salts, so a land edge never wobbles in step
		// with the shore beside it (D15).
		constexpr uint32_t kSaltFine = 0x1A4D0001U;
		constexpr uint32_t kSaltLow = 0x1A4D0002U;

		uint32_t purposeSeed(uint64_t worldSeed, uint32_t salt) {
			return foundation::hash3(
				static_cast<int32_t>(salt), static_cast<int32_t>(worldSeed >> 32U), 0, static_cast<uint32_t>(worldSeed)
			);
		}

	} // namespace

	SurfaceFieldSeeds surfaceFieldSeeds(uint64_t worldSeed) {
		return {purposeSeed(worldSeed, kSaltFine), purposeSeed(worldSeed, kSaltLow)};
	}

	int32_t landWavelength(float meters) {
		return static_cast<int32_t>(std::clamp(std::lround(meters), 1L, static_cast<long>(kMaxWavelengthM)));
	}

	int landWarpFineOctaves(float metersPerPixel, int32_t fineWavelengthM) {
		const float shortest = kLandLodMinWavelengthPx * metersPerPixel;
		float		wavelength = static_cast<float>(fineWavelengthM);
		int			octaves = 0;
		while (octaves < kWarpFineOctaves && wavelength >= shortest) {
			++octaves;
			wavelength *= 0.5F;
		}
		return octaves;
	}

	const SurfaceFieldTunables& SurfaceFieldTunables::get() {
		static const SurfaceFieldTunables tunables = [] {
			static constexpr float kNoWarp = 0.0F;
			cedar::Tunables&	   registry = cedar::Tunables::instance();
			auto				   add = [&registry](const std::string& name, float value) {
				  return registry.add(name, std::span<const float>(&value, 1));
			};
			SurfaceFieldTunables out;
			for (size_t id = 0; id < kSurfaceCount; ++id) {
				if (id == kWater) {
					out.warpFineM[id] = &kNoWarp;
					out.warpLowM[id] = &kNoWarp;
					continue;
				}
				const std::string surface = surfaceToString(static_cast<Surface>(id));
				out.warpFineM[id] = add("terrain/land/warpFine/" + surface, kEdgeDefaults[id].fineM);
				out.warpLowM[id] = add("terrain/land/warpLow/" + surface, kEdgeDefaults[id].lowM);
			}
			out.warpFineWavelengthM = add("terrain/land/warpFineWavelength", static_cast<float>(kDefaults.warpFineWavelengthM));
			out.warpLowWavelengthM = add("terrain/land/warpLowWavelength", static_cast<float>(kDefaults.warpLowWavelengthM));
			out.warpFineGain = add("terrain/land/warpFineGain", kDefaults.warpFineGain);
			out.thinFloor = add("terrain/land/thinFloor", kDefaults.thinFloor);
			out.thinCeil = add("terrain/land/thinCeil", kDefaults.thinCeil);
			return out;
		}();
		return tunables;
	}

	SurfaceFieldParams SurfaceFieldTunables::params(uint64_t worldSeed) const {
		SurfaceFieldParams out;
		for (size_t id = 0; id < kSurfaceCount; ++id) {
			out.warpFineM[id] = *warpFineM[id];
			out.warpLowM[id] = *warpLowM[id];
		}
		out.warpFineWavelengthM = landWavelength(*warpFineWavelengthM);
		out.warpLowWavelengthM = landWavelength(*warpLowWavelengthM);
		out.warpFineGain = *warpFineGain;
		out.thinFloor = *thinFloor;
		out.thinCeil = *thinCeil;
		out.seeds = surfaceFieldSeeds(worldSeed);
		return out;
	}

	SurfaceFieldParams defaultSurfaceFieldParams(uint64_t worldSeed) {
		SurfaceFieldParams out;
		for (size_t id = 0; id < kSurfaceCount; ++id) {
			out.warpFineM[id] = kEdgeDefaults[id].fineM;
			out.warpLowM[id] = kEdgeDefaults[id].lowM;
		}
		out.seeds = surfaceFieldSeeds(worldSeed);
		return out;
	}

} // namespace world
