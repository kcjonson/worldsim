#include "world/chunk/GroundMacro.h"

#include "world/chunk/NoiseLattice.h"
#include "world/coordinates/Nanometers.h"
#include "world/generation/GroveField.h"

#include <random/HashNoise.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <optional>

namespace world {

	namespace {

		constexpr uint32_t kSaltGroundMacro = 0x3AC20001U;
		// Read off the noise lattice, whose points are zeros of gradient noise and fall on even meters.
		constexpr float kNoisePhaseM = 0.5F;
		// One octave of gradient noise stays within about +-0.7; the value channels map that to 0..1.
		constexpr float kValueRange = 0.7F;
		// The mix's octaves and how far its 0.5-centered sum is stretched toward the dry and lush ends.
		constexpr float kMixCoarseWeight = 0.65F;
		constexpr float kMixFineWeight = 0.35F;
		constexpr float kMixContrast = 1.2F;

		uint32_t fieldSeed(uint64_t worldSeed, int32_t field) {
			return foundation::hash3(
				static_cast<int32_t>(kSaltGroundMacro), static_cast<int32_t>(worldSeed >> 32U), field, static_cast<uint32_t>(worldSeed)
			);
		}

		uint8_t unitByte(float v) {
			return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0F, 1.0F) * 255.0F));
		}

	} // namespace

	void fillGroundMacro(
		const WorldGrid& grid, ChunkCoordinate coord, uint64_t worldSeed, std::span<const float> canopyCover, std::span<uint8_t> rgba
	) {
		assert(rgba.size() == kGroundMacroBytes);
		assert(canopyCover.size() == static_cast<size_t>(kGroundMacroSide) * kGroundMacroSide);
		const int64_t	 originX = static_cast<int64_t>(coord.column()) * kChunkSize;
		const int64_t	 originY = static_cast<int64_t>(coord.row()) * kChunkSize;
		auto octave = [&](int32_t wavelengthM, int32_t field) {
			return NoiseOctaveGrid({
				.lattice = grid.lattice(wavelengthM),
				.chunk = coord,
				.side = kGroundMacroSide,
				.stepM = kGroundMacroMetersPerTexel,
				.phaseM = kNoisePhaseM,
				.seed = fieldSeed(worldSeed, field),
			});
		};
		const NoiseOctaveGrid mixCoarse = octave(kGroundMacroMixWavelengthsM[0], 0);
		const NoiseOctaveGrid mixFine = octave(kGroundMacroMixWavelengthsM[1], 1);
		const NoiseOctaveGrid mid = octave(kGroundMacroMidWavelengthM, 2);
		const NoiseOctaveGrid fine = octave(kGroundMacroFineWavelengthM, 3);
		std::optional<grove::SheetGroveField> sheetGrove;
		if (grid.wraps()) {
			sheetGrove.emplace(grid, worldSeed);
		}
		auto canopy = [&](int32_t i, int32_t j, float cover) {
			const int64_t texelX = originX + static_cast<int64_t>(i) * kGroundMacroMetersPerTexel;
			const int64_t texelY = originY + static_cast<int64_t>(j) * kGroundMacroMetersPerTexel;
			if (sheetGrove) {
				return sheetGrove->canopyWeight(texelX * nanometers::kPerMeter, texelY * nanometers::kPerMeter, cover);
			}
			return grove::canopyWeight(static_cast<float>(texelX), static_cast<float>(texelY), worldSeed, cover);
		};

		for (int32_t j = 0; j < kGroundMacroSide; ++j) {
			uint8_t* row = rgba.data() + static_cast<size_t>(j) * kGroundMacroSide * 4;
			for (int32_t i = 0; i < kGroundMacroSide; ++i) {
				const float mix = kMixCoarseWeight * mixCoarse.at(i, j) + kMixFineWeight * mixFine.at(i, j);
				uint8_t*	texel = row + static_cast<size_t>(i) * 4;
				texel[0] = unitByte(0.5F + kMixContrast * mix);
				texel[1] = unitByte(0.5F + 0.5F * mid.at(i, j) / kValueRange);
				texel[2] = unitByte(0.5F + 0.5F * fine.at(i, j) / kValueRange);
				texel[3] = unitByte(canopy(i, j, canopyCover[static_cast<size_t>(j) * kGroundMacroSide + static_cast<size_t>(i)]));
			}
		}
	}

} // namespace world
