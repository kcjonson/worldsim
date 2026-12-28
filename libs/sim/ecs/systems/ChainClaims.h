#pragma once

// The claims each task chain holds, stage by stage. See /docs/technical/task-claims.md (Chain claims).
// A chain's claims are named on its steps and taken by the runner (ActionSystem::startChain), which rewrites them as
// the chain advances; a cleared task drops them with it.

#include "../ClaimIndex.h"
#include "../EntityID.h"
#include "../GoalTaskRegistry.h"
#include "../Ownership.h"
#include "../UniqueItems.h"
#include "../components/Task.h"

#include <cstdint>
#include <optional>

namespace assets {
	class AssetRegistry;
	struct AssetDefinition;
} // namespace assets

namespace ecs {

	class LoosePileIndex;
	class World;
	struct Inventory;
	struct Memory;

	/// The basis work toward `root` counts against: cutting to stock a storage container counts toward its minimum,
	/// everything else toward its stock target.
	[[nodiscard]] NeedBasis harvestBasis(const GoalTask& root);

	/// The goods `task`, a work chain, carries toward the root its own InFlight names (cargoOnClaims). 0 for any other task.
	[[nodiscard]] uint32_t taskCargo(const Task& task);

	/// The goods a colonist's task and the records in his load carry toward `rootGoalId`.
	[[nodiscard]] uint32_t claimedCargo(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId);

	/// The same over every item `counts(itemDefNameId)` admits.
	template <typename Counts>
	[[nodiscard]] uint32_t claimedCargoOf(const Task& task, uint64_t rootGoalId, Counts&& counts) {
		uint32_t   cargo = 0;
		const auto add = [&](const auto& claims) {
			for (const Claim& claim : claims) {
				if (claim.kind() == ClaimKind::InFlight && claim.target().goalId() == rootGoalId && counts(claim.itemDefNameId())) {
					cargo += cargoOnClaims(claims, rootGoalId, claim.itemDefNameId());
				}
			}
		};
		add(task.claims);
		for (const SuspendedWork& record : task.load) {
			add(record.claims);
		}
		return cargo;
	}

	/// What `task` has promised `rootGoalId` and has yet to fetch: its InFlight beyond the goods it already carries there.
	[[nodiscard]] uint32_t promisedBeyondCargo(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId);

	/// Is the item its carrier's own until a task carries it toward a root: food is its provisions and a
	/// tool its equipment (task-claims.md, Provisions and equipment)? False for an unknown item.
	[[nodiscard]] bool carriedAsOwn(const assets::AssetDefinition* definition);

	/// What the colonist may deliver toward `rootGoalId` of the `held` units of an item it carries: all
	/// of anything it does not carry as its own (carriedAsOwn); of its food and tools, only what its task
	/// or a suspended record carries toward that root. The rest is its provisions and equipment, never cargo.
	[[nodiscard]] uint32_t cargoToward(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId, uint32_t held, bool asOwn);

	/// The cargo claims `task` hands to the next leg of the same gathering (a further cut, or the
	/// carry-in), with its instance id and sequence, so goods carried between two cuts are never
	/// uncommitted (task-claims.md, Batching). Nothing when it carries none of the item toward the root.
	[[nodiscard]] std::optional<SuspendedWork> handOverCargo(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId);

	/// Follow a goal moved under another root (a mark a region joined or let go, MarkRegistry::placeGoal): the task's
	/// chain and its suspended records take the goal's root now, and their InFlight claims are filed under it, so the
	/// cargo they carry still reads as theirs and the old root keeps no phantom in-flight count. Called before the claim
	/// index is built.
	void followMovedRoots(Task& task);

	/// The item a work chain carries for its root: the goal's item, a cut's yield. 0 for anything else.
	[[nodiscard]] uint32_t chainItem(const Task& task);

	/// The suspended record a need would leave of `task`, a work chain carrying goods the colonist
	/// keeps: its Inbound and InFlight capped at `held`, the units of the item it still carries, and at
	/// what it carries (a cut's yield still on the plant is not held). Nothing when the chain has not
	/// taken its goods yet, or nothing is held.
	[[nodiscard]] std::optional<SuspendedWork> suspendableWork(const Task& task, uint32_t held);

	/// Keep each record in `task`'s load true to what the colonist still holds and to its root: gone when none
	/// of the goods are left (eaten, used, dropped); abandoned, its cargo with it (Task::abandoned), when its
	/// root goal is gone or wants no more of the item; else its claims capped at what is held. Called before
	/// the claim index is rebuilt, so the index never counts goods that are not there or not wanted.
	void refreshLoad(World& world, RemainingNeedCache& needs, const assets::AssetRegistry& registry, const Inventory& inventory, Task& task);

	/// `quantity` of the item the task carried has left the colonist: a deposit put it where it was going, or an
	/// interruption put it away or dropped it. The task's Inbound and InFlight for it shrink by that, so what they
	/// still name is cargo he still holds, and a unit already on the ground is never noted as abandoned as well.
	void cargoGone(Task& task, uint32_t itemDefNameId, uint32_t quantity);

