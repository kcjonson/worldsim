#include "Needs.h"

#include "../NeedLevels.h"

#include <cassert>

namespace ecs {

	static_assert(std::tuple_size_v<NeedThresholds> == 3, "a Need holds seek, urgent, and critical");

	namespace {
		constexpr std::array<std::string_view, kNeedTypeCount> kNeedTypeIds =
			{"hunger", "thirst", "energy", "bladder", "digestion", "hygiene", "recreation", "temperature"};
	} // namespace

	std::string needIdOf(NeedType need) {
		return std::string(kNeedTypeIds[static_cast<std::size_t>(need)]);
	}

	std::optional<NeedType> trackedNeed(std::string_view needId) {
		const auto tracked = std::ranges::find(kNeedTypeIds, needId);
		if (tracked == kNeedTypeIds.end()) {
			return std::nullopt;
		}
		return static_cast<NeedType>(tracked - kNeedTypeIds.begin());
	}

	NeedsComponent::NeedsComponent(const NeedLevels& levels)
		: list(levels.shared()) {
		assert(levels.loaded() && "a colonist's needs are built from loaded need levels");
		count = static_cast<uint8_t>(list->needs.size());
		typeSlots = list->typeSlots;
		for (std::size_t slot = 0; slot < count; ++slot) {
			const NeedLevel& level = list->needs[slot];
			ids[slot] = level.id;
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

	std::optional<std::size_t> NeedsComponent::slotOf(std::string_view name) const {
		for (std::size_t slot = 0; slot < count; ++slot) {
			if (list->needs[slot].name == name) {
				return slot;
			}
		}
		return std::nullopt;
	}

	const std::string& NeedsComponent::nameOf(std::size_t slot) const {
		return list->needs[slot].name;
	}

	const std::string& NeedsComponent::labelOf(std::size_t slot) const {
		return list->needs[slot].label;
	}

	NeedType NeedsComponent::typeOf(std::size_t slot) const {
		return list->needs[slot].type;
	}

} // namespace ecs
