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

		std::vector<OutfitId> eachOnce(std::vector<OutfitId> outfits) {
			std::ranges::sort(outfits);
			const auto repeated = std::ranges::unique(outfits);
			outfits.erase(repeated.begin(), repeated.end());
			return outfits;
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

	const Outfit* ColonyOutfits::outfit(OutfitId id) const {
		return entryOf(outfitList, id);
	}

	OutfitId ColonyOutfits::createOutfit(std::string name) {
		return outfitList.emplace_back(Outfit{.id = OutfitId{++lastId}, .name = std::move(name), .slots = {}}).id;
	}

	std::optional<OutfitId> ColonyOutfits::copyOutfit(OutfitId id, std::string name) {
		const Outfit* original = outfit(id);
		if (original == nullptr) {
			return std::nullopt;
		}
		Outfit copy = *original;
		copy.id = OutfitId{++lastId};
		copy.name = std::move(name);
		return outfitList.emplace_back(std::move(copy)).id;
	}

	void ColonyOutfits::renameOutfit(OutfitId id, std::string name) {
		if (Outfit* found = entryOf(outfitList, id)) {
			found->name = std::move(name);
		}
	}

	void ColonyOutfits::tick(OutfitId id, assets::ClothingSlot slot, const TypePath& at, bool ticked) {
		if (Outfit* found = entryOf(outfitList, id)) {
			found->slots[static_cast<size_t>(slot)].set(at, ticked);
		}
	}

	void ColonyOutfits::deleteOutfit(OutfitId id) {
		std::erase_if(outfitList, [&](const Outfit& each) { return each.id == id; });
		for (TriggeringCondition& condition : conditionList) {
			std::erase(condition.outfits, id);
		}
		for (auto& [colonist, clothing] : colonists) {
			if (clothing.assigned == id) {
				clothing.assigned.reset();
			}
			for (TriggeringCondition& condition : clothing.conditions) {
				std::erase(condition.outfits, id);
			}
			for (auto change = clothing.changes.begin(); change != clothing.changes.end();) {
				const bool wasItAlone = std::erase(change->second, id) > 0 && change->second.empty();
				change = wasItAlone ? clothing.changes.erase(change) : std::next(change);
			}
		}
	}

	ConditionId ColonyOutfits::insertCondition(std::vector<TriggeringCondition>& list, TriggeringCondition condition) {
		const auto always = [&](const TriggeringCondition& each) {
			const ClothingCondition* definition = definitions().find(each.definition);
			return definition != nullptr && definition->always();
		};
		const ConditionId id{++lastId};
		condition.id = id;
		condition.outfits = eachOnce(std::move(condition.outfits));
		auto place = list.end();
		while (!always(condition) && place != list.begin() && always(*std::prev(place))) {
			--place;
		}
		list.insert(place, std::move(condition));
		return id;
	}

	ConditionId ColonyOutfits::addCondition(TriggeringCondition condition) {
		return insertCondition(conditionList, std::move(condition));
	}

	void ColonyOutfits::setOutfits(ConditionId id, std::vector<OutfitId> outfits) {
		if (TriggeringCondition* condition = entryOf(conditionList, id)) {
			condition->outfits = eachOnce(std::move(outfits));
		}
	}

	void ColonyOutfits::setWork(ConditionId id, std::string work) {
		if (TriggeringCondition* condition = entryOf(conditionList, id)) {
			condition->work = std::move(work);
		}
	}

	void ColonyOutfits::setHours(ConditionId id, double from, double to) {
		if (TriggeringCondition* condition = entryOf(conditionList, id)) {
			condition->fromHour = from;
			condition->toHour = to;
		}
	}

	void ColonyOutfits::moveCondition(ConditionId id, size_t to) {
		const auto found = std::ranges::find(conditionList, id, &TriggeringCondition::id);
		if (found == conditionList.end()) {
			return;
		}
		const auto place = conditionList.begin() + static_cast<std::ptrdiff_t>(std::min(to, conditionList.size() - 1));
		if (place < found) {
			std::rotate(place, found, found + 1);
		} else {
			std::rotate(found, found + 1, place + 1);
		}
	}

	void ColonyOutfits::removeCondition(ConditionId id) {
		std::erase_if(conditionList, [&](const TriggeringCondition& each) { return each.id == id; });
		for (auto& [colonist, clothing] : colonists) {
			clothing.changes.erase(id);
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
		for (const TriggeringCondition& condition : clothing.conditions) {
			all.push_back({.condition = &condition, .outfits = condition.outfits, .from = ConditionFrom::Colonist});
		}
		for (const TriggeringCondition& condition : conditionList) {
			const auto change = clothing.changes.find(condition.id);
			if (change == clothing.changes.end()) {
				all.push_back({.condition = &condition, .outfits = condition.outfits, .from = ConditionFrom::Colony});
			} else {
				all.push_back({.condition = &condition, .outfits = change->second, .from = ConditionFrom::ColonyChanged});
			}
		}
		return all;
	}

	void ColonyOutfits::setSlot(ecs::EntityID colonist, assets::ClothingSlot slot, std::optional<TypeTicks> ticks) {
		colonists[colonist].slots[static_cast<size_t>(slot)] = std::move(ticks);
	}

	void ColonyOutfits::assign(ecs::EntityID colonist, std::optional<OutfitId> id) {
		const Outfit* assigned = id.has_value() ? outfit(*id) : nullptr;
		if (id.has_value() && assigned == nullptr) {
			return;
		}
		ColonistClothing& clothing = colonists[colonist];
		clothing.assigned = id;
		for (size_t slot = 0; assigned != nullptr && slot < clothing.slots.size(); ++slot) {
			if (!assigned->slots[slot].nothingTicked()) {
				clothing.slots[slot].reset();
			}
		}
	}

	ConditionId ColonyOutfits::addCondition(ecs::EntityID colonist, TriggeringCondition condition) {
		return insertCondition(colonists[colonist].conditions, std::move(condition));
	}

	void ColonyOutfits::setOutfits(ecs::EntityID colonist, ConditionId id, std::vector<OutfitId> outfits) {
		outfits = eachOnce(std::move(outfits));
		ColonistClothing& clothing = colonists[colonist];
		if (TriggeringCondition* own = entryOf(clothing.conditions, id)) {
			own->outfits = std::move(outfits);
		} else if (const TriggeringCondition* shared = entryOf(conditionList, id)) {
			if (shared->outfits == outfits) {
				clothing.changes.erase(id);
			} else {
				clothing.changes[id] = std::move(outfits);
			}
		}
	}

	void ColonyOutfits::setWork(ecs::EntityID colonist, ConditionId id, std::string work) {
		if (TriggeringCondition* own = entryOf(colonists[colonist].conditions, id)) {
			own->work = std::move(work);
		}
	}

	void ColonyOutfits::setHours(ecs::EntityID colonist, ConditionId id, double from, double to) {
		if (TriggeringCondition* own = entryOf(colonists[colonist].conditions, id)) {
			own->fromHour = from;
			own->toHour = to;
		}
	}

	void ColonyOutfits::sameAsColony(ecs::EntityID colonist, ConditionId id) {
		ColonistClothing& clothing = colonists[colonist];
		clothing.changes.erase(id);
		std::erase_if(clothing.conditions, [&](const TriggeringCondition& each) { return each.id == id; });
	}

	void ColonyOutfits::sameAsColony(ecs::EntityID colonist) {
		ColonistClothing& clothing = colonists[colonist];
		clothing.changes.clear();
		clothing.conditions.clear();
	}

	void ColonyOutfits::copyClothing(ecs::EntityID from, ecs::EntityID to) {
		ColonistClothing copy = clothingOf(from);
		colonists[to] = std::move(copy);
	}

	void ColonyOutfits::forget(ecs::EntityID colonist) {
		colonists.erase(colonist);
	}

} // namespace outfits
