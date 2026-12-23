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

#include <cstdint>
#include <string>
#include <vector>

namespace ecs {

	struct ClothesStep {
		/// PutAway is the game's own: what came off, has no place on them, and is on its way to a storage container.
		enum class Kind : std::uint8_t { PutOn, TakeOff, PutAway };

		Kind	 kind = Kind::PutOn;
		EntityID item = kInvalidEntity;
		/// The condition a garment goes on for, kept as UniqueItem::putOnFor while it is on; empty for none.
		std::string putOnFor;
	};

	struct ClothesChange {
		std::vector<ClothesStep> steps;
	};

} // namespace ecs
