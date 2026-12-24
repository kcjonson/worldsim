#include "GroundLook.h"

#include <cedar/utils/Log.h>
#include <debug/Tunables.h>

#include <GL/glew.h>

#include <algorithm>
#include <cmath>

namespace worldview {

	namespace {

		// ground-textures.md, "Shader": mip levels a quarter level blurrier than the screen's density, hex blending from 16
		// px/m up (one sample at 12 looks the same and saves 0.05 to 0.10 ms), and Mikkelsen's gain r of 0.75 at 48 px/m and up,
		// 0.65 midway (in log2 px/m) and 0.5, none, at 16 and under. Densities are screen pixels a meter.
		constexpr float				   kLodBias = 0.25F;
		constexpr float				   kHexMinPxPerMeter = 16.0F;
		constexpr std::array<float, 3> kBlendGain = {0.75F, 0.65F, 0.5F};
		constexpr float				   kBlendNearPxPerMeter = 48.0F;
		constexpr float				   kBlendFarPxPerMeter = 16.0F;
		constexpr float				   kMacroAmp = 1.0F;
		// The macro layer's value swing at its mid (10 m) and fine (5 m) octaves.
		constexpr float kMacroMidAmp = 0.045F;
		constexpr float kMacroFineAmp = 0.035F;

		// A debug-server tunable (terrain-polygons-architecture.md 10.5) and the shader uniform it drives.
		struct ShaderTunable {
			const char*			 name;
			const char*			 uniform;
			std::array<float, 3> value;
			size_t				 count;
		};

		// Water: starting values from terrain-polygons-architecture.md 10.5; the ones
		// 10.5 leaves open (colors, patch thresholds, shimmer, foam motion, flow speed,
		// wetland mud gain) are WOR-460's first pass. Widths are meters.
		constexpr std::array kShaderTunables = {
			// Ground: Mikkelsen's weight exponent.
			ShaderTunable{"terrain/ground/blendContrast", "u_groundBlendContrast", {7.0F}, 1},

			ShaderTunable{"terrain/shore/wobbleAmp", "u_wobbleAmp", {0.12F}, 1},
			ShaderTunable{"terrain/shore/alongAmp", "u_alongAmp", {0.35F}, 1},
			ShaderTunable{"terrain/shore/drySandW", "u_drySandW", {1.6F}, 1},
			ShaderTunable{"terrain/shore/wetSandW", "u_wetSandW", {0.9F}, 1},
			ShaderTunable{"terrain/shore/mudW", "u_mudW", {1.1F}, 1},
			ShaderTunable{"terrain/shore/bandTail", "u_bandTail", {0.65F}, 1},
			ShaderTunable{"terrain/shore/wetlandMudGain", "u_wetlandMudGain", {1.8F}, 1},
			ShaderTunable{"terrain/shore/edgeW", "u_edgeW", {0.12F}, 1},
			ShaderTunable{"terrain/shore/edgeSlopeGain", "u_edgeSlopeGain", {2.5F}, 1},
			ShaderTunable{"terrain/shore/edgeMin", "u_edgeMin", {0.15F}, 1},
			ShaderTunable{"terrain/shore/edgeMax", "u_edgeMax", {0.85F}, 1},
			// 10.5 says 0.5, which leaves zoom 0.25 (exactly 0.5 m a pixel) on the fine
			// path; 10.2 means 2 px/m to take the far one, where patches only speckle.
			ShaderTunable{"terrain/shore/lodBandM", "u_lodBandM", {0.4F}, 1},

			ShaderTunable{"terrain/water/shallowsK", "u_shallowsK", {0.9F}, 1},
			ShaderTunable{"terrain/water/shallowsMin", "u_shallowsMin", {0.5F}, 1},
			ShaderTunable{"terrain/water/shallowsMax", "u_shallowsMax", {6.0F}, 1},
			ShaderTunable{"terrain/water/slopeMin", "u_slopeMin", {0.15F}, 1},
			ShaderTunable{"terrain/water/midAt", "u_midAt", {0.45F}, 1},
			ShaderTunable{"terrain/water/bedOpacity", "u_bedOpacity", {0.5F}, 1},
			ShaderTunable{"terrain/water/bedFade", "u_bedFade", {0.35F}, 1},
			// 10.5 says 0.45; at that amplitude open water read as camouflage, not a bottom.
			ShaderTunable{"terrain/water/patchAmp", "u_patchAmp", {0.2F}, 1},
			ShaderTunable{"terrain/water/barT0", "u_barT0", {0.3F}, 1},
			ShaderTunable{"terrain/water/barT1", "u_barT1", {0.6F}, 1},
			ShaderTunable{"terrain/water/weedT0", "u_weedT0", {0.3F}, 1},
			ShaderTunable{"terrain/water/weedT1", "u_weedT1", {0.6F}, 1},
			ShaderTunable{"terrain/water/shimmerAmp", "u_shimmerAmp", {0.025F}, 1},
			ShaderTunable{"terrain/water/foamW", "u_foamW", {0.4F}, 1},

			ShaderTunable{"terrain/river/thalwegInner", "u_thalwegInner", {0.6F}, 1},
			ShaderTunable{"terrain/river/thalwegOuter", "u_thalwegOuter", {1.1F}, 1},
			ShaderTunable{"terrain/river/thalwegDepth", "u_thalwegDepth", {0.9F}, 1},
			// 10.5 gives the riffle frequency as 2 pi / 1.5 m; the shader snaps the wavelength to tile the 64 m arc wrap.
			ShaderTunable{"terrain/river/riffleWavelength", "u_riffleWavelength", {1.5F}, 1},
			ShaderTunable{"terrain/river/riffleAmp", "u_riffleAmp", {0.3F}, 1},
			ShaderTunable{"terrain/river/poolAmp", "u_poolAmp", {0.35F}, 1},
			ShaderTunable{"terrain/river/flowSpeed", "u_flowSpeed", {0.6F}, 1},

			ShaderTunable{"terrain/color/drySand", "u_drySand", {0.84F, 0.75F, 0.53F}, 3},
			ShaderTunable{"terrain/color/wetSand", "u_wetSand", {0.62F, 0.53F, 0.37F}, 3},
			ShaderTunable{"terrain/color/mudBank", "u_mudBank", {0.36F, 0.28F, 0.18F}, 3},
			ShaderTunable{"terrain/color/bedGrass", "u_bedGrass", {0.30F, 0.38F, 0.24F}, 3},
			ShaderTunable{"terrain/color/edge", "u_edgeColor", {0.16F, 0.13F, 0.09F}, 3},
			ShaderTunable{"terrain/color/waterShallow", "u_waterShallow", {0.42F, 0.64F, 0.64F}, 3},
			ShaderTunable{"terrain/color/waterMid", "u_waterMid", {0.16F, 0.44F, 0.55F}, 3},
			ShaderTunable{"terrain/color/waterDeep", "u_waterDeep", {0.07F, 0.24F, 0.42F}, 3},
			ShaderTunable{"terrain/color/riffleLight", "u_riffleLight", {0.70F, 0.84F, 0.86F}, 3},
			ShaderTunable{"terrain/color/bar", "u_barColor", {0.62F, 0.66F, 0.52F}, 3},
			ShaderTunable{"terrain/color/weed", "u_weedColor", {0.20F, 0.36F, 0.26F}, 3},
			ShaderTunable{"terrain/color/foam", "u_foam", {0.92F, 0.95F, 0.95F}, 3},
		};

	} // namespace

