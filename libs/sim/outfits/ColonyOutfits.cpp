#include "ColonyOutfits.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace outfits {

	namespace {

		/// The entry of `list` with `id`; null when there is none.
		template <typename List, typename Id>
		auto* entryOf(List& list, Id id) {
			const auto found = std::ranges::find_if(list, [&](const auto& entry) { return entry.id == id; });
			return found == list.end() ? nullptr : &*found;
		}

	} // namespace

	bool holdsIn(const TriggeringCondition& condition, const ClothingConditions& definitions, const Moment& moment) {
		const ClothingCondition* definition = definitions.find(condition.definition);
		if (definition == nullptr || !moment.holds[static_cast<size_t>(definition - definitions.all.data())]) {
			return false;
		}
		switch (definition->asks) {
			case ConditionAsks::Nothing:
				return true;
			case ConditionAsks::Work:
				return std::ranges::find(moment.work, condition.work) != moment.work.end();
			case ConditionAsks::Hours: {
				if (!moment.hour.has_value()) {
					return false;
				}
				const bool started = *moment.hour >= condition.fromHour;
				const bool goesOn = *moment.hour < condition.toHour;
				return condition.fromHour < condition.toHour ? started && goesOn : started || goesOn;
			}
		}
		return false;
	}

	void ColonistClothing::endTold(assets::ClothingSlot slot) {
		std::erase_if(told, [&](const ToldToWear& each) { return std::ranges::find(each.slots, slot) != each.slots.end(); });
	}

	const Outfit* ColonyOutfits::outfit(OutfitId id) const {
		return entryOf(outfitList, id);
	}

	uint64_t ColonyOutfits::revisionOf(ecs::EntityID colonist) const {
		const auto written = colonistsWritten.find(colonist);
		uint64_t   latest = std::max(conditionsWritten, written != colonistsWritten.end() ? written->second : 0);
		const auto alsoOf = [&](OutfitId id) {
			if (const Outfit* found = outfit(id)) {
				latest = std::max(latest, found->written);
			}
		};
		if (const std::optional<OutfitId> assigned = clothingOf(colonist).assigned) {
			alsoOf(*assigned);
		}
		for (const ColonistCondition& condition : conditionsOf(colonist)) {
			std::ranges::for_each(condition.outfits, alsoOf);
		}
		return latest;
	}

	OutfitId ColonyOutfits::createOutfit(std::string name) {
		++lastWrite;
		return outfitList.emplace_back(Outfit{.id = OutfitId{++lastId}, .name = std::move(name), .slots = {}}).id;
	}

	std::optional<OutfitId> ColonyOutfits::copyOutfit(OutfitId id, std::string name) {
		const Outfit* original = outfit(id);
		if (original == nullptr) {
			return std::nullopt;
		}
		++lastWrite;
		Outfit copy = *original;
		copy.id = OutfitId{++lastId};
		copy.name = std::move(name);
		return outfitList.emplace_back(std::move(copy)).id;
	}

	void ColonyOutfits::renameOutfit(OutfitId id, std::string name) {
		if (Outfit* found = entryOf(outfitList, id)) {
			++lastWrite;
			found->name = std::move(name);
		}
	}

	void ColonyOutfits::setSlot(OutfitId id, assets::ClothingSlot slot, TypeTicks ticks) {
		if (Outfit* found = entryOf(outfitList, id)) {
			found->slots[static_cast<size_t>(slot)] = std::move(ticks);
			found->written = ++lastWrite;
		}
	}

	void ColonyOutfits::deleteOutfit(OutfitId id) {
		if (std::erase_if(outfitList, [&](const Outfit& each) { return each.id == id; }) == 0) {
			return;
		}
		++lastWrite;
		for (TriggeringCondition& condition : conditionList) {
			if (std::erase(condition.outfits, id) > 0) {
				conditionsWritten = lastWrite;
			}
		}
		for (auto& [colonist, clothing] : colonists) {
			if (clothing.assigned == id) {
				clothing.assigned.reset();
				colonistsWritten[colonist] = lastWrite;
			}
			for (TriggeringCondition& condition : clothing.conditions) {
				if (std::erase(condition.outfits, id) > 0) {
					colonistsWritten[colonist] = lastWrite;
				}
			}
			for (auto change = clothing.changes.begin(); change != clothing.changes.end();) {
				const bool				   namedIt = std::erase(change->second, id) > 0;
				const TriggeringCondition* shared = entryOf(conditionList, change->first);
				const bool isNoChange = change->second.empty() || (shared != nullptr && shared->outfits == change->second);
				if (namedIt) {
					colonistsWritten[colonist] = lastWrite;
				}
				change = namedIt && isNoChange ? clothing.changes.erase(change) : std::next(change);
			}
		}
	}

	bool ColonyOutfits::holdsAlways(const TriggeringCondition& condition) const {
		const ClothingCondition* definition = definitions().find(condition.definition);
		return definition != nullptr && definition->always();
	}

	std::optional<std::vector<OutfitId>> ColonyOutfits::stillThere(std::vector<OutfitId> outfits) const {
		const bool namesSome = !outfits.empty();
		std::erase_if(outfits, [&](OutfitId id) { return outfit(id) == nullptr; });
		std::ranges::sort(outfits);
		const auto repeated = std::ranges::unique(outfits);
		outfits.erase(repeated.begin(), repeated.end());
		return namesSome && outfits.empty() ? std::nullopt : std::optional(std::move(outfits));
	}

	ColonistClothing* ColonyOutfits::clothingToChange(ecs::EntityID colonist) {
		if (forgotten.contains(colonist)) {
			return nullptr;
		}
		colonistsWritten[colonist] = ++lastWrite;
		return &colonists[colonist];
	}

	TriggeringCondition* ColonyOutfits::conditionToChange(ConditionId id) {
		TriggeringCondition* condition = entryOf(conditionList, id);
		if (condition != nullptr) {
			conditionsWritten = ++lastWrite;
		}
		return condition;
	}

	ConditionId ColonyOutfits::insertCondition(std::vector<TriggeringCondition>& list, TriggeringCondition condition) {
		const ConditionId id{++lastId};
		condition.id = id;
		condition.outfits = stillThere(std::move(condition.outfits)).value_or(std::vector<OutfitId>{});
		auto place = list.end();
		while (!holdsAlways(condition) && place != list.begin() && holdsAlways(*std::prev(place))) {
			--place;
		}
		list.insert(place, std::move(condition));
		return id;
	}

	ConditionId ColonyOutfits::addCondition(TriggeringCondition condition) {
		conditionsWritten = ++lastWrite;
		const bool		  isFirst = conditionList.empty();
		const ConditionId id = insertCondition(conditionList, std::move(condition));
		if (isFirst) {
			for (auto& [colonist, clothing] : colonists) {
				const auto last = std::find_if(clothing.conditions.rbegin(), clothing.conditions.rend(), [&](const TriggeringCondition& own) {
					return !holdsAlways(own);
				});
				std::for_each(clothing.conditions.begin(), last.base(), [&](TriggeringCondition& own) { own.standsBefore = id; });
			}
		}
		return id;
	}

	void ColonyOutfits::setOutfits(ConditionId id, std::vector<OutfitId> outfits) {
		std::optional<std::vector<OutfitId>> known = stillThere(std::move(outfits));
		if (!known.has_value()) {
			return;
		}
		if (TriggeringCondition* condition = conditionToChange(id)) {
			condition->outfits = std::move(*known);
		}
	}

	void ColonyOutfits::setWork(ConditionId id, std::string work) {
		if (TriggeringCondition* condition = conditionToChange(id)) {
			condition->work = std::move(work);
		}
	}

	void ColonyOutfits::setHours(ConditionId id, double from, double to) {
		if (TriggeringCondition* condition = conditionToChange(id)) {
			condition->fromHour = from;
			condition->toHour = to;
		}
	}

	void ColonyOutfits::moveCondition(ConditionId id, size_t to) {
		const auto found = std::ranges::find(conditionList, id, &TriggeringCondition::id);
		if (found == conditionList.end()) {
			return;
		}
		conditionsWritten = ++lastWrite;
		const auto place = conditionList.begin() + static_cast<std::ptrdiff_t>(std::min(to, conditionList.size() - 1));
		if (place < found) {
			std::rotate(place, found, found + 1);
		} else {
			std::rotate(found, found + 1, place + 1);
		}
	}

	void ColonyOutfits::removeCondition(ConditionId id) {
		const auto found = std::ranges::find(conditionList, id, &TriggeringCondition::id);
		if (found == conditionList.end()) {
			return;
		}
		conditionsWritten = ++lastWrite;
		const auto						 below = conditionList.erase(found);
		const std::optional<ConditionId> next = below == conditionList.end() ? std::nullopt : std::optional(below->id);
		for (auto& [colonist, clothing] : colonists) {
			clothing.changes.erase(id);
			// Ahead of theirs that stood before the next one already, as they were.
			const auto others =
				std::ranges::stable_partition(clothing.conditions, [&](const TriggeringCondition& own) { return own.standsBefore == id; });
			std::for_each(clothing.conditions.begin(), others.begin(), [&](TriggeringCondition& own) { own.standsBefore = next; });
		}
	}

	const ColonistClothing& ColonyOutfits::clothingOf(ecs::EntityID colonist) const {
		static const ColonistClothing allAuto;
		const auto					  found = colonists.find(colonist);
		return found == colonists.end() ? allAuto : found->second;
	}

	std::vector<ColonistCondition> ColonyOutfits::conditionsOf(ecs::EntityID colonist) const {
		const ColonistClothing&		   clothing = clothingOf(colonist);
		std::vector<ColonistCondition> all;
		const auto					   addTheirsBefore = [&](std::optional<ConditionId> next) {
			for (const TriggeringCondition& condition : clothing.conditions) {
				if (condition.standsBefore == next) {
					all.push_back({.condition = &condition, .outfits = condition.outfits, .from = ConditionFrom::Colonist});
				}
			}
		};
		for (const TriggeringCondition& condition : conditionList) {
			addTheirsBefore(condition.id);
			const auto change = clothing.changes.find(condition.id);
			// A change the colony's has come to equal is none for as long as it does; opting out always is one.
			if (change == clothing.changes.end() || (!change->second.empty() && change->second == condition.outfits)) {
				all.push_back({.condition = &condition, .outfits = condition.outfits, .from = ConditionFrom::Colony});
			} else {
				all.push_back({.condition = &condition, .outfits = change->second, .from = ConditionFrom::ColonyChanged});
			}
		}
		addTheirsBefore(std::nullopt);
		return all;
	}

	void ColonyOutfits::setSlot(ecs::EntityID colonist, assets::ClothingSlot slot, std::optional<TypeTicks> ticks) {
		if (ColonistClothing* clothing = clothingToChange(colonist)) {
			clothing->endTold(slot);
			clothing->slots[static_cast<size_t>(slot)] = ticks.has_value() && ticks->noneTicked() ? std::nullopt : std::move(ticks);
		}
	}

	void ColonyOutfits::tellToWear(ecs::EntityID colonist, ToldToWear garment) {
		ColonistClothing* clothing = clothingToChange(colonist);
		if (clothing == nullptr || garment.item == ecs::kInvalidEntity) {
			return;
		}
		garmentIsGone(garment.item); // From whoever was told before.
		for (const assets::ClothingSlot slot : garment.slots) {
			setSlot(colonist, slot, std::nullopt);
		}
		clothing->told.push_back(std::move(garment));
	}

	ecs::EntityID ColonyOutfits::toldToWear(ecs::EntityID item) const {
		for (const auto& [colonist, clothing] : colonists) {
			if (std::ranges::find(clothing.told, item, &ToldToWear::item) != clothing.told.end()) {
				return colonist;
			}
		}
		return ecs::kInvalidEntity;
	}

	void ColonyOutfits::garmentIsGone(ecs::EntityID item) {
		for (auto& [colonist, clothing] : colonists) {
			if (std::erase_if(clothing.told, [&](const ToldToWear& each) { return each.item == item; }) > 0) {
				colonistsWritten[colonist] = ++lastWrite;
			}
		}
	}

	void ColonyOutfits::ownerChanged(ecs::EntityID item, ecs::EntityID owner) {
		if (owner != ecs::kInvalidEntity && toldToWear(item) != owner) {
			garmentIsGone(item);
		}
	}

	void ColonyOutfits::assign(ecs::EntityID colonist, std::optional<OutfitId> id) {
		const Outfit*	  assigned = id.has_value() ? outfit(*id) : nullptr;
		ColonistClothing* clothing = clothingToChange(colonist);
		if (clothing == nullptr || (id.has_value() && assigned == nullptr)) {
			return;
		}
		clothing->assigned = id;
		for (size_t slot = 0; assigned != nullptr && slot < clothing->slots.size(); ++slot) {
			if (!assigned->slots[slot].noneTicked()) {
				setSlot(colonist, static_cast<assets::ClothingSlot>(slot), std::nullopt);
			}
		}
	}

	std::optional<ConditionId> ColonyOutfits::addCondition(ecs::EntityID colonist, TriggeringCondition condition) {
		ColonistClothing* clothing = clothingToChange(colonist);
		if (clothing == nullptr) {
			return std::nullopt;
		}
		condition.standsBefore = holdsAlways(condition) || conditionList.empty() ? std::nullopt : std::optional(conditionList.front().id);
		return insertCondition(clothing->conditions, std::move(condition));
	}

	void ColonyOutfits::setOutfits(ecs::EntityID colonist, ConditionId id, std::vector<OutfitId> outfits) {
		std::optional<std::vector<OutfitId>> known = stillThere(std::move(outfits));
		ColonistClothing*					 clothing = clothingToChange(colonist);
		if (clothing == nullptr || !known.has_value()) {
			return;
		}
		if (TriggeringCondition* own = entryOf(clothing->conditions, id)) {
			own->outfits = std::move(*known);
		} else if (const TriggeringCondition* shared = entryOf(conditionList, id)) {
			if (!known->empty() && shared->outfits == *known) {
				clothing->changes.erase(id);
			} else {
				clothing->changes[id] = std::move(*known);
			}
		}
	}

	void ColonyOutfits::setWork(ecs::EntityID colonist, ConditionId id, std::string work) {
		ColonistClothing* clothing = clothingToChange(colonist);
		if (TriggeringCondition* own = clothing == nullptr ? nullptr : entryOf(clothing->conditions, id)) {
			own->work = std::move(work);
		}
	}

	void ColonyOutfits::setHours(ecs::EntityID colonist, ConditionId id, double from, double to) {
		ColonistClothing* clothing = clothingToChange(colonist);
		if (TriggeringCondition* own = clothing == nullptr ? nullptr : entryOf(clothing->conditions, id)) {
			own->fromHour = from;
			own->toHour = to;
		}
	}

	void ColonyOutfits::moveCondition(ecs::EntityID colonist, ConditionId id, size_t to) {
		ColonistClothing* clothing = clothingToChange(colonist);
		if (clothing == nullptr || entryOf(clothing->conditions, id) == nullptr) {
			return;
		}
		std::vector<ColonistCondition> all = conditionsOf(colonist);
		const auto					   moved = std::ranges::find_if(all, [&](const ColonistCondition& each) { return each.condition->id == id; });
		const ColonistCondition		   own = *moved;
		all.erase(moved);
		const auto place = all.insert(all.begin() + static_cast<std::ptrdiff_t>(std::min(to, all.size())), own);
		const auto next = std::find_if(place, all.end(), [](const ColonistCondition& each) { return each.from != ConditionFrom::Colonist; });

		std::vector<TriggeringCondition> inOrder;
		for (const ColonistCondition& each : all) {
			if (each.from == ConditionFrom::Colonist) {
				inOrder.push_back(*each.condition);
			}
		}
		entryOf(inOrder, id)->standsBefore = next == all.end() ? std::nullopt : std::optional(next->condition->id);
		clothing->conditions = std::move(inOrder);
	}

	void ColonyOutfits::sameAsColony(ecs::EntityID colonist, ConditionId id) {
		if (ColonistClothing* clothing = clothingToChange(colonist)) {
			clothing->changes.erase(id);
			std::erase_if(clothing->conditions, [&](const TriggeringCondition& each) { return each.id == id; });
		}
	}

	void ColonyOutfits::sameAsColony(ecs::EntityID colonist) {
		if (ColonistClothing* clothing = clothingToChange(colonist)) {
			clothing->changes.clear();
			clothing->conditions.clear();
		}
	}

	void ColonyOutfits::copyClothing(ecs::EntityID from, ecs::EntityID to) {
		if (from == to) {
			return;
		}
		ColonistClothing copy = clothingOf(from);
		copy.told.clear();
		if (ColonistClothing* clothing = clothingToChange(to); clothing != nullptr && !forgotten.contains(from)) {
			*clothing = std::move(copy);
		}
	}

	void ColonyOutfits::forget(ecs::EntityID colonist) {
		colonists.erase(colonist);
		colonistsWritten.erase(colonist);
		forgotten.insert(colonist);
		++lastWrite;
	}

} // namespace outfits
