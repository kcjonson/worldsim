#pragma once

// The colony's named outfits, which one each colonist follows, and what each has changed for themself
// (docs/technical/outfits.md). Every change to them goes through here, so `revision` says when an answer worked out
// from them may be out of date.

#include "Outfit.h"

#include <ecs/EntityID.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace outfits {

	/// One colonist's own word for one spot of one set, over what the outfit says there.
	struct OwnChange {
		SetId				 set = kNoSet;
		Spot				 spot;
		std::optional<Entry> entry; ///< none leaves the spot as it is, as if the set never named it
	};

	class ColonyOutfits {
	  public:
		/// A colony with `starting`, one outfit at least, its ids given here. Everyone follows the first until told
		/// otherwise.
		explicit ColonyOutfits(std::vector<Outfit> starting);

		[[nodiscard]] const std::vector<Outfit>& outfits() const { return list; }
		[[nodiscard]] const Outfit*				 find(OutfitId outfit) const;
		/// Goes up with every change.
		[[nodiscard]] uint64_t revision() const { return changes; }

		// Each of these is false, with nothing changed, when it names an outfit, a set, or a place in the list that
		// isn't there.

		/// A new outfit with the sets of `like`, as they are now; none when there is no such outfit.
		std::optional<OutfitId> add(std::string name, OutfitId like);
		bool					rename(OutfitId outfit, std::string name);
		/// Whoever follows it follows the first that is left. The last outfit can't be removed.
		bool remove(OutfitId outfit);

		/// A set with no entries at the top of `outfit`.
		std::optional<SetId> addSet(OutfitId outfit, Condition condition);
		bool				 removeSet(SetId set);
		/// Moves a set to `position` in its outfit, 0 the top.
		bool moveSet(SetId set, size_t position);
		bool setCondition(SetId set, Condition condition);
		bool setOnly(SetId set, bool only);
		/// False too for one that asks for one exact garment: that is a colonist's own (setOwn).
		bool setEntry(SetId set, Entry entry);
		bool clearEntry(SetId set, const Spot& spot);

		[[nodiscard]] const Outfit& followedBy(ecs::EntityID colonist) const;
		/// What they have changed in sets of an outfit they don't follow is kept, for when they follow it again.
		bool follow(ecs::EntityID colonist, OutfitId outfit);

		/// A change that says what the outfit says is no change, and undoes the one there was. False too for one that
		/// asks for a garment another colonist's version already asks for.
		bool setOwn(ecs::EntityID colonist, OwnChange change);
		bool undoOwn(ecs::EntityID colonist, SetId set, const Spot& spot);
		/// Undoes all they have changed in the outfit they follow.
		void								 undoOwn(ecs::EntityID colonist);
		[[nodiscard]] std::vector<OwnChange> ownChanges(ecs::EntityID colonist) const;

		/// The sets of the outfit they follow, with their own changes in place.
		[[nodiscard]] std::vector<OutfitSet> setsFor(ecs::EntityID colonist) const;
		/// Whose version of the outfit they follow asks for this one garment; kInvalidEntity for nobody's.
		[[nodiscard]] ecs::EntityID keptFor(ecs::EntityID garment) const;

		/// Somebody who has died or left.
		void forget(ecs::EntityID colonist);

	  private:
		struct Follower {
			OutfitId			   outfit = 0;
			std::vector<OwnChange> own;
		};

		[[nodiscard]] Outfit*	 outfitAt(OutfitId outfit);
		[[nodiscard]] Outfit*	 outfitWith(SetId set);
		[[nodiscard]] OutfitSet* setAt(SetId set);
		Follower&				 follower(ecs::EntityID colonist);
		void					 dropOwnIn(SetId set);
		OutfitId				 take(Outfit outfit);

		std::vector<Outfit>				  list;
		std::map<ecs::EntityID, Follower> followers; ///< those who have been told anything; the rest follow the first
		OutfitId						  nextOutfit = 1;
		SetId							  nextSet = kNoSet + 1;
		uint64_t						  changes = 0;
	};

} // namespace outfits
