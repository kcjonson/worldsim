#pragma once

// How a planting of a crop grows, ripens, and dies back, a game day at a time (docs/technical/crops.md, Growing and Never
// harvested). It is arithmetic alone: the warmth, the year, and what the planting has gathered are handed in.

#include "FieldConfig.h"

#include <cstddef>

namespace assets {
	struct Cultivation;
}

namespace fields {

	/// What a planting has behind it. Nothing that happens to it takes any of either away.
	struct Growth {
		double degreeDays = 0.0;
		double daysSinceRipe = 0.0; // 0 on the day it ripened too

		bool operator==(const Growth&) const = default;
	};

	/// What holds for every crop on one planet.
	struct GrowthPace {
		GrowthRules rules;
		double		daysInYear = 365.0; // the planet's, in its own game days; above 0
	};

	/// The most one stand runs ahead of its planting, or behind it, as a share of the planting's degree-days.
	inline constexpr float kMostAhead = 0.04F;

	/// The degree-days of a stand that runs `ahead` of its planting, at most kMostAhead either way.
	[[nodiscard]] double standDegreeDays(double degreeDays, float ahead);

	/// What a day of that mean adds to the degree-days of a planting that isn't ripe: never less than 0.
	[[nodiscard]] double degreeDaysGained(const assets::Cultivation& crop, double dayMeanC, const GrowthPace& pace);

	/// How many of the crop's stages have begun: none while it is only sown, and the last of them is stages[count - 1].
	[[nodiscard]] std::size_t stagesBegun(const assets::Cultivation& crop, double degreeDays);

	/// Whether the slowest stand there can be is ripe, and so all of them.
	[[nodiscard]] bool isRipe(const assets::Cultivation& crop, double degreeDays);

	/// Takes `growth` through one day: it gathers warmth until it is ripe, and from then on its days are counted.
	void passDay(Growth& growth, const assets::Cultivation& crop, double dayMeanC, const GrowthPace& pace);

	/// How many game days a ripe planting keeps its whole yield.
	[[nodiscard]] double daysHeld(const assets::Cultivation& crop, const GrowthPace& pace);

	/// Whether it has been ripe for longer than it holds, and so is losing its yield.
	[[nodiscard]] bool isPastRipe(const assets::Cultivation& crop, const Growth& growth, const GrowthPace& pace);

	/// What is left of a ripe planting's yield, from 1 down to 0, at which there is nothing to harvest and it is gone.
	[[nodiscard]] double yieldLeft(const assets::Cultivation& crop, const Growth& growth, const GrowthPace& pace);

} // namespace fields
