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

	class World;

	/// Whether goods taken from storage for the root goal `rootGoalId` leave the storage container the minimum its own rules
	/// set: only those bound for another storage container do, or two would empty each other by turns. A craft, a building
	/// site, and a colonist fetching for himself (no root, 0) may take the last unit, which opens the work that fills it up
	/// again. Goods for a goal that is gone leave it too, as nothing wants them now.
	[[nodiscard]] bool leavesMinimum(uint64_t rootGoalId);

	/// How many of the `held` units of `item` in `storageContainer` are beyond the minimum its own rules set: what a taker
	/// that leaves it (leavesMinimum) may have. One that is somebody's keeps no minimum of shared goods.
	[[nodiscard]] uint32_t
	unitsAboveMinimum(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item, uint32_t held);

	/// Whether `item`, held in `storageContainer`, may be taken from it by its id and the minimum still be left: a shared one
	/// only while there are more than that, one that is somebody's always, as it is no part of the minimum.
	[[nodiscard]] bool isBeyondMinimum(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, EntityID item);

	/// Whether the rule that decides for `item` in `storageContainer` names it. Goods leave one shared container for another
	/// only by such a rule: a category rule pulls nothing.
	[[nodiscard]] bool isNamedByRule(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item);

	/// Whether work stocking `destination`, which ranks `destinationRank` for `item`, may pull it out of `source`, whose own
	/// level for it is `sourceLevel`. From a shared one only what a rule of the destination names, and only from below its
	/// rank. Out of one that is somebody's, whatever the levels and the rule: shared goods don't belong in it.
	[[nodiscard]] bool mayPull(
		const World& world, const assets::AssetRegistry& registry, EntityID source, uint8_t sourceLevel, EntityID destination, uint8_t destinationRank,
		uint32_t item
	);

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

	/// The owner of each `item` the colony knows of, lying loose, in a storage container, or on one of them, when every one
	/// is somebody's; empty when it knows of none or one is shared.
	[[nodiscard]] std::vector<EntityID> ownersOfEveryKnown(World& world, const assets::AssetRegistry& registry, uint32_t item);

	/// The items, by defNameId, a colonist could fetch for a destination that is no storage container: lying loose, or in a
	/// storage container whatever its priority and its minimum. What a crafting station holds is that station's. `knownGone`
	/// is as for collectLooseSources.
	[[nodiscard]] std::unordered_set<uint32_t>
	collectColonyStock(World& world, const assets::AssetRegistry& registry, const std::unordered_set<PlaceKey>& knownGone = {});

} // namespace ecs
