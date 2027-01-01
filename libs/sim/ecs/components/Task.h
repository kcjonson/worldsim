#pragma once

// Task Component for Colonist AI Decision System
// Tracks the current task a colonist is performing.
// See /docs/design/game-systems/colonists/ai-behavior.md for design details.

#include "../ClaimTarget.h"
#include "../DecisionCause.h"
#include "ChainProgress.h"
#include "Needs.h"

#include <ticks/Tick.h>
#include <world/coordinates/WorldPoint.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace ecs {

/// What a claim commits to. See /docs/technical/task-claims.md.
enum class ClaimKind : uint8_t {
	Use,			// exclusive use of the target, quantity 1
	SourceQuantity, // units to be taken from a pile or storage container
	Slot,			// one slot of a station, bed, or spot; numbered when slotIndex is set
	Inbound,		// units to be deposited at a destination
	InFlight		// units on their way toward a root goal
};


constexpr uint16_t kAnySlot = 0xFFFF;

/// One commitment held by a task. Built only through the factories, which fix each kind's key space,
/// so no claim can be filed under a key space its queries never look in. Only the quantity changes
/// after that, as a chain advances.
class Claim {
  public:
	Claim() = default;

		/// A remembered thing taken whole, or an entity (a storage container, a creature).
		[[nodiscard]] static Claim use(PlaceKey thing) { return {ClaimTarget::worldKey(thing), 0, 1, kAnySlot, ClaimKind::Use}; }
		/// `itemDefNameId` is what kind of thing `entity` is, for one item taken by its id.
		[[nodiscard]] static Claim use(EntityID entity, uint32_t itemDefNameId = 0) {
			return {ClaimTarget::entity(entity), itemDefNameId, 1, kAnySlot, ClaimKind::Use};
		}
		[[nodiscard]] static Claim use(const AnimalKey& animal) { return {ClaimTarget(animal), 0, 1, kAnySlot, ClaimKind::Use}; }
		[[nodiscard]] static Claim use(const fields::StripKey& strip) { return {ClaimTarget::strip(strip), 0, 1, kAnySlot, ClaimKind::Use}; }
		/// Units taken from a remembered pile, or from a storage container.
		[[nodiscard]] static Claim sourceQuantity(PlaceKey pile, uint32_t itemDefNameId, uint32_t quantity) {
			return {ClaimTarget::worldKey(pile), itemDefNameId, quantity, kAnySlot, ClaimKind::SourceQuantity};
	}
		[[nodiscard]] static Claim sourceQuantity(EntityID storageContainer, uint32_t itemDefNameId, uint32_t quantity) {
			return {ClaimTarget::entity(storageContainer), itemDefNameId, quantity, kAnySlot, ClaimKind::SourceQuantity};
	}
	/// kAnySlot is the target's one unnumbered slot (a station), held exclusively like every numbered
	/// one; a numbered slot is one position of several (a builder position).
		[[nodiscard]] static Claim slot(EntityID entity, uint16_t slotIndex = kAnySlot) {
			return {ClaimTarget::entity(entity), 0, 1, slotIndex, ClaimKind::Slot};
	}
		[[nodiscard]] static Claim inbound(EntityID destination, uint32_t itemDefNameId, uint32_t quantity) {
			return {ClaimTarget::entity(destination), itemDefNameId, quantity, kAnySlot, ClaimKind::Inbound};
	}
	[[nodiscard]] static Claim inFlight(uint64_t rootGoalId, uint32_t itemDefNameId, uint32_t quantity) {
			return {ClaimTarget::goal(rootGoalId), itemDefNameId, quantity, kAnySlot, ClaimKind::InFlight};
	}

		[[nodiscard]] const ClaimTarget& target() const { return on; }
		[[nodiscard]] uint32_t			 itemDefNameId() const { return item; } // 0 for a Slot, and for a Use of anything but one item by its id
		[[nodiscard]] uint32_t			 quantity() const { return count; }		// 1 for Use and Slot
		[[nodiscard]] uint16_t			 slotIndex() const { return slotNumber; }
		[[nodiscard]] ClaimKind			 kind() const { return claimKind; }

	void setQuantity(uint32_t newQuantity) { count = newQuantity; }

