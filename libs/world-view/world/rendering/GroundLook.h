#pragma once

// The ground's and the water's look, shared by both grounds that are drawn (ChunkRenderer, globe/GlobeGroundRenderer.h): one
// table of tunables with their starting values, so that both are tuned at once and neither has values of its own.

#include <assets/AssetDefinition.h>

#include <array>
#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace worldview {

	// A tunable that a shader reads as it stands: its uniform and the registry's storage.
	struct GroundLookUniform {
		int			 location = -1;
		const float* values = nullptr;
		std::size_t	 count = 1;
	};

	// Those a linked program reads. A warning is logged for any other but `unread`.
	std::vector<GroundLookUniform> groundLookUniforms(unsigned int program, std::string_view unread = {});

	// To the program in use.
	void setGroundLook(std::span<const GroundLookUniform> uniforms);

	// The tunables that the CPU turns into uniforms.
	struct GroundLook {
		const float* lodBias = nullptr;			 // added to every surface's mip level
		const float* hexMinPxPerMeter = nullptr; // below it, one sample a pixel
		const float* blendGain = nullptr;		 // Mikkelsen's r near, mid, and far
		const float* macroAmp = nullptr;		 // scales every def's macro tint amplitude
		const float* macroMidAmp = nullptr;		 // value swing of the macro's mid octave
		const float* macroFineAmp = nullptr;	 // and of its fine one

		static GroundLook get();

		// Mikkelsen's gain exponent log(1 - r) / log(0.5) at a screen density, r linear in log2 px/m.
		float blendGainExponent(float screenPixelsPerMeter) const;
	};

	// The forest floor (ground-textures.md, "Forest floor"): at full canopy weight the grass family's sRGB color is multiplied
	// toward leaf litter, Grass's tile mean (80.2, 105.9, 48.6) to about (75, 80, 37), 9 L* darker and 15 degrees of hue toward
	// brown.
	inline constexpr std::array<float, 3> kForestFloorTint = {75.0F / 80.2F, 80.0F / 105.9F, 37.0F / 48.6F};

	// u_groundLayers.w: how a hex cell's tile is turned.
	int groundRotateCode(assets::GroundRotate rotate);

} // namespace worldview
