#include "CropGrowth.h"

#include <assets/AssetDefinition.h>

#include <algorithm>
#include <cassert>

namespace fields {

	namespace {

		// A crop's figures are for a year of this many days, and a shorter year has to do for a whole crop too.
		constexpr double kDaysInCropYear = 365.0;

		double cropDaysInADay(const GrowthPace& pace) {
			assert(pace.daysInYear > 0.0);
			return kDaysInCropYear / pace.daysInYear;
		}

	} // namespace

	double standDegreeDays(double degreeDays, float ahead) {
		return degreeDays * (1.0 + static_cast<double>(ahead));
	}

	double degreeDaysGained(const assets::Cultivation& crop, double dayMeanC, const GrowthPace& pace) {
		const double warmth = std::min(dayMeanC, static_cast<double>(crop.ceilingC)) - static_cast<double>(crop.baseC);
		return cropDaysInADay(pace) * pace.rules.speed * std::max(0.0, warmth);
	}

	std::size_t stagesBegun(const assets::Cultivation& crop, double degreeDays) {
		std::size_t begun = 0;
		double		needed = 0.0;
		for (const assets::Cultivation::Stage& stage : crop.stages) {
			needed += static_cast<double>(stage.degreeDays);
			if (degreeDays < needed) {
				break;
			}
			++begun;
		}
		return begun;
	}

	bool isRipe(const assets::Cultivation& crop, double degreeDays) {
		return stagesBegun(crop, standDegreeDays(degreeDays, -kMostAhead)) == crop.stages.size();
	}

	void passDay(Growth& growth, const assets::Cultivation& crop, double dayMeanC, const GrowthPace& pace) {
		if (isRipe(crop, growth.degreeDays)) {
			growth.daysSinceRipe += 1.0;
		} else {
			growth.degreeDays += degreeDaysGained(crop, dayMeanC, pace);
		}
	}

	double daysHeld(const assets::Cultivation& crop, const GrowthPace& pace) {
		return std::max(pace.rules.ripeHoldFloorDays, static_cast<double>(crop.holdsDays) / cropDaysInADay(pace));
	}

	bool isPastRipe(const assets::Cultivation& crop, const Growth& growth, const GrowthPace& pace) {
		return growth.daysSinceRipe > daysHeld(crop, pace);
	}

	double yieldLeft(const assets::Cultivation& crop, const Growth& growth, const GrowthPace& pace) {
		const double daysLosing = std::max(0.0, growth.daysSinceRipe - daysHeld(crop, pace));
		return std::max(0.0, 1.0 - static_cast<double>(crop.lossPerDay) * cropDaysInADay(pace) * daysLosing);
	}

} // namespace fields
