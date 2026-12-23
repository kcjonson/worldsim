#include "ColonyOutfits.h"

#include <algorithm>
#include <cassert>
#include <iterator>
#include <utility>
#include <variant>

namespace outfits {

	namespace {

		bool hasSet(const Outfit& outfit, SetId set) {
			return std::ranges::find(outfit.sets, set, &OutfitSet::id) != outfit.sets.end();
		}

		bool asksFor(const OwnChange& change, ecs::EntityID garment) {
			const auto* entry = std::get_if<Entry>(&change.says);
			const auto* exact = entry != nullptr ? std::get_if<WearThisOne>(&entry->wear) : nullptr;
			return exact != nullptr && exact->garment == garment;
		}

	} // namespace

	const Spot& OwnChange::spot() const {
		const auto* entry = std::get_if<Entry>(&says);
		return entry != nullptr ? entry->spot : std::get<Spot>(says);
	}

	ColonyOutfits::ColonyOutfits(std::vector<Outfit> starting) {
		assert(!starting.empty() && "a colony has an outfit at least");
		for (Outfit& outfit : starting) {
			take(std::move(outfit));
		}
	}

	OutfitId ColonyOutfits::take(Outfit outfit) {
		outfit.id = nextOutfit++;
		for (OutfitSet& set : outfit.sets) {
			set.id = nextSet++;
		}
		list.push_back(std::move(outfit));
		return list.back().id;
	}

	const Outfit* ColonyOutfits::find(OutfitId outfit) const {
		const auto found = std::ranges::find(list, outfit, &Outfit::id);
		return found != list.end() ? &*found : nullptr;
	}

	Outfit* ColonyOutfits::outfitAt(OutfitId outfit) {
		const auto found = std::ranges::find(list, outfit, &Outfit::id);
		return found != list.end() ? &*found : nullptr;
	}

	Outfit* ColonyOutfits::outfitWith(SetId set) {
		const auto found = std::ranges::find_if(list, [&](const Outfit& outfit) { return hasSet(outfit, set); });
		return found != list.end() ? &*found : nullptr;
	}

	OutfitSet* ColonyOutfits::setAt(SetId set) {
		Outfit* outfit = outfitWith(set);
		return outfit != nullptr ? &*std::ranges::find(outfit->sets, set, &OutfitSet::id) : nullptr;
	}

	ColonyOutfits::Follower& ColonyOutfits::follower(ecs::EntityID colonist) {
		return followers.try_emplace(colonist, Follower{.outfit = list.front().id, .own = {}}).first->second;
	}

	void ColonyOutfits::dropOwnIn(SetId set) {
		for (auto& [colonist, following] : followers) {
			std::erase_if(following.own, [&](const OwnChange& change) { return change.set == set; });
		}
	}

	bool ColonyOutfits::isFree(std::string_view name, OutfitId renamed) const {
		return !name.empty() && std::ranges::none_of(list, [&](const Outfit& other) { return other.name == name && other.id != renamed; });
	}

	std::optional<OutfitId> ColonyOutfits::add(std::string name, OutfitId like) {
		const Outfit* pattern = find(like);
		if (pattern == nullptr || !isFree(name, 0)) {
			return std::nullopt;
		}
		Outfit made = *pattern;
		made.name = std::move(name);
		++changes;
		return take(std::move(made));
	}

	bool ColonyOutfits::rename(OutfitId outfit, std::string name) {
		Outfit* renamed = outfitAt(outfit);
		if (renamed == nullptr || !isFree(name, outfit)) {
			return false;
		}
		renamed->name = std::move(name);
		++changes;
		return true;
	}

	bool ColonyOutfits::remove(OutfitId outfit) {
		const Outfit* removed = outfitAt(outfit);
		if (removed == nullptr || list.size() == 1) {
			return false;
		}
		for (const OutfitSet& set : removed->sets) {
			dropOwnIn(set.id);
		}
		std::erase_if(list, [&](const Outfit& other) { return other.id == outfit; });
		for (auto& [colonist, following] : followers) {
			if (following.outfit == outfit) {
				following.outfit = list.front().id;
			}
		}
		++changes;
		return true;
	}

	std::optional<SetId> ColonyOutfits::addSet(OutfitId outfit, Condition condition) {
		Outfit* changed = outfitAt(outfit);
		if (changed == nullptr) {
			return std::nullopt;
		}
		const SetId made = nextSet++;
		changed->sets.insert(changed->sets.begin(), OutfitSet{.id = made, .condition = std::move(condition), .only = false, .entries = {}});
		++changes;
		return made;
	}

	bool ColonyOutfits::removeSet(SetId set) {
		Outfit* changed = outfitWith(set);
		if (changed == nullptr) {
			return false;
		}
		std::erase_if(changed->sets, [&](const OutfitSet& other) { return other.id == set; });
		dropOwnIn(set);
		++changes;
		return true;
	}

	bool ColonyOutfits::moveSet(SetId set, size_t position) {
		Outfit* changed = outfitWith(set);
		if (changed == nullptr || position >= changed->sets.size()) {
			return false;
		}
		const auto from = std::ranges::find(changed->sets, set, &OutfitSet::id);
		const auto to = changed->sets.begin() + static_cast<std::ptrdiff_t>(position);
		if (from < to) {
			std::rotate(from, std::next(from), std::next(to));
		} else {
			std::rotate(to, from, std::next(from));
		}
		++changes;
		return true;
	}

