#include "Needs.h"

#include "../NeedLevels.h"

#include <conditions/ColonistTerms.h>

#include <cassert>

namespace ecs {

	static_assert(std::tuple_size_v<NeedLevels::Thresholds> == 3, "a Need holds seek, urgent, and critical");

	std::string needIdOf(NeedType need) {
		return conditions::conditionName(needLabel(need));
	}

	std::optional<NeedType> trackedNeed(std::string_view needId) {
		const auto tracked =
			std::ranges::find_if(kNeedLabels, [needId](const char* label) { return conditions::conditionName(label) == needId; });
		if (tracked == kNeedLabels.end()) {
			return std::nullopt;
		}
		return static_cast<NeedType>(tracked - kNeedLabels.begin());
	}

	NeedsComponent::NeedsComponent(const NeedLevels& levels) {
		assert(levels.loaded() && "a colonist's needs are built from loaded need levels");
		for (std::size_t index = 0; index < needs.size(); ++index) {
			const auto					  need = static_cast<NeedType>(index);
			const NeedLevels::Thresholds& thresholds = levels.thresholdsOf(need);
			needs[index] = Need{
				.value = 100.0F,
				.decayRate = levels.drainOf(need),
				.seekThreshold = thresholds[0],
				.urgentThreshold = thresholds[1],
				.criticalThreshold = thresholds[2],
				.moodCost = levels.moodCostOf(need),
			};
		}
	}

} // namespace ecs