	std::vector<GroundLookUniform> groundLookUniforms(unsigned int program, std::string_view unread) {
		std::vector<GroundLookUniform> out;
		out.reserve(kShaderTunables.size());
		for (const ShaderTunable& tunable : kShaderTunables) {
			const float* values =
				cedar::Tunables::instance().add(tunable.name, std::span<const float>(tunable.value.data(), tunable.count));
			const int location = glGetUniformLocation(program, tunable.uniform);
			if (location >= 0) {
				out.push_back({.location = location, .values = values, .count = tunable.count});
			} else if (tunable.uniform != unread) {
				LOG_WARNING(Renderer, "GroundLook: the ground's shader doesn't read %s", tunable.uniform);
			}
		}
		return out;
	}

	void setGroundLook(std::span<const GroundLookUniform> uniforms) {
		for (const GroundLookUniform& uniform : uniforms) {
			if (uniform.count == 3) {
				glUniform3fv(uniform.location, 1, uniform.values);
			} else {
				glUniform1f(uniform.location, *uniform.values);
			}
		}
	}

	GroundLook GroundLook::get() {
		cedar::Tunables& tunables = cedar::Tunables::instance();
		const auto		 add = [&](const char* name, const float& value) {
			  return tunables.add(name, std::span<const float>(&value, 1));
		};
		return {
			.lodBias = add("terrain/ground/lodBias", kLodBias),
			.hexMinPxPerMeter = add("terrain/ground/hexMinPxPerMeter", kHexMinPxPerMeter),
			.blendGain = tunables.add("terrain/ground/blendGain", std::span<const float>(kBlendGain)),
			.macroAmp = add("terrain/ground/macroAmp", kMacroAmp),
			.macroMidAmp = add("terrain/ground/macroMidAmp", kMacroMidAmp),
			.macroFineAmp = add("terrain/ground/macroFineAmp", kMacroFineAmp),
		};
	}

	float GroundLook::blendGainExponent(float screenPixelsPerMeter) const {
		const float nearLog = std::log2(kBlendNearPxPerMeter);
		const float farLog = std::log2(kBlendFarPxPerMeter);
		const float share = std::clamp((std::log2(std::max(screenPixelsPerMeter, 1.0e-3F)) - farLog) / (nearLog - farLog), 0.0F, 1.0F);
		const float r =
			share < 0.5F ? std::lerp(blendGain[2], blendGain[1], 2.0F * share) : std::lerp(blendGain[1], blendGain[0], 2.0F * share - 1.0F);
		return -std::log2(1.0F - std::clamp(r, 0.01F, 0.99F));
	}

	int groundRotateCode(assets::GroundRotate rotate) {
		switch (rotate) {
			case assets::GroundRotate::Free:
				return 0;
			case assets::GroundRotate::Quarter:
				return 1;
			case assets::GroundRotate::None:
				return 2;
			case assets::GroundRotate::Mirror:
				return 3;
		}
		return 0;
	}

} // namespace worldview