  private:
		Claim(ClaimTarget newTarget, uint32_t newItem, uint32_t newCount, uint16_t newSlot, ClaimKind newKind)
			: on(newTarget),
		  item(newItem),
		  count(newCount),
		  slotNumber(newSlot),
			  claimKind(newKind) {}

		// An unused slot of a claim list holds this; every claim a list holds is built through a factory.
		ClaimTarget on = ClaimTarget::goal(0);
		uint32_t	item = 0;
		uint32_t	count = 1;
		uint16_t	slotNumber = kAnySlot;
		ClaimKind	claimKind = ClaimKind::Use;
};

/// Fixed-capacity inline claim list, so a task's claims never need the heap; overfilling one is a
/// programming error.
template <uint8_t Capacity>
class BasicClaimList {
  public:
	static constexpr uint8_t kCapacity = Capacity;

	[[nodiscard]] bool push(const Claim& claim) {
		if (count >= kCapacity) {
#ifdef DEVELOPMENT_BUILD
			std::abort();
#endif
			return false;
		}
		items[count++] = claim;
		return true;
	}

	void clear() { count = 0; }

	/// Remove every claim `pred` accepts, keeping the order of the rest.
	template <typename Pred>
	void eraseIf(Pred&& pred) {
		uint8_t kept = 0;
		for (uint8_t index = 0; index < count; ++index) {
			if (!pred(items[index])) {
				items[kept++] = items[index];
			}
		}
		count = kept;
	}

	[[nodiscard]] uint8_t size() const { return count; }
	[[nodiscard]] bool empty() const { return count == 0; }
	[[nodiscard]] const Claim& operator[](uint8_t index) const { return items[index]; }
	[[nodiscard]] Claim* begin() { return items.data(); }
	[[nodiscard]] Claim* end() { return items.data() + count; }
	[[nodiscard]] const Claim* begin() const { return items.data(); }
	[[nodiscard]] const Claim* end() const { return items.data() + count; }

  private:
	std::array<Claim, kCapacity> items{};
	uint8_t count = 0;
};

/// A task's claims. The longest chain (fetch from stock) holds three.
using ClaimList = BasicClaimList<4>;

/// Units of `itemDefNameId` a claim list carries toward `rootGoalId`, when its InFlight names that
/// root: its Inbound less what it has still to take from a source. A haul on its way to its pile
/// carries none of what it will lift there; a delivery leg, a cut carrying what earlier cuts landed,
/// or a pile pickup that took a gathering over carry what their Inbound names beyond that. A thing hauled by its id is held
/// by a Use until it is put, so it is never goods by name.
template <uint8_t Capacity>
[[nodiscard]] uint32_t cargoOnClaims(const BasicClaimList<Capacity>& claims, uint64_t rootGoalId, uint32_t itemDefNameId) {
	uint32_t inbound = 0;
	uint32_t toTake = 0;
	bool	 towardRoot = false;
	for (const Claim& claim : claims) {
		if (claim.itemDefNameId() != itemDefNameId) {
			continue;
		}
		if (claim.kind() == ClaimKind::SourceQuantity || claim.kind() == ClaimKind::Use) {
			toTake += claim.quantity();
		} else if (claim.kind() == ClaimKind::Inbound) {
			inbound += claim.quantity();
			} else if (claim.kind() == ClaimKind::InFlight && claim.target().goalId() == rootGoalId) {
			towardRoot = true;
		}
	}
	return towardRoot && inbound > toTake ? inbound - toTake : 0U;
}

/// Where goods on a colonist were bound.
struct GoodsBound {
	/// For storage: brought in before a better haul.
	bool stocks = false;
	/// The storage container they were taken out of; none for goods gathered.
	EntityID pulledFrom = kInvalidEntity;
	/// The storage container they were pulled for, or gathered for the minimum of; none for others, which go wherever scores best.
	EntityID boundFor = kInvalidEntity;
};

