#pragma once

// ClothesChange Component
//
// The garments a colonist has still to put on, take off, or put away, in order. Filed by ecs::changeClothes, worked
// through one chain at a time between jobs (AIDecisionSystem::addChangeOption), and gone once every step is done.
//
// Related docs:
// - /docs/design/game-systems/colonists/clothing/dressing.md (Swapping)
// - /docs/technical/queries-and-chains.md (Changing clothes)

#include "../EntityID.h"

#include <outfits/PutOnFor.h>

#include <cstdint>
#include <vector>

namespace ecs {

	struct ClothesStep {
		/// Two are the game's own: PutAway, for what came off, has no place on them, and is on its way to a storage container,
		/// and TakeBack, for what they set down to have a hand for a garment and pick up again.
		enum class Kind : std::uint8_t { PutOn, TakeOff, PutAway, TakeBack };

		Kind	 kind = Kind::PutOn;
		EntityID item = kInvalidEntity;
		/// Kept as UniqueItem::putOnFor while the garment is on.
		outfits::PutOnFor putOnFor;
		/// Set on what they took off to sleep and will put on again: only its going on, or its being theirs no longer, ends
		/// the step.
		bool laidBy = false;
		/// Set on a PutOn once they have taken the garment up, and whether that made a shared one theirs: what is undone if
		/// they are told not to put it on after all.
		bool taken = false;
		bool madeTheirs = false;
		/// Set on a step to be done on the way to bed, ahead of the sleep it is for.
		bool beforeBed = false;
	};

	struct ClothesChange {
		std::vector<ClothesStep> steps;
	};

} // namespace ecs
