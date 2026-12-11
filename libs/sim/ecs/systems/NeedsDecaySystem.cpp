#include "NeedsDecaySystem.h"

#include "../NeedLevels.h"
#include "../World.h"
#include "../components/Needs.h"
#include "TimeSystem.h"

#include <conditions/RowConditions.h>
#include <utils/Log.h>

#include <algorithm>
#include <cstdlib>

namespace ecs {

void NeedsDecaySystem::setRates(const assets::EntryLibrary& entries, const conditions::RowConditions& conditions) {
	if (!conditions.compiledFrom(entries)) {
		LOG_ERROR(Engine, "[Needs] The row conditions were not compiled from the behavior library they are wired with");
		std::abort();
	}
	library = &entries;
	rowConditions = &conditions;
	matched.clear();
}

const NeedsDecaySystem::ListRates& NeedsDecaySystem::ratesOf(const std::shared_ptr<const NeedList>& list) {
	const auto found = std::ranges::find(matched, list.get(), [](const ListRates& entry) { return entry.list.get(); });
	if (found != matched.end()) {
		return *found;
	}
	// Matched by name once: the list may come from another library than the rows (a test's synthetic library on the
	// shipped human), and a need or a creature the library lacks drains at its plain rate.
	ListRates entry{.list = list, .rates = {}, .slotRates = {}};
	const auto creature = std::ranges::find(library->creatures, list->creature, &assets::CreatureEntry::name);
	for (const NeedLevel& level : list->needs) {
		const auto begin = static_cast<uint16_t>(entry.rates.size());
		if (creature != library->creatures.end()) {
			const auto need = std::ranges::find_if(creature->needs, [&](const assets::CreatureNeed& candidate) {
				return library->needIds[candidate.id.index] == level.name;
			});
			if (need != creature->needs.end()) {
				const auto creatureIndex = static_cast<std::size_t>(creature - library->creatures.begin());
				const auto needIndex = static_cast<std::size_t>(need - creature->needs.begin());
				for (std::size_t row = 0; row < need->move.rates.size(); ++row) {
					const std::optional<uint32_t> condition = rowConditions->ofRate(creatureIndex, needIndex, row);
					if (condition.has_value()) {
						entry.rates.push_back({.condition = *condition, .multiply = need->move.rates[row].multiply});
					}
				}
			}
		}
		entry.slotRates.emplace_back(begin, static_cast<uint16_t>(entry.rates.size()));
	}
	matched.push_back(std::move(entry));
	return matched.back();
}

void NeedsDecaySystem::update(float deltaTime) {
	// Get effective time scale from TimeSystem (0 when paused)
	auto& timeSystem = world->getSystem<TimeSystem>();
	float gameMinutes = deltaTime * timeSystem.effectiveTimeScale();

	// Skip decay if paused (gameMinutes will be 0)
	if (gameMinutes <= 0.0F) {
		return;
	}

	for (auto [entity, needs] : world->view<NeedsComponent>()) {
		const ListRates* rates = rowConditions != nullptr && needs.list() != nullptr ? &ratesOf(needs.list()) : nullptr;
		std::span<Need>	 all = needs.all();
		for (std::size_t slot = 0; slot < all.size(); ++slot) {
			float multiplier = 1.0F;
			if (rates != nullptr) {
				const auto [begin, end] = rates->slotRates[slot];
				for (uint16_t row = begin; row < end; ++row) {
					const Rate& rate = rates->rates[row];
					if (rowConditions->holds(rate.condition, {.world = *world, .colonist = entity})) {
						multiplier *= rate.multiply;
					}
				}
			}
			all[slot].decay(gameMinutes * multiplier);
		}
	}
}

}  // namespace ecs
