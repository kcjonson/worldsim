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
#include <vector>

namespace ecs {

	class World;
	struct ResourceStack;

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

	/// A storage container a thing may go in, and what it is picked by.
	struct StorageChoice {
		EntityID container = kInvalidEntity;
		float	 worth = 0.0F; ///< storageWorth, from where the thing is
		float	 meters = 0.0F;
		bool	 own = false;	  ///< the thing's owner's
		bool	 isShort = false; ///< of its minimum
		float	 missingShare = 0.0F; ///< of that minimum (StorageLevel::missingShare), as OpenStorage::waysFor finds it
	};

	/// Puts `choices` best first. Of the shared ones those short of their minimum go before the rest, and each of the two then
	/// by worth and by distance. The owner's own is weighed by its worth against the shared one whose turn it is.
	void rankStorage(std::vector<StorageChoice>& choices);

	/// Whether the storage container `container` takes `item` now, whoever brings it: set down, set to take its kind, with
	/// room for it, and shared, or its owner's own.
	[[nodiscard]] bool containerTakes(const World& world, EntityID container, EntityID item);

	/// Whether something waits for the goods of `pile`, of the kind `defNameId`, to be in storage, whichever container takes
	/// them: the player asked for them (Goods::askedFor), or a field lacks them as seed.
	[[nodiscard]] bool isAwaitedInStorage(const World& world, const ResourceStack& pile, uint32_t defNameId);

	/// Whether hauling goes `meters` from a storage container for goods to put in it: as far as any work goes while
	/// something needs them (it is short of its minimum, or isAwaitedInStorage), and no farther than
	/// PriorityConfig::getStockingMeters for what only stocks it.
	[[nodiscard]] bool isInHaulingReach(float meters, bool isNeeded);

	/// A shared storage container that takes some goods now, whoever brings them.
	struct StorageTaking {
		EntityID		  container = kInvalidEntity;
		world::WorldPoint at;
		bool			  isShort = false; ///< of its minimum of them
	};
	/// Those that take goods of `defNameId`: set down, set to take that kind, with room for it, and somewhere to stand beside
	/// them.
	[[nodiscard]] std::vector<StorageTaking> storageTaking(const World& world, uint32_t defNameId);

	/// The storage containers within `within` metres of `from`, where `item` is, that it could go in, whoever asks, best first
	/// (rankStorage): those that take it (containerTakes), have room to stand at them, and hauling may move it to from `source`
	/// (mayPull). None when it is well where it is.
	[[nodiscard]] std::vector<StorageChoice>
	storageFor(const World& world, EntityID item, EntityID source, world::WorldPoint from, float within);

	/// The best of those; kInvalidEntity for none. `admits`, when set, rules out others.
	[[nodiscard]] EntityID bestStorageFor(
		const World&		  world,
		EntityID			  item,
		EntityID			  source,
		world::WorldPoint	  from,
		float				  within,
		const ContainerReach& admits = {}
	);

} // namespace ecs
