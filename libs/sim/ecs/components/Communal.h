#pragma once

// Communal Component
//
// The tag a bed holds while the player has set it for anyone to sleep in: it has no Owner, and sleeping in it gives it
// none. Added by setCommunal and taken off by setOwner, in UniqueItems.cpp.
//
// Related docs:
// - /docs/design/game-systems/colonists/ownership.md

namespace ecs {

	struct Communal {};

} // namespace ecs