	/// `item`, one of `itemDefNameId`, has left the carrier for its owner: it is off `inventory`. What they carried it for loses
	/// what the rest they hold doesn't cover. True when that is all their chain had taken, so it has nothing left to deliver.
	[[nodiscard]] bool ownedThingGone(const World& world, Task& task, const Inventory& inventory, EntityID item, uint32_t itemDefNameId);

	/// The units of the item the task's claims and its suspended records carry toward their roots.
	[[nodiscard]] uint32_t cargoClaimed(const Task& task, uint32_t itemDefNameId);

	/// The units of `item` among what the task carries for a root, or has given up carrying and not yet set down.
	[[nodiscard]] uint32_t goodsOf(const Task& task, uint32_t item);

	/// Whether some of the tool `item` that `inventory` holds, in a hand, on the belt, or in the pack, is `holder`'s to work
	/// with: one that belongs to him, or more shared ones than `task` carries for a root, or has given up carrying and not yet
	/// set down. One given to somebody else is never his, though he has yet to put it down.
	[[nodiscard]] bool holdsOwnTool(
		const World& world, EntityID holder, const Inventory& inventory, const Task& task, const assets::AssetRegistry& registry, uint32_t item
	);

	/// The first one-hand tool of `toolType` that `inventory` holds and `holder` may keep to work with; 0 for none. With
	/// `ownOnly` it is one he owns; else it may be a shared one he carries as goods, kept as he lets the rest go.
	[[nodiscard]] uint32_t heldToolOf(
		const World& world, EntityID holder, const Inventory& inventory, const assets::AssetRegistry& registry, const std::string& toolType, bool ownOnly = false
	);

	/// Whether its holder has a tool of his own (holdsOwnTool) that cuts `definition`, or a cut of it takes none.
	[[nodiscard]] bool holdsOwnToolToCut(
		const World& world, EntityID holder, const Inventory& inventory, const Task& task, const assets::AssetRegistry& registry,
		const assets::AssetDefinition* definition
	);

	/// The shared tool of `toolType` its holder works with, which is none of his goods (holdsOwnTool): one on his belt, then in a
	/// hand, then in his pack. kInvalidEntity when there is none.
	[[nodiscard]] EntityID
	sharedToolToEquip(const World& world, const Inventory& inventory, const Task& task, const assets::AssetRegistry& registry, const std::string& toolType);

	/// `task`, just accepted, carries on what its claims name of the cargo the task before it abandoned (a
	/// handed-over gathering, an adopted record): that much is abandoned no longer.
	void carryAbandonedOn(Task& task);

	/// `task` carries on `quantity` of the item among the cargo noted as abandoned: for a chain that takes the
	/// goods on by its option's plan, before any of its steps has claimed them.
	void carryAbandonedOn(Task& task, uint32_t itemDefNameId, uint32_t quantity);

	/// Is the item set down when its delivery ends with the colonist still carrying it (Task::abandoned)? A tool
	/// is, so one lifted for a root never passes for his equipment. Food is not: it is kept, as provisions.
	[[nodiscard]] bool setDownWhenAbandoned(const assets::AssetDefinition* definition);

	/// `task` carries goods somewhere: its chain's, or a record's.
	[[nodiscard]] bool carriesLoad(const Task& task);

	/// The goods of `record` are on their way to `destination`.
	[[nodiscard]] bool goesTo(const SuspendedWork& record, EntityID destination);

	/// The record in `task`'s load whose goods a chain's option of a gathering leg (a cut, or the carry-in) for `goal`, its
	/// goods going to `destination`, takes on: cargo for the same root and item, inbound to the same destination. nullptr for
	/// none.
	[[nodiscard]] const SuspendedWork* recordToAdopt(const Task& task, const ChainGoal& goal, EntityID destination);

	/// The target a chain walks to and takes from to fetch `item` itself, wherever it is: a pile, a storage container, a
	/// station's store, or `colonist`'s own pack or belt, from which a take draws it into his hand. None while
	/// somebody wears it or another colonist holds it, or when it is another's or gone.
	[[nodiscard]] std::optional<ChainTarget>
	targetOfItem(const World& world, const assets::AssetRegistry& registry, EntityID colonist, EntityID item);
	/// The same, for a caller that has found it: `where` is findItem's answer for it.
	[[nodiscard]] std::optional<ChainTarget> targetOfItem(
		const World& world, const assets::AssetRegistry& registry, EntityID colonist, EntityID item, const std::optional<ItemWhere>& where
	);

	/// Whether `claim` is the use or source claim a step takes on `target`: on the target itself, or on the one item the
	/// target names.
	[[nodiscard]] bool claimsTarget(const Claim& claim, const ChainTarget& target);

	/// What of its item a chain may take from `target`, a loose pile or a storage container: the pile's shared count, or
	/// what the storage container holds that is shared, less the minimum its own rules set when the taker keeps it
	/// (`keepsMinimum`, ecs::leavesMinimum); for a target that names one item, 1 while it is there to take. What is in `claimed` is
	/// no part of it. None when the world has no such source.
	[[nodiscard]] std::optional<uint32_t> takeableUnits(
		const World& world, const LoosePileIndex& piles, const assets::AssetRegistry& registry, const ChainTarget& target, bool keepsMinimum,
		const ItemsClaimed& claimed = {}
	);

} // namespace ecs
