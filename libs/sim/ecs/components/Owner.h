#pragma once

// Owner Component
//
// Whose a unique item, a bed, or a storage container is. A thing without one is shared. Added and removed only by setOwner
// (UniqueItems.h) and never written in place, so World::revisionOf<Owner> moves with every change.
//
// Related docs:
// - /docs/design/game-systems/colonists/ownership.md

#include "../EntityID.h"

namespace ecs {

	struct Owner {
		EntityID colonist = kInvalidEntity;
	};

} // namespace ecs