/// One interrupted work task, kept across a need so its claims on the goods still held stay its own.
/// A record only ever holds that item's Inbound and InFlight.
struct SuspendedWork {
	uint64_t		  instanceId = 0;
	uint64_t		  claimSeq = 0;
	uint64_t		  rootGoalId = 0;
	/// The goal the work served, so the record follows it if it moves under another root.
	uint64_t		  goalId = 0;
	uint32_t		  itemDefNameId = 0;
	/// The row of the work table the work was done under (ChainProgress::row).
	assets::EntryHandle<assets::WorkRow> row;
	BasicClaimList<2>					 claims;
	/// He is out searching for a need's source, which may take hours, so the record holds its goods for no one until another
	/// chain starts. On the record, not read off the running chain, so it lasts from one leg of a search to the next.
	bool letGo = false;
	/// ChainGoal::stocks, Task::pulledFrom, and Task::boundFor of the task it was.
	bool	 stocks = false;
	EntityID pulledFrom = kInvalidEntity;
	EntityID boundFor = kInvalidEntity;
	/// Task::deliveryChosen for these goods, which outlasts the chain that put another kind of the load in.
	bool deliveryChosen = false;

	[[nodiscard]] GoodsBound bound() const { return {.stocks = stocks, .pulledFrom = pulledFrom, .boundFor = boundFor}; }
	[[nodiscard]] uint32_t	 cargo() const { return cargoOnClaims(claims, rootGoalId, itemDefNameId); }
};

/// Goods a colonist still holds that a task or a suspended record carried for a root when its claims
/// ended: the item, how many units, and where they were bound (an entry of Task::abandoned).
struct AbandonedCargo {
	uint32_t   itemDefNameId = 0;
	uint32_t   quantity = 0;
	GoodsBound bound;
};

/// One source a need's route request names: where the source is, where a route to it ends (beside the
/// placed obstacle it lies in, or the source itself), and what the task takes from it (the Task fields
/// of the same names). Or one place a delivery may be put down at (DeliveryStands.h): the place, and the
/// site's verdict key as its sourceKey.
struct SourceChoice {
	world::WorldPoint target;
	world::WorldPoint goal;
		PlaceKey		  sourceKey;
	std::uint64_t storageId = 0;
	std::uint32_t itemDefNameId = 0;
	std::uint32_t quantity = 0;
	/// What a pile or storage container had left for him when the round was asked (SourceAvailability::left), which a
	/// meal sized again at the route's answer is capped by; 0 for a cut.
	std::uint32_t left = 0;
	/// The one item it is, taken by its id; kInvalidEntity for goods taken by name.
	EntityID uniqueItem = kInvalidEntity;
};

/// The sources a need's nearest-of route request names, or a delivery's places, nearest by straight line first; the
/// route's answer picks one. Fixed capacity, the widest round (kWidestRound), so a task never needs the heap for
/// them.
class SourceChoices {
  public:
	static constexpr std::uint8_t kCapacity = 32;

	void clear() { count = 0; }
	void push(const SourceChoice& choice) {
		if (count < kCapacity) {
			items[count++] = choice;
		}
	}
	[[nodiscard]] std::uint8_t		  size() const { return count; }
	[[nodiscard]] bool				  empty() const { return count == 0; }
	[[nodiscard]] const SourceChoice& operator[](std::uint8_t index) const { return items[index]; }
	[[nodiscard]] const SourceChoice* begin() const { return items.data(); }
	[[nodiscard]] const SourceChoice* end() const { return items.data() + count; }

  private:
	std::array<SourceChoice, kCapacity> items{};
	std::uint8_t						count = 0;
};

/// The tier of a task, an option, or a claim holder nothing has ranked: past every ladder position (the ladder holds
/// at most 255 rungs). A task reads it as the idle rung (Task::rankedTier); an option is never compared with it.
inline constexpr uint8_t kUnrankedTier = std::numeric_limits<uint8_t>::max();

/// What takes a colonist's work from him whatever else he could do, a bit of WorkLosses each (AIDecisionSystem::workLosses).
enum class WorkLoss : uint8_t {
	LeftColony		   = 1U << 0U,
	SwitchedOff		   = 1U << 1U, // the player forbade him the row it falls under
	GoalGone		   = 1U << 2U, // a mark taken off, among others
	RootGone		   = 1U << 3U,
	Bumped			   = 1U << 4U,
	NoLongerHeld	   = 1U << 5U, // its order was replaced or dropped, its episode is over, or its clothes step was taken back
	NowhereToStand	   = 1U << 6U,
	PlacementWithdrawn = 1U << 7U,
};
using WorkLosses = uint8_t;

