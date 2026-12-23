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

	} // namespace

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

	std::optional<OutfitId> ColonyOutfits::add(std::string name, OutfitId like) {
		const Outfit* pattern = find(like);
		if (pattern == nullptr) {
			return std::nullopt;
		}
		Outfit made = *pattern;
		made.name = std::move(name);
		++changes;
		return take(std::move(made));
	}

	bool ColonyOutfits::rename(OutfitId outfit, std::string name) {
		Outfit* renamed = outfitAt(outfit);
		if (renamed == nullptr) {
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
		if (changed == nullptr || std::holds_alternative<WearThisOne>(entry.wear)) {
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

	bool ColonyOutfits::setOwn(ecs::EntityID colonist, OwnChange change) {
		const OutfitSet* set = setAt(change.set);
		if (set == nullptr || (change.entry.has_value() && change.entry->spot != change.spot)) {
			return false;
		}
		if (change.entry.has_value()) {
			if (const auto* exact = std::get_if<WearThisOne>(&change.entry->wear)) {
				const ecs::EntityID holder = keptFor(exact->garment);
				if (holder != ecs::kInvalidEntity && holder != colonist) {
					return false;
				}
			}
		}
		const Entry* shared = set->entryFor(change.spot);
		const bool	 same = shared != nullptr ? change.entry == *shared : !change.entry.has_value();
		undoOwn(colonist, change.set, change.spot);
		if (!same) {
			follower(colonist).own.push_back(std::move(change));
		}
		++changes;
		return true;
	}

	bool ColonyOutfits::undoOwn(ecs::EntityID colonist, SetId set, const Spot& spot) {
		const auto told = followers.find(colonist);
		if (told == followers.end() ||
			std::erase_if(told->second.own, [&](const OwnChange& change) { return change.set == set && change.spot == spot; }) == 0) {
			return false;
		}
		++changes;
		return true;
	}

	void ColonyOutfits::undoOwn(ecs::EntityID colonist) {
		for (const OwnChange& change : ownChanges(colonist)) {
			undoOwn(colonist, change.set, change.spot);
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
			if (change.entry.has_value()) {
				set.put(std::move(*change.entry));
			} else {
				set.clear(change.spot);
			}
		}
		return sets;
	}

	ecs::EntityID ColonyOutfits::keptFor(ecs::EntityID garment) const {
		for (const auto& [colonist, following] : followers) {
			for (const OwnChange& change : following.own) {
				const auto* exact = change.entry.has_value() ? std::get_if<WearThisOne>(&change.entry->wear) : nullptr;
				if (exact != nullptr && exact->garment == garment && hasSet(followedBy(colonist), change.set)) {
					return colonist;
				}
			}
		}
		return ecs::kInvalidEntity;
	}

	void ColonyOutfits::forget(ecs::EntityID colonist) {
		if (followers.erase(colonist) > 0) {
			++changes;
		}
	}

} // namespace outfits
