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

	/// A garment a colonist could wear, or has on.
	struct Candidate {
		ecs::EntityID				  item = ecs::kInvalidEntity;
		std::string_view			  defName;
		const assets::GarmentDef*	  garment = nullptr;
		const assets::ItemProperties* material = nullptr;			 ///< of what it is made of; null leaves its effects as they are
		ecs::EntityID				  owner = ecs::kInvalidEntity; ///< kInvalidEntity for a shared one
		float						  distance = 0.0F;			 ///< metres to walk; 0 for what is on them or in their pack
		bool						  worn = false;
		std::string_view			  putOnFor = {}; ///< for what is worn: what chooseClothes said of it (Worn) when it went on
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
		RatherAnother, ///< what they have on there counted for more
		RatherWithout  ///< with nothing on there: it goes in other slots too, where something counted for more
	};

	struct NotWorn {
		AskedBy		  askedBy;
		WhyNot		  why = WhyNot::NoneInColony;
		ecs::EntityID owner = ecs::kInvalidEntity; ///< SomebodyElses: of the nearest
	};

	/// How a slot came out against what was asked for there: by hand, then by the assigned outfit, then by each condition
	/// that holds, from the top.
	struct SlotAnswer {
		std::optional<AskedBy> wornFor; ///< the first that asks for what they'd have on
		std::optional<NotWorn> notWorn; ///< the first of all, when it isn't that
	};

	struct Worn {
		size_t candidate = 0; ///< an index
		/// The condition with an amount that put it on (ClothingCondition::id), or empty. The caller keeps it with the garment
		/// for as long as it is on, and gives it back as Candidate::putOnFor.
		std::string_view putOnFor;
	};

	struct ClothesChoice {
		std::vector<Worn>  wear; ///< all they'd have on. No two clash.
		BySlot<SlotAnswer> slots;
	};

	/// `candidates` holds what `colonist` has on and what they know of nearby. For notWorn to tell its reasons apart it also
	/// needs one garment, if there is any, of each kind asked for: the nearest, however far off or whoever's.
	///
	/// A garment worn in no clothing slot, a pack, is gear and is left out of it.
	///
	/// The caller goes through with a choice once they set off, and asks again only for a new reason. Halfway to a shirt the
	/// rest of the choice may be over the limit on the walk, and they'd turn back.
	///
	/// Cost: a round for each garment that changes and two more, each trying every candidate within reach against what is
	/// on; all of that once, and once more for each condition with an amount that holds. It looks at nothing but the
	/// candidates.
	[[nodiscard]] ClothesChoice chooseClothes(
		const ColonyOutfits&	   colony,
		ecs::EntityID			   colonist,
		const Moment&			   moment,
		std::span<const Candidate> candidates,
		const OutfitWeights&	   weights
	);

	/// How much of `effect` a garment has, made of `material`.
	[[nodiscard]] float effectOf(const assets::GarmentDef& garment, const assets::ItemProperties* material, std::string_view effect);

	/// The reason as the player reads it: "no gloves in the colony". `asked` is what the screen calls what was asked for,
	/// and `ownerName` whose it is, for SomebodyElses.
	[[nodiscard]] std::string describe(const NotWorn& notWorn, std::string_view asked, std::string_view ownerName);

} // namespace outfits