/// Task state machine
enum class TaskState : uint8_t {
	Pending, // Task assigned, not yet started movement
	Moving,	 // Moving toward target position
	Arrived	 // Reached target (ready for Actions System)
};

/// Navigation belief state - what the colonist believes about its route.
/// Drives the info panel vocabulary ("Going to", "Re-routing", "Finding a way", "Can't find a way").
/// SearchingLKP and LookingForWayIn are reserved for deferred search behaviors.
enum class NavState : uint8_t {
	Traveling,      // Route planned and being followed
	Rerouting,      // Walking his route while its replacement is overdue (kFindingWayTicks)
	SearchingLKP,   // (reserved) searching last-known position
	LookingForWayIn, // (reserved) searching for an entrance to a building
	CantFindWayTo,  // Nav knows no way to the target; colonist is stopped
	AwaitingMesh,   // His start or goal is off the mesh in ground on its way; asked again once it may have landed
	AwaitingRoute   // He has no route to walk: one is asked for (routeTicket), or the snap holds him (awaitingSnap)
};

/// Task component - tracks a colonist's current activity: a chain from the behavior library, run by ActionSystem's chain
/// runner, or none (a player's move order, or no task).
struct Task {
	TaskState state = TaskState::Pending;
	NavState  navState = NavState::Traveling;
	// NavigationSystem::awaitedGroundEpoch() when the route was last asked for. A deferred route
	// (navState AwaitingMesh, or awaitingSnap) is asked for again once it moves off this value, so
	// ground landing between the ask and the answer counts, and no sooner than
	// AIDecisionSystem::kReEvalInterval after routeAskedAt, so ground landing every tick is not a
	// request every tick.
	std::uint64_t routeAskedGroundEpoch = 0;
	// AIDecisionSystem's clock when the route was last asked for.
	float routeAskedAt = 0.0F;
	// Where he stood then. No known way from a point no route can start at is no verdict on the target.
	world::WorldPoint routeAskedFrom;
	// The route asked of NavigationSystem::requestRoute and not yet answered; 0 for none. Survives
	// clear(): the AI cancels it (NavigationSystem::cancelRoute) once the task it was asked for ends.
	std::uint64_t routeTicket = 0;
	// Memory::beliefVersion the route was asked under, stamped on the route it answers with.
	std::uint64_t routeBeliefVersion = 0;
	// The goal routeTicket was asked for. An answer for any other goal (the target moved on while it was
	// out) is not applied.
	world::WorldPoint routeGoal;
	// Ticks the route has been out (or the snap has held him). Standing, the panel says "Finding a way"
	// from kFindingWayTicks on, so the usual two-tick wait doesn't flicker; walking his old route, he
	// shows "Re-routing" from then on.
	std::uint16_t routeWaitTicks = 0;
	static constexpr std::uint16_t kFindingWayTicks = ticks::updatesFor(1.0 / 6.0);
	// No known way from where the snap holds him inside a placed obstacle: he asks again once the snap lets
	// go or the ground he waits on may have changed (routeAskedGroundEpoch), and after kSnapWaitDecisions interval
	// decisions still held, his route fails.
	bool awaitingSnap = false;
	// Interval decisions the snap has held him for in a row: a decision while it holds him is put off
	// (he is connected to nothing there) until kSnapWaitDecisions of them. Survives clear(), like the
	// timer; a decision while the snap does not hold him resets it.
	std::uint8_t snapWaitDecisions = 0;
	static constexpr std::uint8_t kSnapWaitDecisions = 4;
	// Tries in a row to look for a need's source that came to nothing: no point drawn would do, or no known way led to the
	// one that did. From kSearchTries on, each gives the search up until searchAgainAt (AIDecisionSystem's elapsed time),
	// and he does what ranks below it; a way found starts the count over. Both survive clear().
	std::uint8_t searchMisses = 0;
	static constexpr std::uint8_t kSearchTries = 4;
	static constexpr float kSearchRestSeconds = 15.0F;
	float searchAgainAt = 0.0F;
	// The target itself when targetPosition is the stand point beside the placed obstacle it lies in (a
	// pile at a source's centre), or beside the built wall it lies in (an opening, or the wall itself);
	// nullopt when targetPosition is the target. Arrival is judged at targetPosition, the work done on this.
	std::optional<world::WorldPoint> obstructedTarget;
	// targetPosition is a stand point in an item's use area (rotatable-placed-items 12): he acts once his route ends
	// there, not on coming within ActionSystem's reach of it, which could leave him outside the area.
	bool standsInUseArea = false;
	// The sources a need's route was asked for at once, or the places a delivery's was, until its answer picks one (the
	// task holds the first meanwhile); empty once routed, and for every task with one target.
	SourceChoices sourceChoices;

