#include "Needs.h"

#include "../NeedLevels.h"

#include <algorithm>
#include <cassert>

namespace ecs {

	static_assert(std::tuple_size_v<NeedThresholds> == 3, "a Need holds seek, urgent, and critical");

	NeedsComponent::NeedsComponent(const NeedLevels& levels)
		: needList(levels.shared()) {
		assert(levels.loaded() && "a colonist's needs are built from loaded need levels");
		count = static_cast<uint8_t>(needList->needs.size());
		for (std::size_t slot = 0; slot < count; ++slot) {
			const NeedLevel& level = needList->needs[slot];
			needs[slot] = Need{
				.value = 100.0F,
				.decayRate = level.drain,
				.seekThreshold = level.thresholds[0],
				.urgentThreshold = level.thresholds[1],
				.criticalThreshold = level.thresholds[2],
				.moodCost = level.moodCost,
			};
		}
	}

	const std::string& NeedsComponent::nameOf(std::size_t slot) const {
		return needList->needs[slot].name;
	}

	const std::string& NeedsComponent::labelOf(std::size_t slot) const {
		return needList->needs[slot].label;
	}

	const std::string& NeedsComponent::behaviorLabelOf(std::size_t slot) const {
		return needList->needs[slot].behaviorLabel;
	}

	std::optional<std::size_t> NeedsComponent::slotOf(std::string_view needId) const {
		const auto found = std::ranges::find(needList->needs, needId, &NeedLevel::name);
		if (found == needList->needs.end()) {
			return std::nullopt;
		}
		return static_cast<std::size_t>(found - needList->needs.begin());
	}

} // namespace ecs
