#pragma once

// Where a garment goes that a colonist has taken off, or no longer puts on. It stays theirs wherever it goes. Two other
// moments have rules of their own: a garment in a hand that is needed stays with them (storeOrDropHeld), and what they lay
// by to sleep lies beside the bed (ActionSystem::layGearBy).
//
// Related docs:
// - /docs/design/game-systems/colonists/ownership.md (Where a thing goes when it's put away)
// - /docs/design/game-systems/colonists/clothing/dressing.md (Swapping)

#include "EntityID.h"

#include <world/coordinates/WorldPoint.h>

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

	/// Where `item`, on `colonist`, just off them, or beside them, goes. The first of these that takes it, 1 and 4 only for
	/// one that is theirs:
	///   1. on them, in the pack, while nothing else they carry, wear, or are to put on fills the same slot
	///   2. the nearest storage container of theirs within `within` metres
	///   3. the nearest shared one within that they know of
	///   4. on them after all: a thing isn't left lying about for want of a box
	///   5. the ground where they stand
	/// `canReach`, when set, rules out storage containers they can't get to.
	[[nodiscard]] PutAwayPlace
	whereItGoes(const World& world, EntityID colonist, EntityID item, float within, const ContainerReach& canReach = {});

	/// Whether the storage container `container` takes `item` now, whoever brings it: set down, set to take its kind, with
	/// room for it, and shared, or its owner's own.
	[[nodiscard]] bool containerTakes(const World& world, EntityID container, EntityID item);

	/// The storage container `item` should go in, whoever asks: of those that take it (containerTakes) and hauling may move it
	/// to from `source` (mayPull), the one worth most from `from`, where it is (storageWorth), then the nearest.
	/// kInvalidEntity when nothing within `within` metres is better than where it is. `admits`, when set, rules out others.
	[[nodiscard]] EntityID bestStorageFor(
		const World&		  world,
		EntityID			  item,
		EntityID			  source,
		world::WorldPoint	  from,
		float				  within,
		const ContainerReach& admits = {}
	);

} // namespace ecs
