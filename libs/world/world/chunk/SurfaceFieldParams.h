#pragma once

// How far and how finely the edges between land surfaces wander: the settings of the land field (SurfaceField.h), which the
// globe's ground (world/globe) reads too.

#include "world/Surface.h"
#include "world/chunk/ThinFeatureGuard.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace world {

	inline constexpr int   kWarpFineOctaves = 4;
	inline constexpr int   kWarpLowOctaves = 2;
	inline constexpr float kWarpLowGain = 0.5F;
	/// The warp's noise is read this far off the tile grid on both axes. Gradient noise
	/// is zero at its lattice points, which at whole-meter wavelengths sit on tile
	/// corners (the finer octaves' on every one), and tile corners are where unwarped
	/// edges run: the wobble would be pinned to the grid there.
	inline constexpr float kWarpNoisePhaseM = 0.375F;

	/// Per-purpose noise seeds of the warp, from the world seed: one per term, whose
	/// noise pair gives the offset's x and y.
	struct SurfaceFieldSeeds {
		uint32_t fine = 0;
		uint32_t low = 0;
	};

	[[nodiscard]] SurfaceFieldSeeds surfaceFieldSeeds(uint64_t worldSeed);

	struct SurfaceFieldParams {
		/// Warp amplitude, meters, of the fine (bank) and low-frequency terms, by surface
		/// id: the upper surface of an edge sets its character (D16 step 2).
		std::array<float, kSurfaceCount> warpFineM{};
		std::array<float, kSurfaceCount> warpLowM{};
		/// Nominal cell sizes of the warp's lattices in whole meters (landWavelength).
		/// A size that doesn't divide the sheet's width takes the nearest that closes round
		/// it east to west (WorldGrid::lattice).
		int32_t warpFineWavelengthM = 4;
		int32_t warpLowWavelengthM = 26;
		/// Amplitude kept per octave of the fine term: above 0.5 its 1 m and 0.5 m
		/// octaves are strong enough to make a lone tile lopsided.
		float warpFineGain = 0.6F;
		/// Thin-feature guard (D16 step 1).
		float			  thinFloor = kThinFeatureFloor;
		float			  thinCeil = kThinFeatureCeil;
		SurfaceFieldSeeds seeds{};
	};

	/// A tunable wavelength (meters) as the whole meters the lattice is asked for, at least 1.
	[[nodiscard]] int32_t landWavelength(float meters);

	/// The shader drops a fine warp octave whose wavelength is under this many pixels
	/// (D16 step 7): it would wiggle an edge by a fraction of a pixel at a period of a
	/// few pixels, which reads as anti-aliasing noise, not shape.
	inline constexpr float kLandLodMinWavelengthPx = 4.0F;

	/// How many of the kWarpFineOctaves the shader sums at this pixel size, finest
	/// dropped first (the kept ones weigh what they do in the full sum). Only the
	/// picture uses it: evaluateSurfaceField always sums all of them.
	[[nodiscard]] int landWarpFineOctaves(float metersPerPixel, int32_t fineWavelengthM);

	/// The field's live tunables (terrain/land/*), registered with their defaults on
	/// first use. Game thread only, like cedar::Tunables.
	struct SurfaceFieldTunables {
		std::array<const float*, kSurfaceCount> warpFineM{};
		std::array<const float*, kSurfaceCount> warpLowM{};
		const float*							warpFineWavelengthM = nullptr;
		const float*							warpLowWavelengthM = nullptr;
		const float*							warpFineGain = nullptr;
		const float*							thinFloor = nullptr;
		const float*							thinCeil = nullptr;

		static const SurfaceFieldTunables& get();

		/// The current values, for an evaluation.
		[[nodiscard]] SurfaceFieldParams params(uint64_t worldSeed) const;
	};

	/// The defaults the tunables register, without the registry.
	[[nodiscard]] SurfaceFieldParams defaultSurfaceFieldParams(uint64_t worldSeed);

} // namespace world
