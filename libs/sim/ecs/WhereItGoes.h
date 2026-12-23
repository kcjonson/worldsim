#pragma once

// Where a colonist's own thing goes when they take it off or put it down. The one answer to that: whatever they put
// away asks here. It stays theirs wherever it goes.
//
// Related docs:
// - /docs/design/game-systems/colonists/ownership.md (Where a thing goes when it's put away)
// - /docs/design/game-systems/colonists/clothing/dressing.md (Swapping)

#include "EntityID.h"

#include <cstdint>
#include <functional>

namespace ecs {

	class World;

	struct PutAwayPlace {
		enum class Kind : std::uint8_t { OnThem, Container, Ground };

		Kind	 kind = Kind::Ground;
		EntityID container = kInvalidEntity;

		bool operator==(const PutAwayPlace&) const = default;
	};

	/// Whether a colonist can get to a storage container.
	using ContainerReach = std::function<bool(EntityID container)>;

	/// Where `item`, `colonist`'s own and on them or just off them, goes. The first of these that takes it:
	///   1. on them, in the pack, while nothing else they carry, wear, or are to put on fills the same slot
	///   2. the nearest storage container of theirs within `within` metres
	///   3. the nearest shared one within that they know of
	///   4. on them after all: a thing isn't left lying about for want of a box
	///   5. the ground where they stand
	/// `canReach`, when set, rules out storage containers they can't get to.
	[[nodiscard]] PutAwayPlace
	whereItGoes(const World& world, EntityID colonist, EntityID item, float within, const ContainerReach& canReach = {});

	/// Whether the storage container `container` takes `item` now: set down, set to take its kind, with room for it, and
	/// shared or `colonist`'s.
	[[nodiscard]] bool containerTakes(const World& world, EntityID colonist, EntityID container, EntityID item);

} // namespace ecs
