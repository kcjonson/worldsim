#pragma once

// The goods a colonist could fetch for colony work, read alike by the goal systems, the work options, and the dialogs, so
// what the player is told is in stock is what a colonist would go and get, less what one of them knows is gone. See
// /docs/technical/crafting-provisioning-architecture.md (Provisioning model).

#include "../ClaimIndex.h"
#include "../PlaceKey.h"
#include "../StorageLevels.h"
#include "../WhereItGoes.h"

#include <queries/QueryEvaluator.h>

#include <cstdint>
#include <map>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	struct ChainGoal;
	class ColonyStorageKnowledge;
	struct GoalTask;
	struct ItemWhere;
	class StorageContainerRoomCache;
	class World;

	/// Whether goods taken from storage for the root goal `rootGoalId` leave the storage container the minimum its own rules
	/// set: only those bound for another shared one do, or two would empty each other by turns. A craft, a building site, a
	/// container that is somebody's (mayPull), and a colonist fetching for himself (no root, 0) may take the last unit, which
	/// opens the work that fills it up again. Goods for a goal that is gone leave it too, as nothing wants them now.
	[[nodiscard]] bool leavesMinimum(const World& world, uint64_t rootGoalId);

	/// How many of the `held` shared units of `item` in `storageContainer` are beyond the minimums its own rules set for the
	/// item and for its category (StorageLevel::spare): what a taker that leaves them (leavesMinimum) may have. `held` leaves
	/// out what is in `claimed`, which is as good as gone. The owned ones there count toward a minimum beside them. A
	/// container that is somebody's keeps none. `totals` is as for storageLevelOf.
	[[nodiscard]] uint32_t unitsAboveMinimum(
		const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item, uint32_t held,
		const ItemsClaimed& claimed = {}, std::optional<CategoryTotals>* totals = nullptr
	);

	/// Whether `item`, held in `storageContainer`, may be taken from it by its id and the minimums still be left, once all that
	/// the tasks `claimed` reads are on their way for has gone. Anybody's counts toward them alike.
	[[nodiscard]] bool isBeyondMinimum(
		const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, EntityID item, const ItemsClaimed& claimed = {}
	);

	/// Whether a rule of `storageContainer` names `item` (StorageConfiguration::seeksItem).
	[[nodiscard]] bool isNamedByRule(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item);

	/// Whether work stocking `destination`, which ranks `destinationRank` for `item`, may pull it out of `source`, whose own
	/// level for it is `sourceLevel`. From a shared one only from below its rank, and only what a rule of the destination names
	/// or, while it refills, whatever it takes. Out of one that is somebody's, whatever the levels and the rule: shared goods don't belong in it.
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
	/// `claimed` is as for isBeyondMinimum.
	[[nodiscard]] bool mayPull(
		const World& world, const assets::AssetRegistry& registry, EntityID thing, EntityID source, EntityID destination, bool refills,
		const ItemsClaimed& claimed = {}
	);

	/// Where things somebody owns could go once what others are bringing counts as there, whoever asks: he who picks a haul, he
	/// who has to turn elsewhere with one, and the work table. Each storage container is asked once for each kind of item, so
	/// keep one no longer than the claims it reads stand still.
	class OpenStorage {
	  public:
		/// What `self` holds counts as not there yet, and so does the thing he is on a haul with, `running`.
		OpenStorage(
			World& world, const assets::AssetRegistry& registry, StorageContainerRoomCache& rooms, const ClaimIndex& claims, ClaimExclusion self = {},
			const ChainGoal* running = nullptr
		);

		struct Way {
			const GoalTask* root = nullptr; ///< the goal that stocks it
			StorageChoice	choice;
		};
		/// Those of `choices` (storageFor) that `thing`, in the storage container `source` or kInvalidEntity, may still go to,
		/// the best first (rankStorage).
		[[nodiscard]] std::vector<Way> waysFor(EntityID thing, EntityID source, std::span<const StorageChoice> choices);

	  private:
		struct Room {
			const GoalTask* root = nullptr; ///< none while it takes no more of the item
			bool			isShort = false;
			float			missingShare = 0.0F;
		};
		[[nodiscard]] const Room& roomIn(EntityID container, uint32_t item);

		World&									  world;
		const assets::AssetRegistry&			  registry;
		StorageContainerRoomCache&				  rooms;
		const ClaimIndex&						  claims;
		ClaimExclusion							  self;
		const ChainGoal*						  running;
		std::map<std::pair<EntityID, uint32_t>, Room> asked;
	};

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
