#include "Needs.h"

#include "../NeedLevels.h"

namespace ecs {

	static_assert(std::tuple_size_v<NeedLevels::Thresholds> == 3, "a Need holds seek, urgent, and critical");

	NeedsComponent::NeedsComponent(const NeedLevels& levels) {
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