	/// Target position to move to
	world::WorldPoint targetPosition;

	/// A delivery leg the AI has kept or chosen: the colonist has chosen to carry its goods in, so no
	/// further leg of a gathering turns it back (task-claims.md, Batching). A leg a landed cut or pickup
	/// just became is not chosen until the decision that follows keeps it. Set by chooseDelivery().
	bool deliveryChosen = false;

	/// The storage container the goods it carries for its root were taken out of for the one they go to: the delivery was
	/// chosen at the take. Any other storage container, this one too, would only have them pulled again. None for other goods.
	EntityID pulledFrom = kInvalidEntity;

	/// The storage container the goods it carries for its root were pulled for, or cut or picked up to fill the minimum of
	/// (GoodsBound::boundFor). Put into another while that one is short, they would have him cut for it again and again.
	EntityID boundFor = kInvalidEntity;

	/// The chain's progress: its chain and step, its targets, and what its takes lifted; the task is active while its chain
	/// is. Reset by clear().
	ChainProgress chain;

	/// The chain has an `asleep` action still to do, or one runs: true from the choice to sleep until they wake, the walk to a
	/// bed and the laying by of gear included, so the suspended records hold nothing for their goods (ClaimIndex).
	bool boundForSleep = false;

	/// Who took this task's target by bumping it (task-claims.md, Bumping): its claims on the target are gone, and his
	/// next decision ends the task through the switch path as any interruption does. kInvalidEntity when none.
	EntityID bumpedBy = kInvalidEntity;

	/// Time since last decision re-evaluation (seconds)
	float timeSinceEvaluation = 0.0F;

	/// Seconds of play since he last decided: ten a second at 10x. While he acts or strolls he looks for better work
	/// by it (AIDecisionSystem::kLookPlaySeconds). Survives clear(), like the timer.
	float playSinceDecision = 0.0F;

	/// What the last requestDecision was for.
	DecisionCause decisionAskedFor = DecisionCause::Timer;

	/// A bit per slot of the colonist's need list, set for each need acted on that was critical when the colonist
	/// last decided. A need crossing into critical decides at once; one that stays critical waits for the re-decide
	/// interval. Survives clear(), like the timer.
	NeedMask criticalNeedsAtDecision = 0;
	/// The same for needs urgent, critical ones included, when the colonist last decided.
	NeedMask urgentNeedsAtDecision = 0;

	/// What had come to take this task from him when he last decided, less what has passed since. The decision may have
	/// refused to stop him for it, so each loss asks for one decision, not one every update.
	WorkLosses lossesAtDecision = 0;

	/// workPrioritiesRevision when what the player forbids him was last compared with what he decided by. Survives clear().
	std::uint64_t workTableSeen = 0;

	/// A failed route (NavState::CantFindWayTo) has had its prompt decision, and no route has been found
	/// since: a further failure, the next pick's included, waits for the re-decide interval. Survives
	/// clear(), like the timer.
	bool routeFailureDecided = false;

	/// The task ended on a start that started nothing: the next decision waits for the re-decide interval instead of
	/// coming at once, so a refusal never repeats every frame. Survives clear(), like the timer; the decision resets it.
	bool decideAtInterval = false;

	/// Arbitration tier of this task when selected: its rung's position in the ladder (lower = higher
	/// priority), kUnrankedTier until the decision ranks it. Paired with `priority` (the within-tier score)
	/// to form the (tier, score) key. The action-interruption gate is tier-only: a strictly higher-tier
	/// challenger interrupts, a same-tier (or lower) challenger does not. The anti-thrash margin is NOT
	/// re-applied here; it already lives in the score at selection (the in-progress option carries the
	/// hysteresis bonus), so re-checking it at the gate would double-count.
	uint8_t priorityTier = kUnrankedTier;

