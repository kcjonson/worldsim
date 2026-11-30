#include "NeedLevels.h"

#include "ActionEntries.h"

#include <conditions/ColonistTerms.h>

#include <optional>

namespace ecs {

	std::vector<std::string> NeedLevels::load(const assets::EntryLibrary& library, std::string_view creatureName) {
		std::vector<std::string>	 errors;
		const std::string			 where = "[creatures] " + std::string(creatureName) + ": ";
		const assets::CreatureEntry* creature = library.findCreature(creatureName);
		if (creature == nullptr) {
			errors.push_back(where + "no creature of that name loaded, and the sim builds its needs from it");
			return errors;
		}
		std::array<Thresholds, static_cast<std::size_t>(NeedType::Count)> loaded{};
		std::array<float, static_cast<std::size_t>(NeedType::Count)>	  loadedDrains{};
		std::array<float, static_cast<std::size_t>(NeedType::Count)>	  loadedMoodCosts{};
		std::array<bool, static_cast<std::size_t>(NeedType::Count)>		  given{};
		for (const assets::CreatureNeed& need : creature->needs) {
			const std::string			  needWhere = where + "need \"" + library.needIds[need.id.index] + "\"";
			const std::optional<NeedType> tracked = trackedNeed(library, need.id);
			if (!tracked) {
				errors.push_back(needWhere + " is no need the sim tracks");
				continue;
			}
			const auto index = static_cast<std::size_t>(*tracked);
			if (need.move.kind == assets::NeedMove::Kind::Drains) {
				if (!need.move.rates.empty()) {
					errors.push_back(needWhere + " <drains> has <rate> rows, which the sim does not evaluate");
				}
				loadedDrains[index] = need.move.perGameMinute;
			}
			loaded[index] = {need.seek, need.urgent, need.critical};
			loadedMoodCosts[index] = need.moodCost.value_or(0.0F);
			given[index] = true;
		}
		for (std::size_t index = 0; index < given.size(); ++index) {
			if (!given[index]) {
				errors.push_back(
					where + "has no need \"" + conditions::conditionName(kNeedLabels[index]) + "\", which the sim tracks for every colonist"
				);
			}
		}
		if (errors.empty()) {
			thresholds = loaded;
			drains = loadedDrains;
			moodCosts = loadedMoodCosts;
		}
		return errors;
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
