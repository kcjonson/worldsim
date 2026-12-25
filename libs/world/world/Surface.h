#pragma once

// The kinds of ground surface, and their order.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace world {

	/// Surface types for terrain rendering. Land surfaces are painted as isolines of
	/// per-surface fields (SurfaceField, D16). Water is tile data only: the renderer
	/// draws it from the terrain distance field (D10).
	enum class Surface : uint8_t {
		Grass,		 // 0 - Regular grassland (standard temperate grass)
		Dirt,		 // 1 - Exposed dirt/mud
		Sand,		 // 2 - Sandy terrain
		Rock,		 // 3 - Rocky/stone surface
		Water,		 // 4 - Water bodies
		Snow,		 // 5 - Snow-covered ground
		Mud,		 // 6 - Wet mud (darker than Dirt, appears near water)
		GrassTall,	 // 7 - Long grass with seed heads, meadow feel
		GrassShort,	 // 8 - Rocky/sparse grass, short stubble
		GrassMeadow, // 9 - Lush meadow variant, thicker coverage
		Count		 // 10 - Sentinel value for iteration (must be last)
	};

	/// Convert Surface enum to string for placement rules and debugging
	[[nodiscard]] inline std::string surfaceToString(Surface surface) {
		switch (surface) {
			case Surface::Grass:
				return "Grass";
			case Surface::Dirt:
				return "Dirt";
			case Surface::Sand:
				return "Sand";
			case Surface::Rock:
				return "Rock";
			case Surface::Water:
				return "Water";
			case Surface::Snow:
				return "Snow";
			case Surface::Mud:
				return "Mud";
			case Surface::GrassTall:
				return "GrassTall";
			case Surface::GrassShort:
				return "GrassShort";
			case Surface::GrassMeadow:
				return "GrassMeadow";
			default:
				return "Unknown";
		}
	}

	/// The Surface named by `name` (as surfaceToString spells it), or nullopt.
	[[nodiscard]] inline std::optional<Surface> surfaceFromString(std::string_view name) {
		for (uint8_t i = 0; i < static_cast<uint8_t>(Surface::Count); ++i) {
			const auto surface = static_cast<Surface>(i);
			if (surfaceToString(surface) == name) {
				return surface;
			}
		}
		return std::nullopt;
	}

	inline constexpr size_t kSurfaceCount = static_cast<size_t>(Surface::Count);

	/// The land surfaces from the lowest to the highest (D13): a higher one paints over a lower one.
	inline constexpr std::array<Surface, 9> kSurfacesByLevel = {
		Surface::Mud,
		Surface::Sand,
		Surface::Dirt,
		Surface::GrassShort,
		Surface::Grass,
		Surface::GrassMeadow,
		Surface::GrassTall,
		Surface::Rock,
		Surface::Snow,
	};

	/// D13 stack level, 1 (Mud) to 9 (Snow). Water is not in the stack (0).
	[[nodiscard]] int surfaceStackLevel(uint8_t surfaceId);

	/// A walking speed modifier for every land surface, by its id. Water's entry is never read: wading is
	/// being inside the waterline, not a surface.
	using SurfaceSpeedModifiers = std::array<float, kSurfaceCount>;

} // namespace world