	/// The tier the task ranks at: a task the decision has not ranked ranks on the idle rung.
	[[nodiscard]] uint8_t rankedTier(uint8_t idleRung) const { return priorityTier == kUnrankedTier ? idleRung : priorityTier; }

	/// Within-tier score when this task was selected (used for the same-tier switch threshold).
	float priority = 0.0F;

	/// Debug reason for task selection (e.g., "Hunger at 45%")
	std::string reason;

	/// Claim owner identity, assigned at acceptance and never reused; 0 while no task is held.
	uint64_t instanceId = 0;
	/// Acceptance order, for deterministic tie-breaks between claims.
	uint64_t claimSeq = 0;
	ClaimList claims;
	/// The goods he holds of work put down: one record an item at most, in the order added. Survives clear(): the switch
	/// path clears the task after handleChainInterruption adds the record of it.
	std::vector<SuspendedWork> load;
	/// The cargo whose claims ended with nothing delivering it, one entry an item: what clear() found on the
	/// task's claims, abandonRecord() on a record's, and the chain runner on an ended chain's. Survives
	/// clear(). The AI settles it at the start of its next update: a tool is set down, so it never passes for
	/// the colonist's equipment, and food stays his as provisions. A material stays noted until a carry-in takes
	/// it on or a decision finds nothing that takes it (task-claims.md, Cargo whose delivery ends).
	std::vector<AbandonedCargo> abandoned;
	/// The one thing he hauled by its id when the haul ended with it still on him, his own as well as another's. Survives
	/// clear(). He sets it down before he does anything else (AIDecisionSystem::setDownWhatIsNotHisToKeep).
	EntityID abandonedThing = kInvalidEntity;
	/// Whose it was as he hauled it (ChainGoal::owner): given to him since, it is his to keep.
	EntityID abandonedThingOwner = kInvalidEntity;
	/// The tools he lifted as goods for his work, which tells one from his equipment of the same kind when it is given away.
	/// Survives clear(); the next lift drops from it one he no longer holds, or has kept to work with.
	std::vector<EntityID> liftedTools;

	/// Check if a task is currently assigned: a chain runs
	[[nodiscard]] bool isActive() const { return chain.active(); }

	/// What the task works on: the target, wherever he stands to reach it.
	[[nodiscard]] world::WorldPoint workTarget() const { return obstructedTarget.value_or(targetPosition); }

	/// The remembered thing or storage container a need chain is heading for, its step target with its kind and item. Every
	/// need's query asks it first, so two needs met at one place keep the place he walks to.
	[[nodiscard]] const ChainTarget* needSourceHeadingFor() const {
			const bool keyed = placeKeyOf(chain.stepTarget.identity) != nullptr;
		return chain.active() && chain.needs != 0 && keyed ? &chain.stepTarget : nullptr;
	}

	/// The record of the item in his load; nullptr for none.
	[[nodiscard]] const SuspendedWork* recordOf(uint32_t itemDefNameId) const {
		const auto found = std::ranges::find(load, itemDefNameId, &SuspendedWork::itemDefNameId);
		return found != load.end() ? &*found : nullptr;
	}

	/// The work of that instance is a record in his load.
	[[nodiscard]] bool hasRecordOfInstance(uint64_t instance) const {
		return std::ranges::find(load, instance, &SuspendedWork::instanceId) != load.end();
	}

	/// The record counts for its goods: not while he sleeps or searches, when another may bring them.
	[[nodiscard]] bool holdsGoodsOf(const SuspendedWork& record) const { return !boundForSleep && !record.letGo; }

	/// The item's record goes with nothing left to settle: the goods are gone.
	void discardRecord(uint32_t itemDefNameId) {
		std::erase_if(load, [itemDefNameId](const SuspendedWork& record) { return record.itemDefNameId == itemDefNameId; });
	}

	/// The delivery of the item's record has ended with its goods still held: the record goes and its cargo is abandoned.
	void abandonRecord(uint32_t itemDefNameId) {
		if (const SuspendedWork* record = recordOf(itemDefNameId)) {
			abandon(itemDefNameId, record->cargo(), record->bound());
			discardRecord(itemDefNameId);
		}
	}

