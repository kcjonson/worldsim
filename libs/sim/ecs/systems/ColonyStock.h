#pragma once

// The goods a colonist could fetch for colony work, read alike by the goal systems, the work options, and the dialogs, so
// what the player is told is in stock is what a colonist would go and get, less what one of them knows is gone. See
// /docs/technical/crafting-provisioning-architecture.md (Provisioning model).

#include "../PlaceKey.h"

#include <queries/QueryEvaluator.h>

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class ColonyStorageKnowledge;
	struct ItemWhere;
	class World;

	/// Whether goods taken from storage for the root goal `rootGoalId` leave the storage container the minimum its own rules
	/// set: only those bound for another shared one do, or two would empty each other by turns. A craft, a building site, a
	/// container that is somebody's (mayPull), and a colonist fetching for himself (no root, 0) may take the last unit, which
	/// opens the work that fills it up again. Goods for a goal that is gone leave it too, as nothing wants them now.
	[[nodiscard]] bool leavesMinimum(const World& world, uint64_t rootGoalId);

	/// How many of the `held` shared units of `item` in `storageContainer` are beyond the minimum its own rules set: what a
	/// taker that leaves it (leavesMinimum) may have. The owned ones there count toward the minimum beside them. A container
	/// that is somebody's keeps none.
	[[nodiscard]] uint32_t
	unitsAboveMinimum(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item, uint32_t held);

	/// Whether `item`, held in `storageContainer`, may be taken from it by its id and the minimum still be left. Anybody's
	/// counts toward it alike.
	[[nodiscard]] bool isBeyondMinimum(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, EntityID item);

	/// Whether `storageContainer` seeks `item` (StorageConfiguration::seeksItem). Goods leave one shared container for another
	/// only where it does.
	[[nodiscard]] bool isNamedByRule(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item);

	/// Whether work stocking `destination`, which ranks `destinationRank` for `item`, may pull it out of `source`, whose own
	/// level for it is `sourceLevel`. From a shared one only what a rule of the destination names, and only from below its
	/// rank. Out of one that is somebody's, whatever the levels and the rule: shared goods don't belong in it.
	[[nodiscard]] bool mayPull(
		const World& world, const assets::AssetRegistry& registry, EntityID source, uint8_t sourceLevel, EntityID destination, uint8_t destinationRank,
		uint32_t item
	);

	/// What `container` is worth as a place for `thing`, measured from `from`: its level, the distance, and its being the
	/// thing's owner's own, by the weights in priority-tuning.xml. Which of two takes it, never which job comes first.
	[[nodiscard]] float
	storageWorth(const World& world, const assets::AssetRegistry& registry, EntityID thing, EntityID container, world::WorldPoint from);

	/// Whether hauling may move the one item `thing` from `source`, the storage container it is in or anything else it lies
	/// in, to the storage container `destination`, which `refills` while it is short of its minimum. Owned things only
	/// climb: from lying about, from one that doesn't take them (none moves to such a one), or from somebody else's, to a
	/// shared one, to their owner's own. So while rules and owners stand still nothing goes back to where it was.
	[[nodiscard]] bool
	mayPull(const World& world, const assets::AssetRegistry& registry, EntityID thing, EntityID source, EntityID destination, bool refills);

	/// Every storage container a colonist could take goods from now, with each shared item it holds and how many, its minimum
	/// included: one the colony knows, set up, with room to stand at it.
	[[nodiscard]] std::vector<queries::KnownStorageContainer> collectReachableStores(World& world, const assets::AssetRegistry& registry);

	/// Every storage container and item a colonist could fetch for another storage container now, whatever the two's
	/// priorities, each with the units it may give up: one the colony knows, set up, with room to stand at it, holding more
	/// than its own minimum of shared goods.
	[[nodiscard]] std::vector<queries::KnownStorageContainer> collectPullableStores(World& world, const assets::AssetRegistry& registry);

	/// `memory`'s colonist took the last of what lay at `at`, or looked and saw it gone: they forget it, and of a thing that
	/// can be carried they know it is gone (Memory::knownGone) for as long as another member remembers it there.
	void forgetGone(World& world, Memory& memory, world::WorldPoint at, uint32_t defNameId);

	/// The places some colony member knows to be bare that another still remembers something at.
	[[nodiscard]] std::unordered_set<PlaceKey> collectKnownGone(World& world);

	/// The items, by defNameId, some colony member remembers lying loose. One lying there that is somebody's is no source,
	/// nor is one no longer there whose place is in `knownGone`. Only what tells the player passes that (collectKnownGone);
	/// goals and decisions never do, so whoever still believes in the pile goes to look.
	[[nodiscard]] std::unordered_set<uint32_t> collectLooseSources(World& world, const std::unordered_set<PlaceKey>& knownGone = {});

	/// Whether a colonist could go and get one thing of the kind `item` from `where` it rests: a pile the colony remembers, or
	/// a storage container it knows, set up, with room to stand at it.
	[[nodiscard]] bool isKnownAt(
		World& world, const assets::AssetRegistry& registry, ColonyStorageKnowledge& knowledge, const ItemWhere& where, uint32_t item
	);

	/// The items, by defNameId, of which one that is somebody's could be hauled to the storage container `destination` now: the
	/// colony knows of it (isKnownAt), and hauling may move it there (mayPull). One walk of every thing there is.
	[[nodiscard]] std::unordered_set<uint32_t> collectOwnedToHaul(World& world, const assets::AssetRegistry& registry, EntityID destination);

	/// The owner of each `item` the colony knows of, lying loose, in a storage container, or on one of them, when every one
	/// is somebody's; empty when it knows of none or one is shared.
	[[nodiscard]] std::vector<EntityID> ownersOfEveryKnown(World& world, const assets::AssetRegistry& registry, uint32_t item);

	/// The items, by defNameId, a colonist could fetch for a destination that is no storage container: lying loose, or in a
	/// storage container whatever its priority and its minimum. What a crafting station holds is that station's. `knownGone`
	/// is as for collectLooseSources.
	[[nodiscard]] std::unordered_set<uint32_t>
	collectColonyStock(World& world, const assets::AssetRegistry& registry, const std::unordered_set<PlaceKey>& knownGone = {});

} // namespace ecs
