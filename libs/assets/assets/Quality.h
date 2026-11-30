#pragma once

// Quality: a number from 0 to 100 on a thing's edible, drinkable, or sleepable capability, the scale needs
// and mood use. The player sees it as a tier, a named range of that number.
// See /docs/design/game-systems/world/entity-capabilities.md (Capability properties).

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace assets {

	inline constexpr float kQualityLowest = 0.0F;
	inline constexpr float kQualityHighest = 100.0F;
	/// A capability's quality when its XML gives none.
	inline constexpr float kQualityDefault = 50.0F;

	enum class QualityTier : uint8_t { Terrible, Poor, Normal, Good, Excellent };

	struct QualityTierSpec {
		QualityTier		 tier;
		std::string_view name;	// how config names it: a thought source's qualityAtLeast="good"
		std::string_view label; // what the player sees
		float			 floor; // the lowest quality in the tier; it runs up to the next tier's floor
	};

	/// Lowest first.
	inline constexpr std::array<QualityTierSpec, 5> kQualityTiers = {{
		{.tier = QualityTier::Terrible, .name = "terrible", .label = "Terrible", .floor = 0.0F},
		{.tier = QualityTier::Poor, .name = "poor", .label = "Poor", .floor = 20.0F},
		{.tier = QualityTier::Normal, .name = "normal", .label = "Normal", .floor = 40.0F},
		{.tier = QualityTier::Good, .name = "good", .label = "Good", .floor = 60.0F},
		{.tier = QualityTier::Excellent, .name = "excellent", .label = "Excellent", .floor = 80.0F},
	}};

	[[nodiscard]] constexpr const QualityTierSpec& qualityTierSpec(QualityTier tier) {
		return kQualityTiers[static_cast<std::size_t>(tier)];
	}

	/// The tier `quality` falls in.
	[[nodiscard]] constexpr QualityTier qualityTier(float quality) {
		QualityTier found = QualityTier::Terrible;
		for (const QualityTierSpec& spec : kQualityTiers) {
			if (quality >= spec.floor) {
				found = spec.tier;
			}
		}
		return found;
	}

	[[nodiscard]] constexpr std::string_view qualityTierLabel(float quality) {
		return qualityTierSpec(qualityTier(quality)).label;
	}

	/// The tier a config name names, or nothing.
	[[nodiscard]] constexpr std::optional<QualityTier> qualityTierNamed(std::string_view name) {
		const auto found = std::ranges::find(kQualityTiers, name, &QualityTierSpec::name);
		return found == kQualityTiers.end() ? std::nullopt : std::optional(found->tier);
	}

} // namespace assets
