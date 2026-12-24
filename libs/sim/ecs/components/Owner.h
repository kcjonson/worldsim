#pragma once

// Owner Component
//
// Whose a unique item, a bed, or a storage container is. A thing without one is shared. Added and removed only in
// UniqueItems.cpp, by setOwner and setCommunal and when the colonist is destroyed, and never written in place, so World::revisionOf<Owner> moves with every change.
//
// Related docs:
// - /docs/design/game-systems/colonists/ownership.md

#include "../EntityID.h"

namespace ecs {

	struct Owner {
		EntityID colonist = kInvalidEntity;
	};

} // namespace ecs
