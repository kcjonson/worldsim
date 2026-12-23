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
#include <string_view>
#include <variant>
#include <vector>

namespace outfits {

	/// One colonist's own word for one spot of one set, over what the outfit says there.
	struct OwnChange {
		SetId					  set = kNoSet;
		std::variant<Entry, Spot> says; ///< an entry, or a spot to leave as it is, as if the set never named it

		[[nodiscard]] const Spot& spot() const;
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

		// Each of these is false, with nothing changed, when it names an outfit, a set, a spot, or a place in the list
		// that isn't there, or gives an outfit no name or another's.

		/// A new outfit with the sets of `like`, as they are now.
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

		/// A change that says what the outfit says is no change, and undoes the one there was. One exact garment is one
		/// colonist's to ask for: false too when the version another goes by now asks for it, while a change waiting in
		/// an outfit they don't follow gives way and is dropped.
		/// `owner` is who owns the garment it asks for, kInvalidEntity for a shared one or none: false for somebody else's.
		bool setOwn(ecs::EntityID colonist, OwnChange change, ecs::EntityID owner);
		bool undoOwn(ecs::EntityID colonist, SetId set, const Spot& spot);
		/// Undoes all they have changed in the outfit they follow.
		void								 undoOwn(ecs::EntityID colonist);
		[[nodiscard]] std::vector<OwnChange> ownChanges(ecs::EntityID colonist) const;

		/// The sets of the outfit they follow, with their own changes in place.
		[[nodiscard]] std::vector<OutfitSet> setsFor(ecs::EntityID colonist) const;
		/// Whose version of the outfit they follow asks for this one garment; kInvalidEntity for nobody's.
		[[nodiscard]] ecs::EntityID keptFor(ecs::EntityID garment) const;

		// A change that asks for a garment nobody can give them is dropped, and the outfit's own entry applies again. Both
		// are false when there was none.

		/// A garment that is `owner`'s from now on: drops everyone else's change that asks for it.
		bool garmentOwned(ecs::EntityID garment, ecs::EntityID owner);
		/// A garment that no longer exists: drops anyone's.
		bool garmentGone(ecs::EntityID garment);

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
		/// Whether an outfit may be called this, `renamed` being the one it is for, if it is there already.
		[[nodiscard]] bool isFree(std::string_view name, OutfitId renamed) const;
		OutfitId		   take(Outfit outfit);

		std::vector<Outfit>				  list;
		std::map<ecs::EntityID, Follower> followers; ///< those who have been told anything; the rest follow the first
		OutfitId						  nextOutfit = 1;
		SetId							  nextSet = kNoSet + 1;
		uint64_t						  changes = 0;
	};

} // namespace outfits
