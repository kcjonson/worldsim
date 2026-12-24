#pragma once

// Owner Component
//
// Whose a unique item, a bed, or a storage container is. A thing without one is shared. Added and removed only in
// UniqueItems.cpp, by setOwner, giveTo, and setCommunal and when the colonist is gone, and never written in place, so
// World::revisionOf<Owner> moves with every change.
//
// Related docs:
// - /docs/design/game-systems/colonists/ownership.md

#include "../EntityID.h"

namespace ecs {

	struct Owner {
		EntityID colonist = kInvalidEntity;
		bool	 given = false; ///< by the player, so it isn't let go for having been replaced

		bool operator==(const Owner&) const = default;
	};

} // namespace ecs