	bool ColonyOutfits::setCondition(SetId set, Condition condition) {
		OutfitSet* changed = setAt(set);
		if (changed == nullptr) {
			return false;
		}
		changed->condition = std::move(condition);
		++changes;
		return true;
	}

	bool ColonyOutfits::setOnly(SetId set, bool only) {
		OutfitSet* changed = setAt(set);
		if (changed == nullptr) {
			return false;
		}
		changed->only = only;
		++changes;
		return true;
	}

	bool ColonyOutfits::setEntry(SetId set, Entry entry) {
		OutfitSet* changed = setAt(set);
		if (changed == nullptr || !exists(entry.spot) || std::holds_alternative<WearThisOne>(entry.wear)) {
			return false;
		}
		changed->put(std::move(entry));
		++changes;
		return true;
	}

	bool ColonyOutfits::clearEntry(SetId set, const Spot& spot) {
		OutfitSet* changed = setAt(set);
		if (changed == nullptr) {
			return false;
		}
		changed->clear(spot);
		++changes;
		return true;
	}

	const Outfit& ColonyOutfits::followedBy(ecs::EntityID colonist) const {
		const auto	  told = followers.find(colonist);
		const Outfit* followed = told != followers.end() ? find(told->second.outfit) : nullptr;
		return followed != nullptr ? *followed : list.front();
	}

	bool ColonyOutfits::follow(ecs::EntityID colonist, OutfitId outfit) {
		if (find(outfit) == nullptr) {
			return false;
		}
		follower(colonist).outfit = outfit;
		++changes;
		return true;
	}

	bool ColonyOutfits::setOwn(ecs::EntityID colonist, OwnChange change, ecs::EntityID owner) {
		const OutfitSet* set = setAt(change.set);
		if (set == nullptr || !exists(change.spot())) {
			return false;
		}
		const auto* entry = std::get_if<Entry>(&change.says);
		if (const auto* exact = entry != nullptr ? std::get_if<WearThisOne>(&entry->wear) : nullptr) {
			const ecs::EntityID holder = keptFor(exact->garment);
			const bool			theirs = owner == colonist;
			if (!theirs && (owner != ecs::kInvalidEntity || (holder != ecs::kInvalidEntity && holder != colonist))) {
				return false;
			}
			garmentOwned(exact->garment, colonist);
		}
		const Entry* shared = set->entryFor(change.spot());
		const bool	 same = entry != nullptr ? shared != nullptr && *entry == *shared : shared == nullptr;
		undoOwn(colonist, change.set, change.spot());
		if (!same) {
			follower(colonist).own.push_back(std::move(change));
		}
		++changes;
		return true;
	}

	bool ColonyOutfits::undoOwn(ecs::EntityID colonist, SetId set, const Spot& spot) {
		const auto told = followers.find(colonist);
		if (told == followers.end() ||
			std::erase_if(told->second.own, [&](const OwnChange& change) { return change.set == set && change.spot() == spot; }) == 0) {
			return false;
		}
		++changes;
		return true;
	}

	void ColonyOutfits::undoOwn(ecs::EntityID colonist) {
		for (const OwnChange& change : ownChanges(colonist)) {
			undoOwn(colonist, change.set, change.spot());
		}
	}

	std::vector<OwnChange> ColonyOutfits::ownChanges(ecs::EntityID colonist) const {
		std::vector<OwnChange> own;
		const auto			   told = followers.find(colonist);
		if (told != followers.end()) {
			const Outfit& outfit = followedBy(colonist);
			std::ranges::copy_if(told->second.own, std::back_inserter(own), [&](const OwnChange& change) {
				return hasSet(outfit, change.set);
			});
		}
		return own;
	}

	std::vector<OutfitSet> ColonyOutfits::setsFor(ecs::EntityID colonist) const {
		std::vector<OutfitSet> sets = followedBy(colonist).sets;
		for (OwnChange& change : ownChanges(colonist)) {
			OutfitSet& set = *std::ranges::find(sets, change.set, &OutfitSet::id);
			if (auto* entry = std::get_if<Entry>(&change.says)) {
				set.put(std::move(*entry));
			} else {
				set.clear(change.spot());
			}
		}
		return sets;
	}

	ecs::EntityID ColonyOutfits::keptFor(ecs::EntityID garment) const {
		for (const auto& [colonist, following] : followers) {
			for (const OwnChange& change : following.own) {
				if (asksFor(change, garment) && hasSet(followedBy(colonist), change.set)) {
					return colonist;
				}
			}
		}
		return ecs::kInvalidEntity;
	}

	bool ColonyOutfits::garmentOwned(ecs::EntityID garment, ecs::EntityID owner) {
		size_t dropped = 0;
		for (auto& [colonist, following] : followers) {
			if (colonist != owner) {
				dropped += std::erase_if(following.own, [&](const OwnChange& change) { return asksFor(change, garment); });
			}
		}
		if (dropped == 0) {
			return false;
		}
		++changes;
		return true;
	}

	bool ColonyOutfits::garmentGone(ecs::EntityID garment) {
		return garmentOwned(garment, ecs::kInvalidEntity);
	}

	void ColonyOutfits::forget(ecs::EntityID colonist) {
		if (followers.erase(colonist) > 0) {
			++changes;
		}
	}

} // namespace outfits
