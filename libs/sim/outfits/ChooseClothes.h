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
	};

	/// Why somebody isn't wearing what was asked for.
	enum class WhyNot : uint8_t {
		NoneInColony,
		SomebodyElses, ///< every one of them is
		TooFar,		   ///< every one they may take is
		RatherNot	   ///< something else counted for more
	};

	struct NotWorn {
		WhyNot		  why = WhyNot::NoneInColony;
		ecs::EntityID owner = ecs::kInvalidEntity; ///< SomebodyElses: of the nearest
	};

	struct ClothesChoice {
		/// All they'd have on, as indices into the candidates. No two clash.
		std::vector<size_t> wear;
		/// Set for a slot where they wouldn't wear what counts most there: the types ticked by hand, else what the assigned
		/// outfit names, else what the highest condition that holds asks for.
		BySlot<std::optional<NotWorn>> notWorn;
	};

	/// `candidates` holds what `colonist` has on and what they know of nearby. For notWorn to tell its reasons apart it also
	/// needs one garment, if there is any, of each kind asked for: the nearest, however far off or whoever's.
	///
	/// A garment worn in no clothing slot, a pack, is gear and is left out of it.
	///
	/// Cost: a round for each garment that changes and one more, each trying every candidate within reach against what is
	/// on. It looks at nothing but the candidates.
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
