#pragma once

// What a colonist would wear, out of the garments they could reach (docs/technical/outfits.md). It fetches and changes
// nothing.

#include "ClothingConditions.h"
#include "ColonyOutfits.h"
#include "OutfitWeights.h"

#include <ecs/EntityID.h>

#include <assets/AssetDefinition.h>
#include <assets/figure/FigureDef.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace outfits {

	/// What asked for a garment when it went on, so that it makes way once that is over: one of the player's conditions, or a
	/// definition with an amount, for a garment in none of the slots that count when bare. Neither when nothing did.
	struct PutOnFor {
		std::string definition; ///< ClothingCondition::id
		ConditionId condition{};
	};

	/// A garment a colonist could wear, or has on.
	struct Candidate {
		ecs::EntityID				  item = ecs::kInvalidEntity;
		std::string_view			  defName;
		const assets::GarmentDef*	  garment = nullptr; ///< the caller always gives one
		const assets::ItemProperties* material = nullptr;			 ///< of what it is made of; null leaves its effects as they are
		ecs::EntityID				  owner = ecs::kInvalidEntity; ///< kInvalidEntity for a shared one
		float						  distance = 0.0F;			 ///< metres to walk; 0 for what is on them or in their pack
		bool						  worn = false;				 ///< by its owner; what they have on of somebody else's comes off
		PutOnFor					  putOnFor = {}; ///< for what is worn: what chooseClothes last said of it (Worn)
	};

	enum class AskedFrom : uint8_t { Hand, Assigned, Condition };

	/// Which of the player's settings asked for something in a slot.
	struct AskedBy {
		AskedFrom	from = AskedFrom::Hand;
		ConditionId condition{}; ///< for Condition
	};

	/// Why somebody isn't wearing what was asked for.
	enum class WhyNot : uint8_t {
		NoneInColony,
		SomebodyElses, ///< every one of them is
		TooFar,		   ///< every one they may take is
		RuledOut,	   ///< by what was set by hand for a slot it goes in
		RatherAnother, ///< what they have on there counted for more
		RatherWithout  ///< with nothing on there: it goes in other slots too, where something counted for more
	};

	struct NotWorn {
		AskedBy		  askedBy;
		WhyNot		  why = WhyNot::NoneInColony;
		ecs::EntityID owner = ecs::kInvalidEntity; ///< SomebodyElses: of the nearest, or who was told to wear it
	};

	/// How a slot came out against what was asked for there: by hand, then by the assigned outfit, then by each condition
	/// that holds, from the top.
	struct SlotAnswer {
		std::optional<AskedBy> metFor;	///< the first that is met by what they'd have there, or by having nothing there
		std::optional<NotWorn> notWorn; ///< the first that isn't, unless what they'd have on is for one before it
	};

	struct Worn {
		size_t candidate = 0; ///< an index
		/// The caller stores it with the garment, for every garment in the answer, and gives it back as Candidate::putOnFor. That
		/// goes for one they had on already too: what it was on for may be over, and it stays, on for nothing now.
		PutOnFor putOnFor;
	};

	struct ClothesChoice {
		std::vector<Worn>  wear; ///< all they'd have on. No two clash.
		BySlot<SlotAnswer> slots;
	};

	struct ChooseClothesArgs {
		const ColonyOutfits& colony;
		ecs::EntityID		 colonist = ecs::kInvalidEntity;
		const Moment&		 moment; ///< read with `colony.definitions()`
		/// In the same order every run: of two as good, the first is chosen.
		///
		/// What `colonist` has on, the garment they were told to wear, wherever and whoever's it is, and what they know of
		/// nearby. For notWorn to tell its reasons apart it also needs one garment, if there is any, of each kind asked for:
		/// the nearest, however far off or whoever's.
		std::span<const Candidate> candidates;
		const OutfitWeights&	   weights;
	};

	/// What `colonist` would wear, and would choose again once it is on.
	///
	/// A garment worn in no clothing slot, a pack, is gear and is left out of it. Armour is chosen like anything else, asleep
	/// or not, so the caller takes it off for sleep.
	///
	/// The caller goes through with a choice once they set off, and asks again only for a new reason. Halfway to a shirt the
	/// rest of the choice may be over the limit on the walk, and they'd turn back.
	///
	/// Cost: a round for each garment that changes and two more, each trying every candidate within reach against what is
	/// on. It starts over when the answer leaves out something that was asked for and can be had. All of that is done again
	/// with the answer on when that isn't what they have on now, and up to twice more until it settles, which is rare. It
	/// looks at nothing but the candidates.
	[[nodiscard]] ClothesChoice chooseClothes(const ChooseClothesArgs& args);

	/// How much of `effect` a garment has, made of `material`.
	[[nodiscard]] float effectOf(const assets::GarmentDef& garment, const assets::ItemProperties* material, std::string_view effect);

	/// The reason as the player reads it: "no gloves in the colony". `asked` is what the screen calls what was asked for,
	/// and `ownerName` whose it is, for SomebodyElses.
	[[nodiscard]] std::string describe(const NotWorn& notWorn, std::string_view asked, std::string_view ownerName);

} // namespace outfits
