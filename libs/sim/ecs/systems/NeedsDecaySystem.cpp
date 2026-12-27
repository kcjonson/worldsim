#include "NeedsDecaySystem.h"

#include "../NeedLevels.h"
#include "../World.h"
#include "../components/Needs.h"
#include "TimeSystem.h"

#include <conditions/RowConditions.h>
#include <cedar/utils/Log.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <span>
#include <utility>

namespace ecs {

void NeedsDecaySystem::setRates(const assets::EntryLibrary& wiredLibrary, const conditions::RowConditions& wiredConditions) {
	if (!wiredConditions.compiledFrom(wiredLibrary)) {
		LOG_ERROR(Engine, "[Needs] The row conditions were not compiled from the behavior library they are wired with");
		std::abort();
	}
	library = &wiredLibrary;
	rowConditions = &wiredConditions;
	matched.clear();
}

const NeedsDecaySystem::ListRates& NeedsDecaySystem::ratesOf(const std::shared_ptr<const NeedList>& list) {
	const auto found = std::ranges::find(matched, list.get(), [](const ListRates& entry) { return entry.list.get(); });
	if (found != matched.end()) {
		return *found;
	}
	// Matched by name once, since a list is loaded apart from the library the decay is wired with; a creature or a need
	// the library lacks would drain with none of its rows, so it stops the game.
	const auto creature = std::ranges::find(library->creatures, list->creature, &assets::CreatureEntry::name);
	if (creature == library->creatures.end()) {
		LOG_ERROR(Engine, "[Needs] Creature '%s' is not in the behavior library the decay is wired with", list->creature.c_str());
		std::abort();
	}
	const auto creatureIndex = static_cast<std::size_t>(creature - library->creatures.begin());
	ListRates  entry{.list = list, .rates = {}, .slotRates = {}};
	for (const NeedLevel& level : list->needs) {
		const auto need = std::ranges::find_if(creature->needs, [&](const assets::CreatureNeed& candidate) {
			return library->needIds[candidate.id.index] == level.name;
		});
		if (need == creature->needs.end()) {
			LOG_ERROR(
				Engine, "[Needs] Creature '%s' has no need '%s' in the behavior library the decay is wired with", list->creature.c_str(),
				level.name.c_str()
			);
			std::abort();
		}
		const auto needIndex = static_cast<std::size_t>(need - creature->needs.begin());
		const auto begin = static_cast<uint16_t>(entry.rates.size());
		// compiledFrom holds every rate row to a condition.
		for (std::size_t row = 0; row < need->move.rates.size(); ++row) {
			entry.rates.push_back(
				{.condition = rowConditions->ofRate(creatureIndex, needIndex, row).value(), .multiply = need->move.rates[row].multiply}
			);
		}
		entry.slotRates.emplace_back(begin, static_cast<uint16_t>(entry.rates.size()));
	}
	matched.push_back(std::move(entry));
	return matched.back();
}

void NeedsDecaySystem::update(float deltaTime) {
	if (rowConditions == nullptr) {
		LOG_ERROR(Engine, "[Needs] The decay ran before setRates wired it with the behavior library");
		std::abort();
	}
	const float gameMinutes = deltaTime * world->getSystem<TimeSystem>().gameTimeScale() / static_cast<float>(kSimulationSecondsPerGameMinute);
	if (gameMinutes <= 0.0F) {
		return;
	}

	for (auto [entity, needs] : world->view<NeedsComponent>()) {
		const MoverTimer timer = world->moverTimer(entity);
		const ListRates& rates = ratesOf(needs.list());
		std::span<Need>	 all = needs.all();
		for (std::size_t slot = 0; slot < all.size(); ++slot) {
			float multiplier = 1.0F;
			const auto [begin, end] = rates.slotRates[slot];
			for (uint16_t row = begin; row < end; ++row) {
				const Rate& rate = rates.rates[row];
				if (rowConditions->holds(rate.condition, {.world = *world, .colonist = entity})) {
					multiplier *= rate.multiply;
				}
			}
			all[slot].decay(gameMinutes * multiplier);
		}
	}
}

}  // namespace ecs
