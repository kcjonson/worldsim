#pragma once

// Mesh levels of detail (a def's <detailLevels>): the screen densities, in pixels a meter, its
// generator cuts a template for. The renderer draws each template at the level its camera's density
// picks; everything that isn't drawing (silhouette, reach, routing, collision) reads one reference level.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace assets {

	/// A list declares at most this many levels; a level index fits in 3 bits.
	inline constexpr size_t kMaxDetailLevels = 8;

	/// What a list of levels is, as a problem says it after "must list" or "must be".
	inline constexpr const char* kDetailLevelsRule = "1 to 8 pixels-a-meter densities above 0, strictly ascending, comma separated";
	static_assert(kMaxDetailLevels == 8, "kDetailLevelsRule names the most levels");

	/// A list of levels as config text gives it ("2, 4, 8"): 1 to kMaxDetailLevels densities above 0, strictly
	/// ascending, comma separated. Nothing for any other text.
	[[nodiscard]] inline std::optional<std::vector<float>> parseDetailLevels(std::string_view text) {
		static constexpr std::string_view kWhitespace = " \t\r\n";
		std::vector<float>				  levels;
		size_t							  start = 0;
		while (start <= text.size()) {
			const size_t	  comma = std::min(text.find(',', start), text.size());
			const std::string item(text.substr(start, comma - start));
			const size_t	  first = std::min(item.find_first_not_of(kWhitespace), item.size());
			char*			  end = nullptr;
			const double	  value = std::strtod(item.c_str() + first, &end);
			const bool		  wholeItem = end != item.c_str() + first && std::string_view(end).find_first_not_of(kWhitespace) == std::string_view::npos;
			if (!wholeItem || !std::isfinite(value) || value <= 0.0 || value > static_cast<double>(std::numeric_limits<float>::max()) ||
				(!levels.empty() && static_cast<float>(value) <= levels.back()) || levels.size() == kMaxDetailLevels) {
				return std::nullopt;
			}
			levels.push_back(static_cast<float>(value));
			start = comma + 1;
		}
		return levels;
	}

	/// The density the non-drawing template data is taken at and the load prewarms: the game's default
	/// view, 8 px/m at zoom 3 (GameScene asserts the two agree).
	inline constexpr float kReferencePixelsPerMeter = 24.0F;

	/// A level may reach at most this factor times its template's reference level's reach. The cull
	/// margin and the selection broad phase read the reference level, so they are widened by it, and
	/// the render smoke fails a def whose level goes past it.
	inline constexpr float kLevelReachMargin = 1.1F;

	/// The level a screen density draws: the highest level at or below it, else the lowest. 0 for a def
	/// with no levels (its one mesh). `levels` is ascending.
	[[nodiscard]] inline uint8_t detailLevelFor(std::span<const float> levels, float pixelsPerMeter) {
		uint8_t level = 0;
		for (size_t i = 1; i < levels.size(); ++i) {
			if (levels[i] <= pixelsPerMeter) {
				level = static_cast<uint8_t>(i);
			}
		}
		return level;
	}

	/// The level non-drawing data is read from: the one the reference density draws.
	[[nodiscard]] inline uint8_t referenceDetailLevel(std::span<const float> levels) {
		return detailLevelFor(levels, kReferencePixelsPerMeter);
	}

	/// The ready level closest to `wanted` (bit i of readyMask: level i is ready), the finer of two
	/// equally close; nullopt when none is ready.
	[[nodiscard]] inline std::optional<uint8_t> nearestReadyLevel(uint8_t readyMask, uint8_t wanted) {
		for (int distance = 0; distance < static_cast<int>(kMaxDetailLevels); ++distance) {
			for (const int level : {wanted + distance, wanted - distance}) {
				if (level >= 0 && level < static_cast<int>(kMaxDetailLevels) && (readyMask & (1U << level)) != 0) {
					return static_cast<uint8_t>(level);
				}
			}
		}
		return std::nullopt;
	}

} // namespace assets
