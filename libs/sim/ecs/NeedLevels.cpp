#include "NeedLevels.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace ecs {

	std::vector<std::string> NeedLevels::load(const assets::EntryLibrary& library, std::string_view creatureName) {
		std::vector<std::string>	 errors;
		const std::string			 where = "[creatures] " + std::string(creatureName) + ": ";
		const assets::CreatureEntry* creature = library.findCreature(creatureName);
		if (creature == nullptr) {
			errors.push_back(where + "no creature of that name loaded, and the sim builds its needs from it");
			return errors;
		}
		if (creature->needs.size() > kNeedCapacity) {
			errors.push_back(
				where + "has " + std::to_string(creature->needs.size()) + " needs, and a creature holds at most " +
				std::to_string(kNeedCapacity)
			);
			return errors;
		}
		auto loadedList = std::make_shared<NeedList>();
		loadedList->typeSlots.fill(kNoNeedSlot);
		for (const assets::CreatureNeed& need : creature->needs) {
			const std::string& name = library.needIds[need.id.index];
			if (need.move.kind == assets::NeedMove::Kind::Drains && !need.move.rates.empty()) {
				errors.push_back(where + "need \"" + name + "\" <drains> has <rate> rows, which the sim does not evaluate");
			}
			const std::optional<NeedType> type = trackedNeed(name);
			if (type) {
				loadedList->typeSlots[static_cast<std::size_t>(*type)] = static_cast<uint8_t>(loadedList->needs.size());
			}
			loadedList->needs.push_back(NeedLevel{
				.id = need.id,
				.name = name,
				.label = need.label,
				.type = type.value_or(NeedType::Count),
				.thresholds = {need.seek, need.urgent, need.critical},
				.drain = need.move.kind == assets::NeedMove::Kind::Drains ? need.move.perGameMinute : 0.0F,
				.moodCost = need.moodCost.value_or(0.0F),
			});
		}
		for (const NeedType actionable : NeedsComponent::kActionableNeeds) {
			if (loadedList->typeSlots[static_cast<std::size_t>(actionable)] == kNoNeedSlot) {
				errors.push_back(
					where + "has no need \"" + needIdOf(actionable) + "\", which the hand-written needs code meets for every colonist"
				);
			}
		}
		if (errors.empty()) {
			list = std::move(loadedList);
		}
		return errors;
	}

	void NeedSlots::wire(std::vector<std::string> needIds) {
		names = std::move(needIds);
		matched.clear();
	}

	uint8_t NeedSlots::slotOf(const NeedsComponent& needs, assets::NeedId id) const {
		const NeedList* list = needs.list().get();
		auto			found = std::ranges::find(matched, list, [](const Matched& entry) { return entry.list.get(); });
		if (found == matched.end()) {
			Matched entry{.list = needs.list(), .slots = std::vector<uint8_t>(names.size(), kNoNeedSlot)};
			for (std::size_t index = 0; index < names.size(); ++index) {
				const auto need = std::ranges::find(list->needs, names[index], &NeedLevel::name);
				if (need != list->needs.end()) {
					entry.slots[index] = static_cast<uint8_t>(need - list->needs.begin());
				}
			}
			matched.push_back(std::move(entry));
			found = matched.end() - 1;
		}
		return id.index < found->slots.size() ? found->slots[id.index] : kNoNeedSlot;
	}

	std::vector<std::string> unansweredNeedProviders(const assets::EntryLibrary& library, std::string_view creatureName) {
		std::vector<std::string>	 unanswered;
		const assets::CreatureEntry* creature = library.findCreature(creatureName);
		if (creature == nullptr) {
			return unanswered;
		}
		// The sim answers no provider, so every need set by one is unanswered.
		for (const assets::CreatureNeed& need : creature->needs) {
			if (need.move.kind == assets::NeedMove::Kind::SetBy) {
				unanswered.push_back(
					"[creatures] " + creature->name + ": need \"" + library.needIds[need.id.index] + "\" is set by the provider \"" +
					need.move.provider + "\", which nothing answers, so it holds at full"
				);
			}
		}
		return unanswered;
	}

} // namespace ecs