	/// He walks his whole load in: the running chain's goods, and then those of each record.
	void chooseDelivery() {
		deliveryChosen = true;
		for (SuspendedWork& record : load) {
			record.deliveryChosen = true;
		}
	}

	/// Where the goods of the running chain are bound.
	[[nodiscard]] GoodsBound chainBound(uint32_t itemDefNameId) const {
		if (chain.goal.item != itemDefNameId) {
			return {};
		}
		return {.stocks = chain.goal.stocks, .pulledFrom = pulledFrom, .boundFor = boundFor};
	}

	/// Note `quantity` of the item as abandoned, beside what is already noted.
	void abandon(uint32_t itemDefNameId, uint32_t quantity, const GoodsBound& bound = {}) {
		if (itemDefNameId == 0 || quantity == 0) {
			return;
		}
		for (AbandonedCargo& cargo : abandoned) {
			if (cargo.itemDefNameId == itemDefNameId) {
				cargo.quantity += quantity;
				cargo.bound.stocks = cargo.bound.stocks || bound.stocks;
				if (bound.pulledFrom != kInvalidEntity) {
					cargo.bound.pulledFrom = bound.pulledFrom;
				}
				if (bound.boundFor != kInvalidEntity) {
					cargo.bound.boundFor = bound.boundFor;
				}
				return;
			}
		}
		abandoned.push_back({.itemDefNameId = itemDefNameId, .quantity = quantity, .bound = bound});
	}

	/// Note the cargo the task's own claims carry as abandoned: every way a task ends without delivering calls this
	/// while the claims are still there (clear(), and the chain runner before it drops a chain's claims). The record
	/// of this same work, kept across a need, holds the cargo on, so then nothing is noted. A chain's claims on its
	/// goods are sized from its plan until a take rewrites them, so of those only what it holds is cargo: what it
	/// was handed, what its takes lifted, and for a carry-in chain the amount it planned, which it carried from
	/// its start. A load being carried off is cargo by no claim: all of it is, and one thing taken by its id is noted as itself.
	void abandonCargo() {
		if (chain.carriesOff && chain.takenUniqueItem != kInvalidEntity) {
			abandonedThing = chain.takenUniqueItem;
			abandonedThingOwner = chain.goal.owner;
			return;
		}
		if (hasRecordOfInstance(instanceId)) {
			return;
		}
		for (const Claim& claim : claims) {
			if (claim.kind() != ClaimKind::InFlight) {
				continue;
			}
			const uint32_t item = claim.itemDefNameId();
			const uint32_t planned = chain.goal.carried ? chain.goal.quantity : 0U;
			const uint32_t held = (chain.goal.item == item ? chain.goal.cargo + planned : 0U) + (chain.takenItem == item ? chain.takenQuantity : 0U);
			abandon(item, std::min(cargoOnClaims(claims, claim.target().goalId(), item), held), chainBound(item));
		}
		if (chain.carriesOff) {
			abandon(chain.takenItem, chain.takenQuantity);
		}
	}

	/// Reset task to default state (caller responsible for resetting timeSinceEvaluation)
	void clear() {
		abandonCargo();
		state = TaskState::Pending;
		navState = NavState::Traveling;
		routeAskedGroundEpoch = 0;
		routeAskedAt = 0.0F;
		routeAskedFrom = {};
		sourceChoices.clear();
		routeBeliefVersion = 0;
		routeGoal = {};
		routeWaitTicks = 0;
		awaitingSnap = false;
		obstructedTarget.reset();
		standsInUseArea = false;
		targetPosition = {};
		deliveryChosen = false;
		pulledFrom = kInvalidEntity;
		boundFor = kInvalidEntity;
		chain = ChainProgress{};
		boundForSleep = false;
		bumpedBy = kInvalidEntity;
		lossesAtDecision = 0;
		priorityTier = kUnrankedTier;
		priority = 0.0F;
		// Note: timeSinceEvaluation NOT reset here - caller handles timer logic
		reason.clear();
		instanceId = 0;
		claimSeq = 0;
		claims.clear();
	}
};

} // namespace ecs
