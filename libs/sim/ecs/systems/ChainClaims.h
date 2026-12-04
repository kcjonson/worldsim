#pragma once

// The claims each task chain holds, stage by stage. See /docs/technical/task-claims.md (Chain claims).
// AIDecisionSystem records a chain's claims at acceptance; ActionSystem rewrites them as the chain
// advances; a cleared task drops them with it.

#include "../ClaimIndex.h"
#include "../EntityID.h"
#include "../GoalTaskRegistry.h"
#include "../components/Task.h"

#include <cstdint>
#include <optional>

namespace assets {
	class AssetRegistry;
	struct AssetDefinition;
} // namespace assets

namespace ecs {

	class World;
	struct Inventory;
	struct Memory;

	/// What a root still needs of an item that no other task is bringing: `need`, its remaining need,
	/// less the in-flight claims of every task `exclude` leaves out (task-claims.md, Availability). The
	/// AI passes the need its update cached; the deposit leg reads it from the world.
	[[nodiscard]] uint32_t
	rootAvailable(uint32_t need, const ClaimIndex& claims, uint64_t rootGoalId, uint32_t itemDefNameId, ClaimExclusion exclude);

	/// The basis work toward `root` counts against: cutting to stock a storage container counts toward its minimum,
	/// everything else toward its stock target.
	[[nodiscard]] NeedBasis harvestBasis(const GoalTask& root);

	/// The goods `task`, a haul or a cut, carries toward the root its own InFlight names
	/// (cargoOnClaims). 0 for any other task.
	[[nodiscard]] uint32_t taskCargo(const Task& task);

	/// The goods a colonist's task, current or suspended, carries toward `rootGoalId`.
	[[nodiscard]] uint32_t claimedCargo(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId);

	/// Is the item its carrier's own until a task carries it toward a root: food is its provisions and a
	/// tool its equipment (task-claims.md, Provisions and equipment)? False for an unknown item.
	[[nodiscard]] bool carriedAsOwn(const assets::AssetDefinition* definition);

	/// What the colonist may deliver toward `rootGoalId` of the `held` units of an item it carries: all
	/// of anything it does not carry as its own (carriedAsOwn); of its food and tools, only what its task
	/// or suspended record carries toward that root. The rest is its provisions and equipment, never cargo.
	[[nodiscard]] uint32_t cargoToward(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId, uint32_t held, bool asOwn);

	/// The cargo claims `task` hands to the next leg of the same gathering (a further cut, or the
	/// carry-in), with its instance id and sequence, so goods carried between two cuts are never
	/// uncommitted (task-claims.md, Batching). Nothing when it carries none of the item toward the root.
	[[nodiscard]] std::optional<SuspendedWork> handOverCargo(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId);

	/// Record the claims of the chain `task` was just accepted for. Reads the task's own fields, so it
	/// runs after selection has filled them. `task.claims` holds nothing, or only the cargo claims it
	/// took over (handOverCargo, or an adopted suspended record), which a cut or a pile pickup counts as
	/// carried and a carry-in resizes to what it delivers.
	void recordChainClaims(
		World& world, RemainingNeedCache& needs, const ClaimIndex& claims, const assets::AssetRegistry& registry, const Memory& memory,
		const Inventory& inventory, Task& task
	);

	/// A cut has landed: the harvest's Use drops, and it brings `quantity` of `itemDefNameId` to
	/// `destination` toward `rootGoalId` (In-flight and Inbound), as its own deposit leg.
	void harvestToDeliveryLeg(Task& task, uint64_t rootGoalId, EntityID destination, uint32_t itemDefNameId, uint32_t quantity);

	/// The item a task's chain carries for its root: a haul's item, or a cut's yield. 0 for anything else.
	[[nodiscard]] uint32_t chainItem(const Task& task);

	/// The chain has taken what it will take from its source (a pickup, a withdraw, or arriving with the
	/// goods already in hand): Use and SourceQuantity drop, Inbound and InFlight become `carried`, capped
	/// at what they were, and a haul delivers no more than that. A claim left at 0 drops.
	void claimsToDeliveryLeg(Task& task, uint32_t carried);

	/// The suspended record a need would leave of `task`, a haul or a cut carrying goods the colonist
	/// keeps: its Inbound and InFlight capped at `held`, the units of the item it still carries, and at
	/// what it carries (a cut's yield still on the plant is not held). Nothing when the haul has not
	/// reached its source yet, or nothing is held.
	[[nodiscard]] std::optional<SuspendedWork> suspendableWork(const Task& task, uint32_t held);

	/// Keep `task`'s suspended record true to what the colonist still holds and to its root: gone when none
	/// of the goods are left (eaten, used, dropped); abandoned, its cargo with it (Task::abandoned), when its
	/// root goal is gone or wants no more of the item; else its claims capped at what is held. Called before
	/// the claim index is rebuilt, so the index never counts goods that are not there or not wanted.
	void refreshSuspended(World& world, RemainingNeedCache& needs, const assets::AssetRegistry& registry, const Inventory& inventory, Task& task);

	/// `quantity` of the item the task carried has left the colonist: a deposit put it where it was going, or an
	/// interruption put it away or dropped it. The task's Inbound and InFlight for it shrink by that, so what they
	/// still name is cargo he still holds, and a unit already on the ground is never noted as abandoned as well.
	void cargoGone(Task& task, uint32_t itemDefNameId, uint32_t quantity);

	/// The units of the item the task's claims and its suspended record carry toward their roots.
	[[nodiscard]] uint32_t cargoClaimed(const Task& task, uint32_t itemDefNameId);

	/// `task`, just accepted, carries on what its claims name of the cargo the task before it abandoned (a
	/// handed-over gathering, an adopted record): that much is abandoned no longer.
	void carryAbandonedOn(Task& task);

	/// `task` carries on `quantity` of the item among the cargo noted as abandoned: for a chain that takes the
	/// goods on by its option's plan, before any of its steps has claimed them.
	void carryAbandonedOn(Task& task, uint32_t itemDefNameId, uint32_t quantity);

	/// Is the item set down when its delivery ends with the colonist still carrying it (Task::abandoned)? A tool
	/// is, so one lifted for a root never passes for his equipment. Food is not: it is kept, as provisions.
	[[nodiscard]] bool setDownWhenAbandoned(const assets::AssetDefinition* definition);

	/// Does `task`, a hand-written task just accepted, take the goods of its suspended record on (same root, item, and
	/// destination): their carry-in, or a further cut that carries them along? Never a chain's cargo.
	[[nodiscard]] bool adoptsSuspended(const Task& task);

	/// Does a chain's option of a gathering leg (a cut, or the carry-in) for `goal`, its goods going to `destination`,
	/// take the goods of `record` on: a chain's cargo for the same root and item, inbound to the same destination?
	[[nodiscard]] bool adoptsSuspended(const SuspendedWork& record, const ChainGoal& goal, EntityID destination);

	/// Take over `cargo`, a suspended record or a handed-over gathering: its instance id, sequence,
	/// and claims, which recordChainClaims then sizes to the new task.
	void takeOverCargo(Task& task, const SuspendedWork& cargo);

} // namespace ecs
