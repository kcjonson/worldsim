#pragma once

// AI Decision System for Colonist Autonomous Behavior
// Evaluates options and selects a task via a lexicographic (tier, score) key (tier compared
// first, inviolable; score orders within a tier only). An option's tier is the position of its rung
// in the arbitration ladder (assets::PriorityConfig), highest first. The rungs it ranks on:
// - critical_need: a need below its critical threshold
// - player_order: the order the player gave the colonist
// - committed_work: a queued craft or build and its provisioning chain - STICKY
// - ordinary_need: a need below its seek threshold, as the colonist's work table moves it (rowSeekLevel)
// - opportunistic_work: loose hauls, stocking, undirected harvest
// - idle: gather food, wander
// See /docs/technical/colonist-task-arbitration.md for the (tier, score) design.
// See /docs/design/game-systems/colonists/ai-behavior.md for the design intent.
// See /docs/design/game-systems/colonists/decision-trace.md for task queue display.

#include "../ClaimIndex.h"
#include "../DecisionCounts.h"
#include "../DropResourceCallback.h"
#include "../EntityID.h"
#include "../GoalTaskRegistry.h"
#include "../ISystem.h"
#include "../NeedLevels.h"
#include "../SetDownSpotCallback.h"
#include "../TargetIdentity.h"
#include "../UniqueItems.h"
#include "../WorkServices.h"
#include "../components/ChosenClothes.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/MemoryQueries.h"
#include "../components/Needs.h"
#include "../components/SourceReachMemo.h"
#include "../components/Task.h"
#include "../components/WorkPriorities.h"
#include "DeliveryStands.h"
#include "GoalSystemHelpers.h"
#include "StandPoints.h"
#include "ToolSearch.h"
#include "WayLook.h"

#include <assets/Entries.h>
#include <assets/MoodConfig.h>
#include <assets/PriorityConfig.h>
#include <construction/ConstructionWorld.h>
#include <nav/MeshComponents.h>
#include <queries/QueryEvaluator.h>
#include <ticks/Tick.h>

#include <array>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace assets {
class AssetRegistry;
class PriorityConfig;
class RecipeRegistry;
}

namespace conditions {
class ConditionVocabulary;
}

namespace outfits {
class ColonyOutfits;
struct Candidate;
struct ClothesChoice;
struct Moment;
struct OutfitWeights;
}

namespace world {
namespace globe {
class GroundKeeper;
}
}

namespace ecs {

struct EvaluatedOption;
class CutWork;
class LoosePileIndex;
class NavigationSystem;
class ActionSystem;

/// The colonist whose task this is decides at the AI's next update: shouldReEvaluate's interval check
/// passes. The one way another system asks for a decision now. `cause` is only counted (DecisionCounts).
inline void requestDecision(Task& task, DecisionCause cause = DecisionCause::Timer) {
	task.decisionAskedFor = cause;
}

/// A route found from where he asked, starting where he stands now (`at`): he may have walked on while it
/// was out. He joins it at the projection of where he stands onto its nearest leg, among the legs that
/// start no further along it than he stands from where he asked (plus a margin), and walks on along that
/// leg: never straight to a later waypoint, which could cut the corner the route bends round.
[[nodiscard]] std::vector<world::WorldPoint> joinRoute(std::vector<world::WorldPoint> waypoints, world::WorldPoint at);

/// What a storage container offers each item before inbound claims are taken out: the headroom in that
/// item's partial stacks, its stack size, and the storage container's free slots. None of it depends on who asks, so
/// each (container, item) is read from the world once per update; every colonist then takes its own claim
/// exclusion out of the claim index on top. Storage container contents change outside an AI update, except when a
/// colonist inside one puts goods away in a storage container within reach (storeOrDrop); the AI then refreshes that
/// storage container. It also holds each (container, item)'s configured StoragePriority, which only the player changes,
/// read the first time an option asks for it. An open table stamped with the update, so a warm cache
/// allocates nothing.
class StorageContainerRoomCache {
  public:
	/// A new update: every slot of the last one reads as empty and none counts toward the load, so the
	/// table stays sized to one update's reads.
	void invalidate() {
		++pass;
		used = 0;
	}

	struct Room {
		InboundStackRoom stack;
		uint32_t		 freeSlots = 0;
	};
	/// The storage container's room for `item`, or nullopt when the storage container has no Inventory.
	[[nodiscard]] std::optional<Room> get(World& world, const assets::AssetRegistry& registry, EntityID container, uint32_t item);

	/// Units of `item` the storage container can still take, net of every inbound claim `self` does not exclude: the room in
	/// its own stacks (existing ones, and the stacks its inbound already opens) plus the free slots no inbound item has
	/// been promised and none of `slotsKept`, in stacks of the item. Three hauls of three items can't all count on one last
	/// slot. 0 with no Inventory.
	[[nodiscard]] uint32_t roomNetOfInbound(
		World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, ClaimExclusion self, EntityID container, uint32_t item,
		uint32_t slotsKept = 0
	);

	/// Slots of the storage container `rootGoalId` stocks that the goods of items other than `item` which `his`, the task of
	/// the colonist `self` leaves out, carries there will take, beside what others are bringing.
	[[nodiscard]] uint32_t slotsForOtherCargo(
		World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, ClaimExclusion self, EntityID container, uint64_t rootGoalId,
		uint32_t item, const Task& his
	);

	/// The storage container's StoragePriority for `item` (StorageConfiguration::getPriorityFor), or nullopt when the storage container
	/// has no StorageConfiguration or the item no definition.
	[[nodiscard]] std::optional<StoragePriority> priority(World& world, const assets::AssetRegistry& registry, EntityID container, uint32_t item);

	/// Read again, from the world, every item of this update's entries for `container`.
	void refresh(World& world, const assets::AssetRegistry& registry, EntityID container);

#ifdef DEVELOPMENT_BUILD
	/// (container, item) pairs read from the world since construction; tests read it to show each is read once
	/// per update, and an item no source offers not at all.
	uint64_t readOut = 0;
	/// (container, item) priorities read from the world since construction.
	uint64_t priorityReadOut = 0;
	[[nodiscard]] size_t capacity() const { return slots.size(); }
#endif

  private:
	struct Slot {
		uint64_t pass = 0;
		EntityID container = kInvalidEntity;
		uint32_t item = 0;
		bool	 roomRead = false;
		bool	 hasStore = false;
		Room	 room;
		bool						   priorityRead = false;
		std::optional<StoragePriority> priority;
	};
	/// This update's slot for (container, item), added unread when it has none.
	Slot& slotFor(EntityID container, uint32_t item);
	void  read(World& world, const assets::AssetRegistry& registry, Slot& slot);
	uint64_t		  pass = 1;
	uint32_t		  used = 0;
	std::vector<Slot> slots;
};

/// A colonist's level in one skill and the bonus it gives a work option's score (priority-config.md).
struct SkillBonus {
	float	level = 0.0F;
	int16_t bonus = 0;

	/// The level `skills` holds in `skillName` and its bonus; none with no skills.
	[[nodiscard]] static SkillBonus of(const struct Skills* skills, const std::string& skillName);
};

/// The walk in of goods a colonist holds for storage: the storage container his trip is for, and the straight way there.
struct LoadWalk {
	world::WorldPoint to;
	float			  meters = 0.0F;

	/// What a trip of `tripMeters`, ending at `container`, adds to it: he goes on from there with the goods he holds.
	[[nodiscard]] float addedBy(float tripMeters, world::WorldPoint container) const;
};

/// What a chain option names beyond its trace row (EvaluatedOption::chainOffer), held for the decision that offers it:
/// the entry it came from, its targets and goal, and what its selection starts. See
/// /docs/technical/queries-and-chains.md (Chains, The runner).
struct ChainOffer {
	assets::EntryHandle<assets::ChainEntry> chain;
	ChainEntryKind							kind = ChainEntryKind::None;
	assets::EntryHandle<assets::WorkEntry>	   work;
	assets::EntryHandle<assets::OrderEntry>	   order;
	assets::EntryHandle<assets::BehaviorEntry> lowMood;
	/// The work entry takes its source from what the creature carries toward the root (the carry-in).
	bool carriesIn = false;
	/// Work whose entry says `goesFirst` (EvaluatedOption::leadRank).
	bool goesFirst = false;
	/// Its destination is the spot a player gave a packaged thing: the running chain is this option only while it
	/// walks to that very spot, so a spot moved by any distance is another trip.
	bool exactDestination = false;
	/// The place of the structure its chain's `<work>` acts on, which its distance is measured to wherever the
	/// creature stands to work it; none for an option that works no structure.
	std::optional<world::WorldPoint> workedAt;
	/// The needs it serves, or searches for a source of, a bit per slot of the colonist's need list.
	NeedMask needs = 0;
	/// The first step's target the decision resolved, and a work option's source and destination.
	ChainTarget target;
	ChainTarget source;
	ChainTarget destination;
	ChainGoal	goal;
	/// What a fetch or a cut would bring with hands enough: goal.quantity before what he can lift now bounds it
	/// (sizeWorkOption). None for an option not sized so.
	std::optional<uint32_t> quantityBeforeLift;
	/// The first target the chain walks to (or acts at), once resolved: what a start that fails is refused on.
	ChainTarget first;
	/// An idle row's option, whose target is resolved only when the selection reaches it in rank order, so a decision
	/// that picks anything above it draws nothing from the generator.
	bool deferred = false;
	/// An idle row's chain whose first `go` draws its place around the creature (a wander): not offered without a mesh,
	/// scored 0, and no option at all when no drawn point survives.
	bool drawsPlace = false;
	/// An idle row's texts for its option's statuses; none for every other option.
	const assets::IdleRow* idleRow = nullptr;
	/// The step after its first `go` takes a meal, which its first target's claim quantity is sized to.
	bool meal = false;
	/// What the steps its resolution reached do: the step after its first `go` takes (sized to eat, as a meal or to full,
	/// or not), or consumes what the creature carries. All false for an offer not resolved.
	bool takes = false;
	bool takesMealAmount = false;
	bool eatsCarried = false;
	/// The creature runs this option's chain past its first `go` and the acting `do` after it: the running leg's target
	/// is not the option's first target, so neither keeps nor moves it.
	bool onLaterLeg = false;
	/// A need option's nearest-of round, its target first; empty when it names one target.
	SourceChoices choices;
	/// A work entry whose take draws from its source (a cut, a pickup, a withdraw) found no source its query knows of (it
	/// remembers none, or every one is excluded or needs a tool he neither holds nor could get): no option and no row, since a goal he
	/// knows nothing to fetch or cut for is no work of his and would fill every colonist's trace with a row for each goal.
	bool knowsNoSource = false;
	/// The source its query passed over because another's claim takes it, ranking ahead of the source it picked, and its
	/// holder: shown beside the option as its own Reserved row.
	std::optional<queries::QueryCandidate> heldAhead;
	EntityID							   heldAheadBy = kInvalidEntity;
	/// The leg of a gathering its entry's chain makes (an entry with `gathers`): a take that cuts its source, a take from
	/// a pile, or from a storage container toward anything but another one, or the carry-in of what the creature carries.
	/// None for every other option.
	std::optional<GatheringLeg> gatheringLeg;
	/// Work that cuts or fetches goods for a goal: what he brings to each source, which its source query costs their trips
	/// by; and the trip for the source it picked, which rankGatheringLegs compares with the root's other sources.
	std::optional<queries::SupplyReading> supply;
	std::optional<queries::SupplyTrip>	  trip;
	/// The ground its source must lie on, for goods that only stock a storage container; none for anywhere in reach.
	std::optional<queries::GroundNear> sourcesNear;
	/// The pile he is on his way to for this very haul, which he may take wherever it lies.
	std::optional<PlaceKey> pileSetOutFor;
	/// Its place in the decision's work awaiting room (AIDecisionSystem::awaitingRoomOf); none for any other.
	std::optional<std::size_t> awaitingRoomAt;
	/// Sowing for which he knows no seed he can get, and which what the field is owed begins without any.
	bool isOnCredit = false;
	/// What a pile or a storage container its source query picked has left for him (QueryCandidate::left).
	uint32_t sourceLeft = 0;
	/// While he gathers for the root, this kind of goods or others of his load: the units another trip would be for, were he to
	/// walk his load in first.
	std::optional<uint32_t> returnWanted;
	/// A pile leg toward a root he gathers for: his carry room, which a pile must have room for all it gives him toward
	/// the root to be a leg of this trip; a pile with less is passed over for the next that fits. None while he has none of
	/// these goods for the root, or has no room at all (a NoRoom row).
	std::optional<uint32_t> topUpCarry;
	/// Its query knows piles, and none of them fits topUpCarry: no option.
	bool noPileFits = false;
	/// What a gathering's cut must fit, each unbounded when nothing bounds it: his carry room for the yield while he
	/// gathers it for the root, which must take the smaller of the planned amount and the source's most per cut; and a
	/// storage root's room beside the goods he carries toward it, which must take the smaller of what the storage
	/// container's rules still ask (`asks`) and the most per cut. A source definition that fits neither is no source.
	struct CutRoom {
		uint32_t carry = std::numeric_limits<uint32_t>::max();
		uint32_t container = std::numeric_limits<uint32_t>::max();
		uint32_t asks = std::numeric_limits<uint32_t>::max();
	};
	CutRoom cutRoom;
	/// Its source query passed a remembered definition over for want of room (cutRoom): of his carry, which is asked
	/// first, or of the storage container.
	bool carryGated = false;
	bool containerGated = false;
	/// Work filling a storage container up to its minimum: what it is still short of beyond his own goods.
	uint32_t shortage = 0;
	/// Work stocking a storage container (goal.stocks) is scored by the storage container's priority for the item; by how much
	/// of the minimum it fills (goal.refills) is missing, what others bring counted as there; by whether the pile it lifts was
	/// cut for that minimum (ResourceStack::boundFor); and by the game hours the pile has lain.
	float  missingShare = 0.0F;
	bool   liftsBoundGoods = false;
	double waitedHours = 0.0;
	/// Work as far as its whole trip, to its source and on to its destination, so with goods in hand for storage only what it
	/// adds to his walk in counts (LoadWalk).
	bool wholeTrip = false;
	/// What the mark it works adds to its score (markBonusOf).
	int16_t markBonus = 0;
	/// The work already done on the marked thing it cuts, as the metres he would walk in that time: it is that much nearer.
	float metersSaved = 0.0F;
	/// A cut whose goods he leaves where he cuts them: its work never brings them in, or he is forbidden to (WorkChains::leaving).
	bool leavesGoods = false;
	/// Its query knows a source, and a start on each it ranked failed a short while ago (chainRefused): no option now, but
	/// none to look for either.
	bool refused = false;

	/// An idle row's chain that goes looking for a source of the needs it names, rather than meeting them.
	[[nodiscard]] bool searches() const { return idleRow != nullptr && needs != 0; }
};

/// A need's chain, a player's order, an episode, or a change of clothes keeps the colonist's suspended work record, so he
/// goes back to that work after it; any other chain discards it.
[[nodiscard]] inline bool keepsSuspendedWork(const ChainOffer& offer) {
	return offer.needs != 0 || offer.kind == ChainEntryKind::Order || offer.kind == ChainEntryKind::LowMood || offer.kind == ChainEntryKind::Change;
}

/// The running chain is the offered option by the identity rule (queries-and-chains.md, The runner): the entry, the goal,
/// the item, the source and the destination, with a target that has no entity the same within 0.5 m, and for an order its
/// target too; the step is not compared. A need's chain walking to a remembered thing or storage container is not the
/// option once its query picks another, nor is a gathering's cut whose yield has landed another cut of the same plant.
/// A chain past its take of the goal's item is also the carry-in of its goods to the same root and destination.
[[nodiscard]] bool chainMatches(const ChainOffer& offer, const Task& task);

/// The needs `task` is meeting, a bit per slot: none while it looks for a source, or once its way is lost.
[[nodiscard]] NeedMask needsSeenTo(const Task& task);

/// The chain's first step is a `go` whose query draws every candidate around the creature (QueryEntry::drawsOnlyAround).
[[nodiscard]] bool firstGoDrawsAPlace(const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> chain);

/// The goal a query of work for `goal` and `item` reads: its id, destination, a storage container destination's rank for the
/// item, above every level while the work `refills` it (ecs::destinationRank), its builder spots, and its foundation's outline in
/// `topology` (none when that is null or holds no
/// foundation for it).
[[nodiscard]] queries::QueryGoal queryGoalOf(
	World& world, const assets::AssetRegistry& registry, const construction::ConstructionWorld* topology, const GoalTask& goal, uint32_t item,
	bool refills
);

/// The storage containers the colony knows, each with one item it holds, as a query's `<from container>` rows read them, into
/// `containers`; the number returned moves whenever what they list does.
uint64_t listStorageContainers(
	World& world, const assets::AssetRegistry& registry, ColonyStorageKnowledge& knowledge, std::vector<queries::KnownStorageContainer>& containers
);

/// What is in the packs `colonist` laid by to sleep, where they lie, as listStorageContainers lists a storage container:
/// theirs alone to take from, with no storage goal, no minimum, and no knowing of it but their own. Costs a look for the
/// pack while there is one.
uint64_t listOwnPack(
	const World& world, const assets::AssetRegistry& registry, EntityID colonist, std::vector<queries::KnownStorageContainer>& rows
);

/// The one-hand tools the player gave `colonist`, or anybody for kInvalidEntity, while a fellow colonist has them, each where its
/// owner takes it (holderToTakeFrom), as listStorageContainers lists what a storage container holds.
uint64_t listGivenTools(
	const World& world, const assets::AssetRegistry& registry, EntityID colonist, std::vector<queries::KnownStorageContainer>& rows
);

/// The chance per game hour of an episode at `mood`, the curve slid up the mood axis by `shift`: 0 at the roll's line
/// (plus the shift) and above, ((below - mood + shift) / span)^exponent x maxChance under it, at most maxChance (mood.md,
/// When a colonist rolls).
[[nodiscard]] double episodeChance(const assets::EpisodeRoll& roll, float mood, float shift);

/// How far `entity`'s personality slides the roll's curve up the mood axis: the shift rows summed, held within the
/// tuning's most either way. A colonist without attributes or traits takes no row of them.
[[nodiscard]] float episodeShift(const World& world, EntityID entity, const assets::EpisodeShift& shift);

/// `entity`'s baseline affinity for a low-mood behavior: the tuning's start with each of the behavior's `shifts` his
/// attributes and traits give, held at the tuning's baselineMost (mood.md, Affinity). Worked out at each read, so it lasts exactly as long as the attribute
/// or trait does; a colonist without attributes or traits takes no shift of them.
[[nodiscard]] float affinityBaseline(const World& world, EntityID entity, std::span<const assets::AffinityShift> shifts, const assets::EpisodeAffinity& tuning);

/// `entity`'s affinity for a low-mood behavior: his baseline with what his episodes taught him (`learned`), from 0 to the
/// tuning's most.
[[nodiscard]] float
affinityOf(const World& world, EntityID entity, std::span<const assets::AffinityShift> shifts, float learned, const assets::EpisodeAffinity& tuning);

namespace test {
class AIDecisionSystemTest;
class CutAndLeaveTest;
class HaulingOnRealGroundTest;
struct MarkPruning;
struct NoRoomPruning;
}

/// The work-distance limit: work is offered toward a goal only when its destination, a marked thing's place, or a marked
/// creature is within this of the colonist; the goal of the work chain he runs, and its root, are offered wherever they
/// are. A source of goods for a goal is one only within it too. No colonist treks across the map for work, and the goals
/// of places held far off cost his decision nothing.
inline constexpr float kWorkDistanceLimitMeters = 2000.0F;

	/// A refused chain's first target (AIDecisionSystem::chainRefusals): its identity, with a storage container's item, so a
	/// refusal of one item leaves the container's others; any place but a builder spot by its own place key.
	struct RefusedTarget {
		TargetIdentity identity;
		uint32_t	   item = 0;

		bool operator==(const RefusedTarget&) const = default;
	};

class AIDecisionSystem : public ISystem {
	// Tests drive the private chain-interruption handler directly to assert the real
	// belt -> backpack -> drop ordering, not a stand-in for it.
	friend class test::AIDecisionSystemTest;
	friend class test::CutAndLeaveTest;
	friend class test::HaulingOnRealGroundTest;
	// A test offers every mark as a decision offers one, to check offerMarkedWork against it.
	friend struct test::MarkPruning;
	// Another asks for the source of all work he has no room for, to check what unaskedMostFirst leaves out.
	friend struct test::NoRoomPruning;

public:
	/// `registry` and `recipeRegistry` must outlive the system.
	AIDecisionSystem(const assets::AssetRegistry& registry, const assets::RecipeRegistry& recipeRegistry);

	void update(float deltaTime) override;

	/// The ground a query's water facts read; none knows no water
	void setGround(const world::globe::GroundKeeper* chunkGround) { ground = chunkGround; }

	/// Set the NavigationSystem used to resolve a navmesh path when a task picks a destination.
	/// The running game always wires this; null is only for headless tests, where movement is a
	/// direct MovementTarget follow (no mesh exists to path over).
	void setNavigationSystem(NavigationSystem* navSystem) {
		m_navSystem = navSystem;
		lookUnderWay.reset();
	}

	/// Set the topology a foundation's outline is read from, to judge a lone builder spot's stand point
	/// (construction::standServesBuilderSpot). Null leaves a lone spot's stand point unjudged.
	void setConstructionWorld(const construction::ConstructionWorld* topology) { m_constructionWorld = topology; }

	/// Set callback for dropping loose units on the ground when a chain is interrupted.
	void setDropResourceCallback(DropResourceCallback callback) { onDropResource = std::move(callback); }

	/// Where packaged furniture a colonist sets down at his feet lands. Unwired (unit contexts with no world
	/// behind them), at his feet.
	void setSetDownSpotCallback(SetDownSpotCallback callback) { onSetDownSpot = std::move(callback); }

	/// When a harvestable the colonist remembers is ready to give its yield again while it regrows from
	/// an earlier cut, on the simulation clock; nullopt when it is ready now. Colonists read the live
	/// state of sources they already know, as they read claims; this never reveals a source. Asked
	/// lazily, only of the candidate that would otherwise win, so a regrowing bush is passed over for the
	/// next option and taken again once it is ready. `now` is TimeSystem::simulationSeconds for this
	/// update. Unwired (unit contexts with no world behind them), every source is ready.
	using SourceRegrowthCallback = std::function<std::optional<double>(uint32_t defNameId, world::WorldPoint position, double now)>;
	void setSourceRegrowthCallback(SourceRegrowthCallback callback) { onSourceRegrowth = std::move(callback); }

	/// Told of a colonist an episode took from the player's direct control, once control has been released, so whatever
	/// drives him learns it from the sim. Unwired, nobody is told.
	using ControlTakenCallback = std::function<void(EntityID colonist)>;
	void setControlTakenCallback(ControlTakenCallback callback) { onControlTaken = std::move(callback); }

	/// Every decision made since resetDecisionCounts.
	[[nodiscard]] const DecisionCounts& decisionCounts() const { return counts; }
	void								resetDecisionCounts() { counts = {}; }

	/// Visits each job held for a colonist dressing for it, for a checksum of the simulation: (EntityID colonist, const Task& claims).
	template <typename Visit>
	void visitHeldJobs(Visit&& visit) const {
		for (const HeldJob& job : heldJobs) {
			visit(job.colonist, job.claims);
		}
	}

	/// Visits what came of each look for a cutter's own way to a pile, in no order, for a checksum of the simulation:
	/// (EntityID cutter, uint32_t item, const PlaceKey& pile, bool hadWay, uint64_t count).
	template <typename Visit>
	void visitOwnWaysAsked(Visit&& visit) const {
		for (const auto& [whose, piles] : ownWaysAsked) {
			for (const auto& [pile, asked] : piles) {
				visit(whose.first, whose.second, pile, asked.hadWay, asked.count);
			}
		}
	}

	/// What somebody was refused a way to is looked for a few steps an update, so that no update pays for a whole walk. The ends
	/// of the strips of each field he had put off when the look began are looked for, or, for the fields looked over before from
	/// one place, whether he still stands on that ground: through a locked door held open, or set down by the player, he comes to other
	/// ground with neither his belief nor the mesh moving.
	struct FieldLook {
		EntityID			  colonist = kInvalidEntity;
		std::uint64_t		  beliefVersion = 0;
		world::WorldPoint	  from;
		bool				  isForStand = false;
		std::vector<EntityID> fields; // the one being looked over first
		bool				  isFieldBegun = false;
		std::uint64_t		  updates = 0;			// of the last kMostUpdatesAField, those spent on the first field
		bool				  isBegunAgain = false; // within those
		WayLook				  ways;
	};
	/// How many steps of the walk (WayLook) an update takes for the whole colony.
	static constexpr std::size_t kLookStepsAnUpdate = 2000;
	void						 setLookStepsAnUpdate(std::size_t steps) { lookStepsAnUpdate = steps; }
	/// A field not done with in as many is given up until a verdict would be asked about again if its look had to begin again
	/// within them, since it might for good. One that is only long goes on to its end.
	static constexpr std::uint64_t kMostUpdatesAField = 300;

	/// The one under way, for a checksum of the simulation.
	[[nodiscard]] const std::optional<FieldLook>& fieldLook() const { return lookUnderWay; }

	/// Why an order or direct control was not given.
	enum class OrderRefusal : uint8_t {
		None,
		/// Only a colony member is the player's to order.
		NotAMember,
		/// Direct control wins over an order: the player drives him.
		UnderDirectControl,
		/// The order is none of the wired library's.
		NoSuchOrder,
		/// The target is not what the order is given on: a place for an order on the ground, a remembered thing with the
		/// capability for an order on one.
		WrongTarget,
		/// He is in an episode, which the player cannot direct or take over until it ends (mood.md, The episode cycle).
		InEpisode,
	};

	/// Enter direct player control: suspend this colonist's autonomous task selection. While the
	/// PlayerControlled tag is present, update() skips task (re)selection, so the colonist stands
	/// and waits until the player issues a move order. Abandons the current task and its suspended
	/// records, whose claims go with them, so the work returns to the pool at once; any carried items
	/// ride along uncommitted. Vision is a separate system and keeps running. Refused (InEpisode, nothing changed) while
	/// he is in an episode.
	OrderRefusal enterControl(EntityID entity);

	/// Leave direct player control: remove the tag and clear the player-issued task so the next
	/// update() re-selects autonomously from a clean slate.
	void releaseControl(EntityID entity);

	/// Issue a player walk order to a (controlled) colonist. An unwalkable goal (water, inside a
	/// wall, off the sim area) snaps to the nearest pathable point. Sets a Moving task and resolves
	/// a navmesh route through the normal pipeline (so vision-driven repath and the arrival hand-off
	/// work for free). Returns the goal actually routed to (post-snap), or nullopt if nothing
	/// reachable is near the click (no order issued).
	[[nodiscard]] std::optional<world::WorldPoint> issuePlayerMoveOrder(EntityID entity, world::WorldPoint worldGoal);

	/// Give `colonist` the player's order `order` on `target`, replacing any order he holds; he decides at his next update.
	/// The order is offered on the player_order rung until its chain ends (queries-and-chains.md, Idle and player orders).
	/// Refused while he is in an episode.
	[[nodiscard]] OrderRefusal issueOrder(EntityID colonist, assets::EntryHandle<assets::OrderEntry> order, const ChainTarget& target);

	/// The label of the order whose chain `task` runs; none for any other task.
	[[nodiscard]] const std::string* orderLabelOf(const Task& task) const;

	/// The roster card's text for the low-mood behavior whose episode `task` runs (its `card`); none for any other task.
	[[nodiscard]] const std::string* lowMoodCardOf(const Task& task) const;

	/// What the player reads for the change of clothes `task` runs, its behavior's label; none for any other task.
	[[nodiscard]] const std::string* changeLabelOf(const Task& task) const;

	/// The toast an episode's act raises: its behavior's level, and its label with `{target}` named ("Venting to Rin"),
	/// which the player reads under the colonist's name (mood.md, Toasts and alerts).
	struct EpisodeToast {
		assets::ToastLevel level = assets::ToastLevel::None;
		std::string		   text;
	};

	/// The toast of the episode `colonist` holds; none with no episode, or for a behavior whose level is none.
	[[nodiscard]] std::optional<EpisodeToast> episodeToastOf(EntityID colonist) const;

	/// The episode `colonist` holds names `target` in its label from now on, the creature a burst's walk was drawn to;
	/// the label as the player reads it, or none for no episode, one not in bursts, or a behavior with no target.
	std::optional<std::string> renameEpisodeTarget(EntityID colonist, const ChainTarget& target);

	/// Why the dev verb `episode` started none.
	enum class EpisodeRefusal : uint8_t {
		None,
		/// Only a colony member with a mood has episodes.
		NotAMember,
		/// His creature includes no low-mood behavior: none is loaded.
		NoLowMoodBehavior,
		/// The behavior is none of the low-mood behaviors his creature includes.
		NoSuchBehavior,
		/// He is in an episode already.
		InEpisode,
		/// He is asleep and the behavior would wake him: only one that only gives thoughts leaves a sleeper asleep.
		Asleep,
		/// A target was given for a behavior with no `<target>`.
		TakesNoTarget,
		/// Its target query finds nothing for him, or not the target given.
		NoTarget,
	};

	/// Start the low-mood behavior `behavior` (a full id) as `colonist`'s episode whatever its requirements, his roll, and
	/// his cooldown: the dev verb `episode`, for testing. A behavior with a `<target>` takes `target` when it is given and
	/// its query finds it for him, else what its query draws, as the roll draws it; one without takes none. It begins as a
	/// roll's pick does: his affinity for it rises, he is given its announcement, and he decides at once.
	[[nodiscard]] EpisodeRefusal startEpisode(EntityID colonist, std::string_view behavior, std::optional<EntityID> target);

	/// A colonist's affinity for one low-mood behavior his creature includes: the whole, his baseline with what he learned,
	/// and the baseline alone; the behavior's tendency name when the whole is a tendency (at the tuning's `tendencyAt`),
	/// else none; and his picks of it in the last kTendencyCountDays.
	struct AffinityReading {
		const std::string* behavior = nullptr;
		float			   affinity = 0.0F;
		float			   baseline = 0.0F;
		const std::string* tendency = nullptr;
		uint32_t		   recentPicks = 0;
	};
	/// His affinity for each low-mood behavior his creature includes, in its order; none for a creature with none or no
	/// mood tuning loaded.
	[[nodiscard]] std::vector<AffinityReading> affinitiesOf(EntityID colonist) const;

	/// One behavior's weight in a roll.
	struct RollWeight {
		const std::string* behavior = nullptr;
		double			   weight = 0.0;
	};
	/// What `colonist`'s last roll that reached the pick weighed each behavior taking part, in his creature's order: every
	/// one with a weight above 0. Empty before such a roll. The dev view `what=colonists` shows it, for tuning.
	[[nodiscard]] std::vector<RollWeight> lastRollOf(EntityID colonist) const;

	/// The card text of the idle row whose chain `task` runs; none for any other task, or a row that gives none.
	[[nodiscard]] const std::string* idleCardOf(const Task& task) const;

	/// The card text of the work entry whose chain `task` runs; none for any other task, or an entry that gives none.
	[[nodiscard]] const std::string* workCardOf(const Task& task) const;

	/// `task` runs a work entry whose chain installs (a placement).
	[[nodiscard]] bool installsWork(const Task& task) const;

	/// `task` runs a work entry whose `<work>` its guards would refuse to start on the structure it acts on: built,
	/// ordered demolished, back to waiting on its clearing or materials, torn down, or gone; or whose builder spot it
	/// has lost (ActionSystem::builderSpotLeft). No work is left to hold the chain to.
	[[nodiscard]] bool workRefused(const Task& task) const;

	/// `option`, of this decision, cuts a source whose yield is `item`: a work chain whose take cuts a remembered
	/// harvestable yielding it.
	[[nodiscard]] bool cutsYield(const EvaluatedOption& option, uint32_t item) const;

	/// `task` runs a gathering's chain: a work entry whose `gathers` makes a leg toward the task's root (gatheringLegToward).
	[[nodiscard]] bool runsGathering(const Task& task) const;

	/// `task` runs a cut whose goods are left where they were cut (WorkChains::leaving).
	[[nodiscard]] bool leavesItsGoods(const Task& task) const;

	/// `task` runs a pull: work taking goods out of one storage container for another.
	[[nodiscard]] bool pulls(const Task& task) const;

	/// `task` moves a thing for its owner: a marked one off a site (WorkChains::carriesOff), or one to storage by its id
	/// (ChainGoal::uniqueItem).
	[[nodiscard]] bool carriesOff(const Task& task) const;

	/// `task` runs a cut that was to carry its goods in, with none in hand yet from a cut before it, and the player has since
	/// forbidden `colonist` to carry them there.
	[[nodiscard]] bool carryingForbiddenSince(EntityID colonist, const Task& task) const;

	/// The player forbids him carrying `item` in to `root`: the row its carry-in falls under is off.
	[[nodiscard]] bool carryingForbidden(const struct WorkPriorities* priorities, const GoalTask& root, uint32_t item) const;

	/// The most of its goods `task` puts down at the storage container it brings them to: what that one is short of, and of
	/// the rest what would not score better elsewhere (unitsElsewhere), as far as it has room for beside what others bring.
	/// None for any other put, and for food and tools, of which what he kept would pass for his own. `held` is how many he has.
	[[nodiscard]] std::optional<uint32_t> mostToPutIn(EntityID colonist, const Task& task, uint32_t held) const;

	/// `task`'s cargo is handed on to a gathering's next leg selected while it runs: a gathering's chain, or a work chain on
	/// its delivery (onWorkDelivery).
	[[nodiscard]] bool handsCargoOn(const Task& task) const;

	/// The cargo `offer`, a gathering's cut or pile, takes on from `task` if selected (nextGatheringLeg, or the record it
	/// adopts): what its chain counts as handed (ChainGoal::cargo), so a `have` is met only by goods
	/// beyond it. 0 for any other option.
	[[nodiscard]] uint32_t gatheringCargo(const ChainOffer& offer, const Task& task) const;

	/// The record in `task`'s load whose goods `offer`, a leg of a gathering, takes on if selected (recordToAdopt).
	[[nodiscard]] static const SuspendedWork* adoptedBy(const ChainOffer& offer, const Task& task);

	/// Every task's claims, built from the tasks by the first to ask since this system's update began, inside it or after
	/// it. A system that runs before this one reads what the last update left.
	[[nodiscard]] const ClaimIndex& claimIndex() {
		ensureClaimIndex();
		return m_claims;
	}

	/// `place` is one `colonist` got to the walk's end for and still can't work: it is passed by as one with no known way is
	/// (SourceReachMemo's verdicts), for as long.
	void recordNoWayTo(EntityID colonist, world::WorldPoint place);

	/// File `task`'s claims with the index, those of the work it has set down too, for claims the chain runner took after this update's decisions, so a
	/// creature whose query reads the index later in the same update sees them. Nothing to file while nobody has read the
	/// index: the build reads the task.
	void appendClaims(EntityID colonist, const Task& task) {
		if (m_claimsBuilt) {
			m_claims.append(colonist, task);
			m_claims.suspend(colonist, task);
		}
	}

	/// `task`, on a rung that bumps, has just taken its claims on `target` (ActionSystem::takeStepClaims, at its selection
	/// or a later leg): it takes the target from the holders it may bump (bumpable), a use from every one of them unless a
	/// holder it may not bump keeps it, a source share from the lowest-ranked, latest of them as far as the source falls
	/// short (none when they cannot cover it, or its count is unknown). Each bumped holder loses his claims on it at once, and his next
	/// decision ends his task (bumpHolder). Nothing for a task on a rung that does not bump. task-claims.md, Bumping.
	void bumpLowerRungs(EntityID bumper, const Task& task, const ChainTarget& target);

	/// Give the decision the behavior library and the query evaluator it shares with the chain runner, so it offers the
	/// chains a creature's needs, idle rows, and the colony's work entries name, and the library's compiled row
	/// conditions: a `<satisfiedBy>` or `<idle>` row with a `when` is offered only while its condition is true of the
	/// deciding creature. The conditions must be the ones compiled from this library (RowConditions::compiledFrom); any
	/// others stop the game with a logged error. Unwired, it offers none. All three must outlive the system; whoever
	/// reloads the library rewires it.
	void setChains(const assets::EntryLibrary& library, queries::QueryEvaluator& evaluator, const conditions::RowConditions& rowConditions);

	/// Have colony members choose their clothes: the vocabulary the clothing conditions are written in, and what counts how
	/// much. Both must outlive the system. Without them, or in a world given no ColonyOutfits, nobody chooses.
	void setClothesRules(const conditions::ConditionVocabulary& vocabulary, const outfits::OutfitWeights& weights);

	/// What a need chain's walk finds where it ends, before the action after it starts.
	enum class Arrival : uint8_t {
		/// The chain still fits: its action starts in this update.
		GoesOn,
		/// No need it serves offers it any more: it ends, and the creature decides again at once.
		NotNeeded,
		/// Another chain of a need it serves ranks first now and acts where he stands: it has started in its place.
		Replaced,
	};

	/// Ask again, as `entity`'s need chain ends its walk, what started the trip: the options of its own chain and of the
	/// chains of the needs it serves, ranked as the decision ranks them, with the target he walked to kept. Nothing else is
	/// offered, so no other option takes him at arrival that a decision a moment earlier would not have
	/// (queries-and-chains.md, Re-checked on arrival).
	[[nodiscard]] Arrival reconsiderOnArrival(EntityID entity);

	/// Whether the creature acts on the need at `slot` of its need list at all: a `<satisfiedBy>` row of its creature
	/// names a chain for it. Any other need is tracked and never acted on.
	[[nodiscard]] bool actsOn(EntityID entity, std::size_t slot) const;

	/// The storage containers the colony knows, each with one item it holds, and the stamp that moves whenever what they
	/// list does (QueryWorld::storageContainers, storageContainersStamp). Listed again only when something it is listed from has changed.
	[[nodiscard]] std::span<const queries::KnownStorageContainer> storageContainers(uint64_t& stamp);

	/// storageContainers as a chain serving the root goal `rootGoalId` (0 for none) reads them: for one that leaves a storage
	/// container its minimum (ecs::leavesMinimum), each one's quantity above it, those with nothing above it left out. The
	/// stamp moves whenever what it lists does, and the two lists never share one.
	[[nodiscard]] std::span<const queries::KnownStorageContainer> storageContainersFor(uint64_t rootGoalId, uint64_t& stamp);

	/// Whether `entity` could walk to `place` for work, which the memory or storage container key `key` names: within
	/// kWorkDistanceLimitMeters, with no verdict of his routes against it, and joined to him. As its queries pass places over,
	/// so what the player is told is what the decision finds. With a `memory` an answer is kept while he stands within a metre of
	/// where he stood: one of no way until connectivity moves, and one of a way for a second. `standsIn` is the component he
	/// stands in, filled the first time it is needed, for one asker to pass again while he stands still.
	[[nodiscard]] bool inReach(
		EntityID									  entity,
		world::WorldPoint							  place,
		PlaceKey									  key,
		std::optional<geometry::nav::ComponentLabel>& standsIn,
		struct ReachMemory*							  memory = nullptr
	) const;

	/// A storage container changed in place: what it holds, its rules, or where it stands (ecs::storageChanged).
	void storageChanged() { ++storageRevision; }

	[[nodiscard]] int priority() const override { return 60; }

	[[nodiscard]] const char* name() const override { return "AIDecision"; }

	/// Somebody who could fetch goods: where he is and on what ground, and what he knows of and has found no way to.
	struct Fetcher {
		EntityID					  colonist = kInvalidEntity;
		world::WorldPoint			  position;
		const struct SourceReachMemo* reach = nullptr;
		const struct Memory*		  memory = nullptr;
		geometry::nav::ComponentLabel label = geometry::nav::kNoComponent;
		float						  radius = 0.0F;
	};
	/// Into `listed`, whoever the player lets carry `item` in to anything. With no mesh each is on no ground.
	void listFetchers(uint32_t item, std::vector<Fetcher>& listed) const;
	/// One of `listed` can get to the goods filed as `goods` at `at`, as far as is known: there is somewhere on his ground to
	/// stand beside them (standsBesideGoods), and he holds no verdict on them. A wall splits no component, so goods behind
	/// one are out only once a fetcher has found no way there, and in again for another who knows of them and hasn't.
	/// `stored`: in a storage container, which every colonist knows of once one does; a pile he has to know himself.
	[[nodiscard]] bool someoneCanFetch(std::span<const Fetcher> listed, const PlaceKey& goods, world::WorldPoint at, bool stored) const;

	/// Into `listed`, by id, the colony's members who can bring goods to `destination`, a station or a building site at
	/// `at`, as far as is known: within kWorkDistanceLimitMeters of it or already on work for it, put
	/// down for a need included, with somewhere on their ground to stand beside it, or anywhere in the area of a site that
	/// takes deliveries so, and holding no verdict on it.
	void listWhoCanSupply(EntityID destination, world::WorldPoint at, std::vector<EntityID>& listed) const;

	/// What is kept of the sites deliveries can't be brought to.
	[[nodiscard]] const DeliveryReach& deliveryReach() const { return sitesReached; }

	/// Whether `colonist` has a way to `target` as far as is known: what chainRouteEnd finds for the one deciding.
	[[nodiscard]] bool hasWayTo(EntityID colonist, const ChainTarget& target) const;

private:
	/// Check if entity should re-evaluate its current task
	/// @param entity Whose task it is
	/// @param task Current task; what it holds against asking twice is let go of here as it passes
	/// @param needs Current needs component
	/// @param movementTargetActive Whether the entity's MovementTarget is active (walking to a point): a wander
	///        (walksToADrawnPlace) awaiting its route decides at the interval, as any walk does
	/// @param wild Whether the entity is a wild animal: it decides at kWildReEvalInterval, its wander included, and as an
	///        action of its own starts and ends
	/// @return Why he decides now, or nothing when he doesn't
	[[nodiscard]] std::optional<DecisionCause>
	shouldReEvaluate(EntityID entity, struct Task& task, const struct NeedsComponent& needs, bool movementTargetActive, bool wild);

	/// Why somebody who acts or strolls decides now: something came to take his work from him, or the player changed what he
	/// may do. While he strolls, idles, or is in an episode he also looks for better work now and then. While he works, eats,
	/// or sleeps (`action`) he doesn't: a need that changed level wakes him, and so does new work that could outrank what he
	/// is at. Asked every update, so each is a lookup.
	[[nodiscard]] std::optional<DecisionCause>
	causeWhileAtIt(EntityID entity, struct Task& task, const struct NeedsComponent& needs, const struct Action* action) const;

	/// The player has forbidden or allowed `entity` a row since he last decided. The rows are compared only once the table
	/// has been written.
	[[nodiscard]] bool workTableChangedFor(EntityID entity, struct Task& task) const;

	/// The cause to decide on when a need has turned critical or urgent since the last decision and he serves none so pressing.
	[[nodiscard]] std::optional<DecisionCause>
	newlyPressingNeed(EntityID entity, struct Task& task, const struct NeedsComponent& needs) const;

	/// The task is an idle row's chain at its first `go`, walking to a place its query drew (firstGoDrawsAPlace): a
	/// wander.
	[[nodiscard]] bool walksToADrawnPlace(const struct Task& task) const;

	/// The needs of `needs`' list that some creature's chains meet, a bit per slot: a need of these crossing into
	/// critical decides at once. One the player forbids `entity` every way of meeting is left out, so he isn't sent to
	/// decide over what he won't be offered. Allocates nothing, so it may run every tick.
	[[nodiscard]] NeedMask chainedNeedsOf(EntityID entity, const struct NeedsComponent& needs) const;

	/// The needs of `needs`' list the player forbids `entity` every way of meeting, by his work table. Never one with a
	/// chain the table doesn't list, nor one no chain of his meets.
	[[nodiscard]] NeedMask forbiddenNeedsOf(EntityID entity, const struct NeedsComponent& needs) const;

	/// Keep `entity`'s forbidden needs in his trace, for the conditions about to be asked of him (needsForbiddenTo).
	void noteForbiddenNeeds(EntityID entity, const struct NeedsComponent& needs, struct DecisionTrace& trace) const;

	/// Drop all that was worked out for the last decision, whoever's it was: every decision begins with this, so nothing one
	/// keeps (the members reused across colonists) is ever read by another.
	void forgetLastDecision();

	/// Build the decision trace: every need, work, and idle option the colonist has, sorted by the
	/// (tier, score) key, with the best reachable one marked Selected
	/// @param currentTask Current task (used to preserve target when already pursuing a need)
	/// @param inventory Colonist inventory (for checking food availability)
	/// @param sourceReach The colonist's route verdicts (targets a route found no known way to)
	/// @param draws The generator of his decision (ChainDecision::draws), kept by the caller for the chain it starts
	/// @return The decision's context, for checking another of its rows (checkRow) before the decision acts.
	struct ChainDecision;
	[[nodiscard]] ChainDecision buildDecisionTrace(
		EntityID entity,
		world::WorldPoint position,
		const struct NeedsComponent& needs,
		const struct Memory& memory,
		const struct Task& currentTask,
		const struct Inventory& inventory,
		struct SourceReachMemo& sourceReach,
		foundation::Pcg32& draws,
		struct DecisionTrace& trace);

	/// With no option at all he holds where he stands, with no task and movement off, and decides again at the interval;
	/// `why` is his reason text.
	void holdWithNoOption(struct Task& task, struct MovementTarget& movementTarget, const char* why);
	/// A try of his search came to nothing: count it, and give the search up for a while once it is one too many.
	void noteSearchMiss(struct Task& task) const;

	/// Ask nav for a route from where the colonist stands to the task's target (NavigationSystem::requestRoute),
	/// under his belief (known segments and openings), and keep the ticket and its goal on the task,
	/// cancelling any still out. `keepWalking`: the target is the one his route leads to (a replan); while
	/// he has that route he walks on, and the answer replaces it. Otherwise, or with no route left to walk,
	/// he stands (movement off, no route) awaiting it (NavState::AwaitingRoute). An answer nav gives at
	/// once is applied here.
	///
	/// MOVEMENT INVARIANT: a colonist moves ONLY by following a NavPath. With no NavigationSystem
	/// wired (headless tests only) there is no mesh, and MovementSystem steers straight at the target.
	void requestRoute(EntityID entity, struct Task& task, world::WorldPoint position, const struct Memory& memory,
					  struct MovementTarget& movementTarget, bool keepWalking);

	/// Apply the answer to the task's route once nav has one; nothing while it is out, and a ticket nav no
	/// longer holds is asked again. An answer for a goal the task has since left is dropped and the current
	/// target asked for. Routed: a need asked for several sources, or a delivery for several places at its site
	/// (Task::sourceChoices), heads for the one the route reached, a source's claim moved there; the route
	/// is attached from where he now stands (joinRoute), stamped with the belief it was asked under and the current nav generation, and he
	/// walks it; a source another colonist has claimed since the request went out (and holds against him)
	/// is not taken, and he decides again at once. No known way: he stops (NavState::CantFindWayTo,
	/// failRoute), a verdict on every target. Ground on its way: not a failure, he waits (AwaitingMesh)
	/// and asks again once awaitedGroundDue. No known way for a colonist the snap holds inside a
	/// placed obstacle is "not now": he stands (awaitingSnap) until the snap lets go. One that came without a search,
	/// from a point no route can start at any more (Task::routeAskedFrom), is asked again from where he stands now, or
	/// fails with no verdict (StartBlocked) when none can start there either.
	void takeRouteAnswer(EntityID entity, struct Task& task, world::WorldPoint position, const struct Memory& memory,
						 struct MovementTarget& movementTarget);

	/// A deferred route (AwaitingMesh, awaitingSnap) is asked for again: the ground it waits on may have
	/// changed since it was asked (NavigationSystem::awaitedGroundEpoch moved off Task::routeAskedGroundEpoch) and
	/// kReEvalInterval has passed since it was last asked.
	[[nodiscard]] bool awaitedGroundDue(const struct Task& task) const;

	/// Another colonist holds `choice` of this need chain against him by the rules the decision offers food by: an eater
	/// at least as urgent holds a bush or a meal's share of a pile or storage container against a hungry colonist.
	[[nodiscard]] bool sourceHeldAgainst(EntityID entity, const struct Task& task, const SourceChoice& choice);

	/// Where a colonist at `from` may stand to reach `target`, nearest him first: beside the placed obstacle
	/// in the mesh it lies in, either side of the built wall it lies in, else where his disc fits beside the
	/// target on its side of every wall, the target itself on ground the disc fits
	/// (NavigationSystem::standPointsBeside); the target itself off every face a mover may stand on (water,
	/// unmeshed ground), left to the route. `placedTarget`: the target is a placed thing (a harvest's
	/// source), always asked of standPointsBeside. Empty: nowhere to stand.
	[[nodiscard]] WorldStandPoints standPointFor(world::WorldPoint target, world::WorldPoint from, float radius, bool placedTarget) const;

	/// Where a route from `from` (a colonist of `radius` on component `his`) to `target` ends when he is joined to it,
	/// with no search (routeEndAt): the stand point beside the target on his component, the target itself on ground his
	/// disc fits; none for no known way, or nowhere to stand. Needs the mesh.
	[[nodiscard]] std::optional<world::WorldPoint>
	askRouteEnd(world::WorldPoint from, geometry::nav::ComponentLabel his, float radius, world::WorldPoint target) const;

	/// Whether a colonist of `radius` on the ground labelled `label` has somewhere to stand to take `goods`, wherever on that
	/// ground he is: in the use areas of the storage container or station they are in (`stored`), else
	/// NavigationSystem::hasStandPointOn.
	[[nodiscard]] bool standsBesideGoods(geometry::nav::ComponentLabel label, float radius, world::WorldPoint goods, bool stored) const;

	/// askRouteEnd, answered once per target per decision (m_routeEnds), whichever option or query asks.
	[[nodiscard]] std::optional<world::WorldPoint>
	routeEndFor(world::WorldPoint from, geometry::nav::ComponentLabel his, float radius, world::WorldPoint target);

	/// Why a route failed, which decides what the failure says about its targets.
	enum class RouteFailure : std::uint8_t {
		NoStandPoint, // nowhere to stand beside the target: a verdict on it
		NoKnownWay,	  // the route's answer: a verdict on every target, unless his belief moved since it was asked
		StartBlocked  // no route can start where he stands, or the snap held him past the wait: no verdict
	};

	/// The route stands as failed: stopped, CantFindWayTo, and, by `why`, a verdict on every target it was
	/// asked for (SourceReachMemo) under the current connectivity epoch, so the next decision takes his
	/// next choice. One place of a building site is only noted as tried while the site
	/// has others. A need's nearest-of round that found no known way widens its next round.
	void failRoute(EntityID entity, struct Task& task, const struct Memory& memory, struct MovementTarget& movementTarget, RouteFailure why);

	/// A route's search found no known way for his task: after enough of them his ground is walked over from his side
	/// (SourceReachMemo::noteRefusal), so what lies past all of it is not asked about.
	void noteRefusal(EntityID entity, const struct Task& task, world::WorldPoint position, const struct Memory& memory);

	/// Goes on with the one look for ways of the whole colony, and begins the next when there is none. One that is dropped makes
	/// way for the next at once; one that ends with something found takes the update.
	void lookForWaysDue();

	/// The look of whoever has been due longest. None when nobody is.
	[[nodiscard]] std::optional<FieldLook> nextFieldLook();
	[[nodiscard]] WayLook				   waysFrom(world::WorldPoint from, EntityID colonist) const;
	[[nodiscard]] float					   radiusOf(EntityID entity) const;

	enum class LookState : std::uint8_t { GoesOn, Over, Dropped };
	LookState goOnWith(FieldLook& look, std::size_t& steps);

	/// The ends of the field's open strips, sorted, each once.
	[[nodiscard]] std::vector<world::WorldPoint> endsOfStrips(EntityID field) const;

	/// Each colonist who seems to stand on the ground another was found shut in on has his own walked over, once for as long as
	/// a verdict lasts: one who never looks for a way himself learns it too, and one outside its bounds' corner is found free.
	void walkOverSharedGround();
	void walkOverHisGround(EntityID entity, struct SourceReachMemo& memo, world::WorldPoint position, const struct Memory& memory);

	/// How many times the nearest-of round a task's route asks is doubled, in `memo`: a need chain's by the query its
	/// running `go` asks (resolveChainTarget); null for a task that asks no round.
	[[nodiscard]] std::uint8_t* roundWideningOf(struct SourceReachMemo& memo, const struct Task& task) const;

	/// Times a need's round can be doubled (SourceReachMemo::queryRoundWidening): kNearestOfCount up to kWidestRound.
	static constexpr std::uint8_t kMaxRoundWidening = 2;
	static_assert((kNearestOfCount << kMaxRoundWidening) == kWidestRound);

	/// Cancel the task's route still out, if any.
	void dropRoute(struct Task& task);

	/// The creature drops what it was doing, its route with it, and stands, deciding again only at its interval: an animal
	/// stranded off the mesh, or one an action holds (Action::heldTarget).
	void standStill(EntityID entity, struct Task& task, struct MovementTarget& movementTarget);

	/// Set the task's nav state. Entering or leaving the failed state (CantFindWayTo) re-files the task
	/// in this update's index: failed, it holds only the goods it carries; routed again, all its claims.
	void setNavState(EntityID entity, struct Task& task, NavState navState);

	/// The idle hands rule: about to idle (an idle row's chain, or no option at all) holding a two-hand armful that
	/// no root it knows wants, put it down as a loose pile (the drop path, which merges it into a pile at the spot).
	/// A carried packaged item is never one.
	void putDownUnwantedArmful(Inventory& inventory, world::WorldPoint position, const DecisionTrace& trace);

	/// He holds a two-hand armful, a packaged thing aside.
	[[nodiscard]] bool holdsArmful(const Inventory& inventory) const;

	/// Put the armful he holds (holdsArmful) down where he stands as a loose pile; the units put down.
	uint32_t putDownArmful(Inventory& inventory, world::WorldPoint position, EntityID boundFor = kInvalidEntity);

	/// Starting `selected`, work that moves no two-hand armful he holds, he puts it down first: a pile anyone can haul,
	/// where held it would keep a chopper's hands full from one marked tree to the next. So he does setting out to search for
	/// a need's source, and for a critical need whose chain wants free hands, into storage within reach first. Any other
	/// need, an order, and an episode leave it to him, as he goes back to his work after.
	void putDownArmfulFor(
		EntityID entity, const EvaluatedOption& selected, Task& task, Inventory& inventory, world::WorldPoint position, const DecisionTrace& trace
	);

	/// Set down the goods the player forbids him carrying anywhere (mayCarry), before he decides. A delivery under way keeps
	/// its goods, a need's or an order's chain what it took, and he his food, his tools, and anything he owns. True when he set any down: they
	/// land at the end of the update, so a decision in this one would take them for goods still wanted.
	bool setDownForbiddenGoods(EntityID entity, const Task& task, Inventory& inventory, world::WorldPoint position);

	/// Settle the cargo whose claims ended with the colonist still holding it (Task::abandoned): a tool is put
	/// in storage within reach or set down where he stands, a pile any root can claim, so one lifted for a root
	/// never passes for his equipment; food stays his, as provisions, and a material stays carried and noted until he
	/// decides (setDownUnwantedGoods). Never more than was abandoned, and never what his claims still carry
	/// (task-claims.md, Cargo whose delivery ends).
	void setDownAbandonedCargo(EntityID entity, struct Task& task, struct Inventory& inventory);

	/// Of the materials noted on his task as abandoned, set down what no carry-in of `trace` has a taker for. True when
	/// he set any down: they land at the end of the update, so this decision's options are of goods he no longer holds.
	bool setDownUnwantedGoods(
		EntityID entity, struct Task& task, struct Inventory& inventory, world::WorldPoint position, const struct DecisionTrace& trace
	);

	/// `trace` offers him carrying `item` in somewhere he can now.
	[[nodiscard]] bool isCarriedIn(const struct DecisionTrace& trace, uint32_t item) const;

	/// The shared units of `item` he holds beyond what his claims carry, and beyond what a need's or an order's chain took, or he
	/// is carrying off a site.
	/// What somebody owns, he or another, is never counted.
	[[nodiscard]] uint32_t heldBeyondClaims(const struct Task& task, const struct Inventory& inventory, uint32_t item) const;

	/// Take `quantity` shared units of `item` off him, into storage within reach or onto the ground where he stands
	/// (storeOrDrop), bound for `boundFor`, and log it with `why`. True when he had any.
	bool putAway(
		EntityID entity, struct Inventory& inventory, uint32_t item, uint32_t quantity, world::WorldPoint position, const char* why,
		EntityID boundFor = kInvalidEntity
	);

	/// Somebody else's thing that he holds goes to the ground where he stands, and so does one he was hauling, his own
	/// included, once the haul has ended (Task::abandonedThing), unless it was given to him on the way or a step of his clothes names it. One in a pack he laid
	/// by goes beside that pack. All once he is awake and between actions, so whatever he uses next is his to use and its
	/// owner can reach it. The cargo claims it was part of go with it, and so does the haul when it was the last of them.
	void setDownWhatIsNotHisToKeep(EntityID entity, struct Task& task, struct Inventory& inventory);

	/// Whether the work of `selected` takes `item`, a tool of his in `inventory`, and he has no other of his own for it there.
	[[nodiscard]] bool isToolFor(EntityID entity, const struct Inventory& inventory, const EvaluatedOption& selected, EntityID item) const;

	/// The set-down hands rule, run when an option is selected: switching to anything but the chain placing the packaged
	/// thing it carries, or a need its hands are free for, it sets the thing down still packaged where it stands, or on
	/// the nearest valid ground off a site, for whoever places it next.
	void setDownCarriedPackage(EntityID entity, Inventory& inventory, world::WorldPoint position, const EvaluatedOption& selected);

	/// A colonist put goods away in `container` inside this update: what the caches hold for it is read again.
	void storageContainerChanged(EntityID container);

	/// Switching away from a work chain that carries its goods (past its take, or a cut with cargo):
	/// a one-hand item is stowed to the belt (not a tool the task carries for a root), then the backpack, else dropped; a two-hand armful is
	/// dropped when the selected task's first action needs free hands (a carry-in of what it holds does
	/// not). When the new task is a need and the colonist keeps the goods, the task becomes its
	/// suspended record (task-claims.md, interruption by the colonist's own needs), beside those of the same load; the
	/// goods of other work put down before it are abandoned.
	void handleChainInterruption(
		EntityID entity,
		Task& task,
		struct Inventory& inventory,
		world::WorldPoint position,
		const EvaluatedOption& selected);

	/// The hold with no option takes its instance id, holding no claims. The result is
	/// appended to the index so colonists deciding later this update see it.
	void acceptClaims(EntityID entity, Task& task);

	/// Every record in `task`'s load goes, its cargo abandoned (Task::abandonRecord) and its claims out of the index, but those of
	/// goods other than `item` on their way to `keptFor`.
	void abandonLoad(Task& task, EntityID keptFor = kInvalidEntity, uint32_t item = 0);

	/// The goods `task`'s chain carries become a record in his load, under the same claims; none it has yet to take.
	void suspendGoods(EntityID entity, Task& task, const struct Inventory& inventory);

	/// The storage container `offer` brings its goods to with the load he has for it, by a leg of the same trip; none for a pull,
	/// which joins no load, and for work toward anything else.
	[[nodiscard]] static EntityID loadGoesTo(const ChainOffer& offer);

	/// `selected` is a leg of the trip `task`'s chain carries goods on, for other goods than the chain's: they ride along.
	[[nodiscard]] bool goodsRideAlong(const EvaluatedOption& selected, const Task& task) const;

	/// Build the claim index if nobody has read it since this update began.
	void ensureClaimIndex();

	/// Brings a mover's route verdicts up to now. Done for every mover as an update begins, whoever decides in it, since other
	/// colonists and MarkSystem read them too, and once more for each as he decides.
	void keepRouteVerdicts(struct SourceReachMemo& sourceReach, const struct Memory& memory, world::WorldPoint position);

	// --- Chain options (ChainOptions.cpp) ---

	/// Per creature, the chains its needs name and its idle rows, resolved once when the library is wired.
	struct CreatureChains {
		/// The creature's definition name, which its creatures' Appearance names.
		std::string_view name;
		struct NeedChain {
			/// The need's id in the wired library, which chainNeedSlots finds a deciding colonist's slot of.
			assets::NeedId							need;
			assets::EntryHandle<assets::ChainEntry> chain;
			const char*								label = "";
			/// The row's `when`, in the wired row conditions; none for a row that always applies.
			std::optional<uint32_t>					condition;
			/// The work table's row it falls under; none for a need the table doesn't list.
			assets::EntryHandle<assets::WorkRow> workRow;
		};
		std::vector<NeedChain> needChains;
		struct IdleChain {
			assets::EntryHandle<assets::ChainEntry> chain;
			const char*								label = "";
			std::optional<uint32_t>					condition;
			/// The row as written, for the texts it gives its option's statuses.
			const assets::IdleRow* row = nullptr;
			/// Its first `go`'s query draws, so its target waits for the selection to reach it.
			bool deferred = false;
			/// Its chain walks first to a place its query draws around the creature (firstGoDrawsAPlace).
			bool drawsPlace = false;
		};
		std::vector<IdleChain> idleChains;
		/// The low-mood behaviors it includes, in its order, each with the claim kinds the steps acting on its target name,
		/// which its target's query reads others' claims by, and the amount the take it walks to its target for asks, by
		/// which its target's query sizes the share it claims.
		struct LowMoodBehavior {
			assets::EntryHandle<assets::BehaviorEntry> behavior;
			uint8_t									   claimsOnTarget = 0;
			std::optional<assets::StepAmount>		   amountOnTarget;
			/// For a take to full, the need and bound its eating fills.
			std::optional<assets::StepFill> fill;
		};
		std::vector<LowMoodBehavior> lowMood;
		struct ChangeClothes {
			/// The row as the wired library holds it.
			const assets::ChangeClothesRow* row = nullptr;
			const char*						label = "";
		};
		/// How it changes clothes; none for a creature that never does.
		std::optional<ChangeClothes> changeClothes;
	};

	/// Per work entry, what its options read beyond the entry, resolved once when the library is wired.
	struct WorkChains {
		/// The goal type it offers itself for; none for a care goal, which the sim does not make.
		std::optional<GoalType> goalType;
		/// The claim kinds the step acting on its source names, as bits of assets::ClaimKind, with a slot any step names: a
		/// slot is numbered by the source (a builder spot), whatever the step acts on.
		uint8_t claimsOnSource = 0;
		/// A `go` of its chain, or of a chain it runs, walks to the option's destination, which is then reach-tested at
		/// selection with its first target.
		bool walksToDestination = false;
		/// The claim kinds the steps acting on the option's target name, as bits of assets::ClaimKind.
		uint8_t claimsOnTarget = 0;
		/// A step of its chain holds the destination's one slot (a slot named by a step whose action works no `<work>`, a
		/// station's), so another holding it makes the option Reserved.
		bool holdsDestinationSlot = false;
		/// The acting `do` crafts (its action has a `<craft>`): offered for its goal waiting on materials or not, its row read
		/// from the station as it stands (AIDecisionSystem::offerCraft).
		bool crafts = false;
		/// A step of its chain, or of a chain it runs, installs: it places a packaged thing.
		bool installs = false;
		/// The action of the first `do` its chain performs (through `have` and `run` steps) that names one action, whose
		/// skill its option scores with; and the option target that `do` acts on (its `on`, else what the `go` before it
		/// walks to), on which a `<work>` is offered only where its guards let it start. Unset when there is none.
		assets::EntryHandle<assets::ActionEntry> acting;
		std::optional<assets::StepTarget>		 actingOn;
		/// The skill its option scores with (scoredSkillOf); none for work no skill is used in.
		const std::string* skill = nullptr;
		/// The acting `do` cuts the option's source: a take whose action works on harvestables (every member's, for a group). A
		/// definition he holds no tool to cut is no source of it, and with no source he could cut the entry leaves no row.
		bool cutsSource = false;
		/// The acting `do` takes its source and does not cut it: it fetches goods (a pile, a storage container), so it is
		/// offered only for an item that can be carried.
		bool fetches = false;
		/// A mark's work that fetches: it lifts the marked thing, by the armful, and sets it down at the goal's destination.
		bool carriesOff = false;
		/// Game seconds the acting `do` takes to lift goods, and the skill it cuts with: what a source's time is worked out
		/// from.
		float			   takeSeconds = 0.0F;
		const std::string* cutSkill = nullptr;
		/// Its source query weighs `trip_seconds` or `destination_distance`, ranking its sources by the whole trip to the
		/// source and on to the goal's destination: its option is as far as that whole trip.
		bool ranksByTrip = false;
		/// A step of its chain, or of a chain it runs, names an inbound claim: it brings goods to its goal, so it is offered
		/// for a goal waiting on its materials (Blocked) as for an available one.
		bool bringsGoods = false;
		/// The leg of a gathering an entry with `gathers` makes, by its chain's shape: a take that cuts its source, any
		/// other take of its source (a pile, or a withdraw, so loose and stored goods rank alike), or the carry-in of what
		/// the creature carries. None for an entry without `gathers`. Read through gatheringLegToward, as a withdraw toward
		/// a storage container makes none.
		std::optional<GatheringLeg> gatheringLeg;
		/// Its source query reads storage containers: it withdraws the items a goal's rules name, never its category's.
		bool withdraws = false;
		/// The chain that leaves a cut's goods where they were cut: the work's own, where that is all it does, or the one it gives
		/// a colonist forbidden to carry them in. None for an entry that gives neither.
		assets::EntryHandle<assets::ChainEntry> leaving;
		/// One of its option's texts, and whether the option reads as it whole (the entry gives it) or as it with its target
		/// and why it waits (the label of the row its category names).
		struct Text {
			const char* text = "";
			bool		whole = false;
		};
		/// Its option's texts by status for goals whose root is of one kind: `label` (the root kind's `<text>` row's, else
		/// the entry's, else its category row's label), `noRoom` (else `label`), the two cut gates' (else `noRoom`), and
		/// `regrowing` (else `label`).
		struct Texts {
			Text label;
			Text noRoom;
			Text noRoomForCut;
			Text noContainerRoomForCut;
			Text regrowing;
		};
		/// By the root's kind (assets::WorkRoot), then for a root of no kind a `<text>` row names.
		std::array<Texts, assets::kWorkRootKinds + 1> texts;
		/// Its text while the creature carries the goal's packaged thing: the entry's `carrying`, else its own label.
		Text carrying;
		/// A craft's texts while its station's store lacks an input of the job, and while the room to stand at the station
		/// is on ground nobody has seen: the entry's `awaiting` and `unexplored`, each else its own label.
		Text awaiting;
		Text unexplored;
	};

	/// One chain a deciding colonist's seeking needs name, and the needs that name it.
	struct NamedChain {
		assets::EntryHandle<assets::ChainEntry> chain;
		NeedMask								needs = 0;
	};

	/// What one deciding colonist's chain options read, gathered once per decision.
	struct ChainDecision {
		EntityID					 entity = kInvalidEntity;
		const world::WorldPoint		 position;
		const struct NeedsComponent& needs;
		const struct Memory&		 memory;
		const struct Task&			 currentTask;
		const struct Inventory&		 inventory;
		struct SourceReachMemo&		 sourceReach;
		float						 agentRadius = 0.3F;
		bool						 haveMesh = false;
		geometry::nav::ComponentLabel hisLabel = geometry::nav::kNoComponent;
		/// The chain runner whose walk the options read, and the simulation clock queries read, found once a decision.
		ActionSystem* actions = nullptr;
		double		  now = 0.0;
		/// Game seconds he takes to walk a metre, for weighing trips; found with the runner.
		float secondsPerMeter = 0.0F;
		/// His column of the player's work table, found with the runner; null while nothing is set in it.
		const struct WorkPriorities* priorities = nullptr;
		/// What he can take out of the pack he laid by to sleep (listOwnPack), and its stamp; found with the runner.
		std::vector<queries::KnownStorageContainer> ownPack;
		uint64_t									ownPackStamp = 0;
		/// His that others have on them (listGivenTools), and its stamp; found with the runner.
		std::vector<queries::KnownStorageContainer> givenTools;
		uint64_t									givenToolsStamp = 0;
		/// What he carries once that pack is on again (withLaidByPacks), as he puts it on before any work while there is a way
		/// to it; none laid by, nothing.
		std::optional<Inventory> dressed;
		/// What room for work is judged by, whether his pack is on him or beside his bed with a way to it: read here and
		/// nowhere else, or work he has room for only without the pack gets him up to dress and lie down again.
		[[nodiscard]] const Inventory& forWork() const { return dressed.has_value() ? *dressed : inventory; }
		/// Garments he was to put away that no storage container takes any more: they stay with him, or lie where he stands
		/// (settleGarments).
		std::vector<EntityID> garmentsToSettle;
		/// A search the selection came to drew no point that will do.
		bool searchDrewNothing = false;
		/// And ended the selection with nothing selected, for him to draw again at the next decision: the search row's label.
		const char* waitsToSearch = nullptr;
		/// What his last decision had him go for next (DecisionTrace::next).
		std::optional<DecisionTrace::NextWork> nextBefore;
		/// What its queries draw from, and the chain it starts after them: held beside the decision, so a copy of it draws on
		/// from the same generator and never the same numbers again.
		foundation::Pcg32& draws;
	};

	/// A tool the deciding creature could go and get for work whose source takes one, worked out once a decision for each
	/// type and fetch chain (lookForTool).
	struct ToolToGet {
		/// What he takes it from; unresolved for one he carries.
		ChainTarget source;
		/// Where it lies and how far that is: every distance to a source that takes it is by way of there.
		queries::WayPoint through;
		/// It is among the goods he carries, which other work has him let go of: he keeps it, and walks nowhere for it
		/// (ActionSystem::startChain).
		bool carried = false;
	};
	/// What one look for a type of tool found, his own apart from the shared ones.
	struct ToolLook {
		std::string_view						toolType;
		assets::EntryHandle<assets::ChainEntry> fetch;
		ToolsLookedFor							whose = ToolsLookedFor::Shared;
		/// Those there are for him, by their places in toolsToGet, the one he would take first. The first alone until every one
		/// is asked for; none with nowhere on him to carry one.
		std::vector<std::size_t> tools;
		bool					 everyOne = false;
		/// There is one, which somebody else has claimed.
		bool reserved = false;
	};
	/// Which of toolsToGet a work entry's cut of a definition goes for (chooseTool).
	struct ToolChoice {
		std::size_t								workIndex = 0;
		uint32_t								definition = 0;
		assets::EntryHandle<assets::ChainEntry> fetch;
		/// None when there is none to get.
		std::optional<std::size_t> tool;
	};
	/// Choose the tool work `workIndex` fetches with `step` for a cut of `definition`, unless this decision has: the first he can
	/// get (toolLooks) by way of which there is some of that work he could do now (worksWithin). A shared one is looked for only
	/// once none of his own will do, and not while one of his is claimed or on somebody else, which he waits for. With none that
	/// will do, the first he found, so that the option says what is wrong with the work.
	void chooseTool(const ChainDecision& decision, std::size_t workIndex, const assets::HaveStep& step, uint32_t definition);
	/// Whether a thing of `definition` that work `workIndex` could take and he could cut now (canCut) is within
	/// kWorkDistanceLimitMeters by way of `through`: a marked one for marked work, else any he remembers. It stops at the first.
	[[nodiscard]] bool
	worksWithin(const ChainDecision& decision, std::size_t workIndex, uint32_t definition, const queries::WayPoint& through);
	/// Every such thing within the limit of where he stands, whether or not he could cut it, for weighing several tools
	/// against: one farther off is so by way of any tool.
	struct CutPlace {
		PlaceKey		  key;
		world::WorldPoint position;
		bool			  clears = false;
	};
	[[nodiscard]] std::vector<CutPlace> placesToCut(const ChainDecision& decision, std::size_t workIndex, uint32_t definition) const;
	/// Whether he could cut the thing `key` names now, but for the tool: he remembers it, nobody else is at it, it is ripe, and
	/// there is a way to it, as the source queries pass things over. One a region `clears` needn't be ripe.
	[[nodiscard]] bool canCut(const ChainDecision& decision, const PlaceKey& key, bool clears = false);
	/// Look for a tool of `toolType` with the fetch chain of `step`, unless this decision has, and give the look's place in
	/// toolsLooked: the one place that lists where a tool may come from, which is what that chain's query names. It runs a query,
	/// one more for `everyOne`, so it is asked before another query's result is read, and may move every ToolToGet.
	std::size_t
	lookForTool(const ChainDecision& decision, const assets::HaveStep& step, const std::string& toolType, ToolsLookedFor whose, bool everyOne);
	/// chooseTool for each definition `offer`'s cut could take that he remembers and holds no tool for. A stamp of the
	/// answers, for QueryRequest::gateStamp; 0 when its chain fetches no tool.
	uint64_t lookForTools(const ChainDecision& decision, const ChainOffer& offer);
	/// The tool `chain` of work `workIndex` goes for before a cut of `definition`, as chooseTool chose it; null when he
	/// holds one, the cut takes none, the chain fetches none, or there is none to get.
	[[nodiscard]] const ToolToGet* toolFirst(
		const ChainDecision& decision, std::size_t workIndex, assets::EntryHandle<assets::ChainEntry> chain, const struct assets::AssetDefinition* definition
	) const;

	/// Whether he could cut a `definition` for `offer` with room for what it gives: he has the tool its cut takes or, by a
	/// chain that fetches one, could get it (lookForTools first), and the player hasn't switched that kind of cut off for him.
	[[nodiscard]] queries::GateAnswer mayCut(const ChainDecision& decision, const ChainOffer& offer, uint32_t definition) const;

	/// Add to `trace` an option for each chain the colonist's needs name (one per chain, serving every need that names
	/// it), for the order a colony member holds, for each work entry, goal, and item the colony's goals offer a colony
	/// member, and for each of its idle rows,
	/// each with its claims read and its rung set. Need and work options have their first target resolved here; an idle
	/// row's is resolved when the selection reaches it (resolveDeferredChain). Fills `decision`'s runner and clock. Costs
	/// nothing when the library offers no chain.
	void addChainOptions(ChainDecision& decision, struct DecisionTrace& trace);

	/// The selection reached `option`, a chain option whose target waits (ChainOffer::deferred): resolve it now. True
	/// when it was one.
	bool resolveDeferredChain(const ChainDecision& decision, EvaluatedOption& option);

	/// What the selection finds of an Available row: one it may take, one passed over (marked as it is: NoSource with no
	/// known way to its target, or what its deferred chain resolved to), one gone from the trace (a wander none of whose
	/// drawn points fits), or a search in that case, which the selection takes from the trace: it ends there with nothing
	/// selected, or goes on once he has tried enough (Task::kSearchTries).
	enum class RowCheck : uint8_t { Takeable, Passed, Gone, SearchDrewNothing };
	/// Check the Available row `at` of `trace` as the selection does, resolving a deferred chain and testing the reach
	/// of its target. The selection calls it in priority order, and a bumped colonist's carry-in is chosen by it.
	RowCheck checkRow(const ChainDecision& decision, struct DecisionTrace& trace, std::size_t at);

	/// The creature's start of `offer` on `first` failed within kChainRefusalTicks AI updates (chainRefusals).
	[[nodiscard]] bool chainRefused(EntityID entity, const ChainOffer& offer, const ChainTarget& first) const;
	[[nodiscard]] bool chainRefused(EntityID entity, assets::EntryHandle<assets::ChainEntry> chain, uint64_t goalId, const ChainTarget& first) const;
	/// The same of a chain that goes for `tool` first with the fetch chain `fetch`, whatever goal it was for.
	[[nodiscard]] bool toolRefused(EntityID entity, assets::EntryHandle<assets::ChainEntry> fetch, const ChainTarget& tool) const;

	/// The creature's chains, by its appearance's definition; none for a creature the library does not know.
	[[nodiscard]] const CreatureChains* creatureOf(EntityID entity) const;

	/// `entity`'s column of the player's work table, good until the table is next written; null while nothing is set in it,
	/// and for one who is no colony member.
	[[nodiscard]] const struct WorkPriorities* prioritiesOf(EntityID entity) const;

	/// The level of `need` below which one with `priorities` goes to meet it by `row`: the need's own seek level, but for a
	/// row the work table lists what its priority makes of it (seekLevelOf).
	[[nodiscard]] static float
	rowSeekLevel(const struct WorkPriorities* priorities, const CreatureChains::NeedChain& row, const struct Need& need);

	/// The rung a need's option is on, by its level: critical_need, urgent_need, or ordinary_need.
	[[nodiscard]] uint8_t rungOf(const struct Need& need) const;

	/// With `arriving`, only its own chain and the chains serving a need it serves are offered.
	void addNeedOptions(
		const ChainDecision& decision, const CreatureChains& creature, struct DecisionTrace& trace, const ChainProgress* arriving = nullptr
	);
	/// The idle rows that look for a need's source (`searchesFor`), each on the rung of the most pressing need it looks for
	/// that is urgent with no source known, and not offered while there is none, while the task under way serves another
	/// need that is still urgent (it is seen to first, or the two would take turns every few decisions), or while he has
	/// given the search up (Task::searchAgainAt). Read from the need options in `trace`, and sets
	/// DecisionTrace::needsWithNoSource. Never part of an arrival's re-check (reconsiderOnArrival).
	void addSearchOptions(const ChainDecision& decision, const CreatureChains& creature, struct DecisionTrace& trace);
	/// The idle rows that look for nothing, on the idle rung.
	void addIdleOptions(const ChainDecision& decision, const CreatureChains& creature, struct DecisionTrace& trace);
	/// Offer the creature's idle row `row` on the rung `tier`: as a need's chain when it searches for `searchedNeeds`, else
	/// as an idle one.
	void offerIdleRow(
		const ChainDecision& decision, const CreatureChains& creature, std::size_t row, uint8_t tier, NeedMask searchedNeeds,
		struct DecisionTrace& trace
	);
	/// The first step of his change of clothes (ClothesChange) that can be done now, between jobs: nothing while he is at a
	/// need, work, an order, or an episode, or would only go to sleep after it (staysForSleep). A sleeper that work is about
	/// to get up dresses first. Steps with nothing left to do are dropped.
	void addChangeOption(ChainDecision& decision, const CreatureChains& creature, struct DecisionTrace& trace);
	/// He sleeps, or sleep is among the options in `trace`, and no work he could take ranks above it: he stays as he is, or
	/// would put on what he takes off again for bed.
	[[nodiscard]] bool staysForSleep(const ChainDecision& decision, struct DecisionTrace& trace);
	/// The best rung of the sleep he is at, or bound for, and those among the options in `trace`; none without one.
	[[nodiscard]] std::optional<uint8_t> sleepRung(const ChainDecision& decision, const struct DecisionTrace& trace) const;
	/// A job held for somebody dressing for it (holdJob): its claims, as a task of their own, which each rebuild adds.
	struct HeldJob {
		EntityID colonist = kInvalidEntity;
		Task	 claims;
	};
	/// Holds `job`, if any, when it goes out of scope.
	struct JobToHold {
		AIDecisionSystem&	   system;
		std::optional<HeldJob> job;
		~JobToHold() {
			if (job.has_value()) {
				system.holdJob(std::move(*job));
			}
		}
	};
	/// The job he would dress for before he begins it. With a step of his change of clothes selected in `trace`, the one
	/// that keeps him from going back to sleep, the first he could take: none for somebody with no sleep to go back to,
	/// unless he `holdsOne` already. With work selected, that work, if he `holdsOne` or puts something down for it.
	[[nodiscard]] const EvaluatedOption* jobToDressFor(const ChainDecision& decision, struct DecisionTrace& trace, bool holdsOne);
	/// `job`, an option of this decision, as `colonist` holds it: what its chain would claim, less the tool it may fetch.
	[[nodiscard]] HeldJob heldBy(EntityID colonist, const EvaluatedOption& job) const;
	/// Nobody else is offered the job until its colonist next decides (task-claims.md, A job held while its colonist dresses).
	void holdJob(HeldJob held);
	/// His own decision reads the job he held as free. True when there was one.
	bool letGoOfHeldJob(EntityID colonist);
	/// What a step of his change of clothes comes to at this decision, and why it is over when it could not be done.
	struct StepOutlook {
		enum class Kind : uint8_t { Offered, NotNow, Over };
		Kind		kind = Kind::Over;
		const char* givenUp = nullptr;
		/// Not now, for somebody's work is moving it (isMovingThing), and he could fetch it from where it lies, or once it is
		/// carried from where it goes: it is to be waited for, and nothing chosen in its place.
		bool onItsWay = false;
	};
	/// Each judges its step and changes nothing; `offer` takes the step's targets when it is Offered. The first is for what
	/// he goes to and takes up, to put on or to have back, from `where` it is (findItem); `last` says no other step can still make room for it.
	[[nodiscard]] StepOutlook outlookOnFetching(
		const ChainDecision& decision, const struct ClothesStep& step, const std::optional<ItemWhere>& where, bool last, ChainOffer& offer
	);
	[[nodiscard]] StepOutlook outlookOnPutAway(
		ChainDecision& decision, const struct ClothesStep& step, const assets::ChangeClothesRow& row, bool last, ChainOffer& offer
	);
	/// Let `decision`'s garmentsToSettle go where they stay. True when there were any, so he decides again on what he holds.
	bool settleGarments(const ChainDecision& decision, struct Inventory& inventory);
	/// Goods still on their way somewhere, or a crate, are a job half done. Goods whose claims have ended are while bringing
	/// them in is what they do next (`carriesInNext`): between one tree and the next they are at nothing.
	[[nodiscard]] static bool isMidJob(const ChainDecision& decision, bool carriesInNext);

	// --- Choosing clothes (ClothesChoosing.cpp) ---

	/// With `selected` about to begin, or going on when it isn't `starts`: whether they have a new reason to look at what they wear, and if they do,
	/// what they'd wear now and the change to it (changeClothes). True when they have one to go through, for them to decide
	/// again. With nothing asked of them and nothing bare it reads their clothes and no more.
	bool chooseClothes(const ChainDecision& decision, const struct DecisionTrace& trace, const EvaluatedOption* selected, bool starts);
	/// Whether `task`, a need, an order, or an episode, is put down to begin `next`, which is work.
	[[nodiscard]] static bool isPutDownForWork(const struct Task& task, const ChainOffer& next);
	/// Whether `option` can be taken and is a sleep.
	[[nodiscard]] bool isSleepOnOffer(const ChainDecision& decision, const EvaluatedOption& option) const;
	/// The best option in `trace` so far that is Available.
	[[nodiscard]] std::optional<EvaluatedOption> bestOption(const ChainDecision& decision, const struct DecisionTrace& trace);
	/// The rung of the best option in `trace` so far, when that is a sleep.
	[[nodiscard]] std::optional<uint8_t> sleepComesFirst(const ChainDecision& decision, const struct DecisionTrace& trace);
	/// Where `offer`, work, is done: at what it cuts, or else where its goods go or its thing is built or made.
	[[nodiscard]] world::WorldPoint workPlaceOf(const ChainDecision& decision, const ChainOffer& offer) const;
	struct WorkNear {
		assets::EntryHandle<assets::WorkRow> row;
		std::vector<world::WorldPoint>		 places; ///< near any of them, by the row's stretchWithin
		world::WorldPoint					 haulsFrom; ///< where the goods of a haul are taken to lie
		float								 enough = 0.0F; ///< it stops counting once it has this many seconds
	};
	/// Game seconds of the work `near` asks for, at an untrained pace, that they know of, can get to, may do, and nobody else
	/// has taken. What is cut is near by where it stands, wherever its goods go, and counts once.
	[[nodiscard]] float workNear(const ChainDecision& decision, const WorkNear& near);
	/// Which kinds of work a condition of theirs names they are at a real stretch of, as `next`, work under `row` if it is
	/// work, is about to begin.
	void followActivities(
		const ChainDecision& decision, const outfits::ColonyOutfits& colony, const ChainOffer& next, assets::EntryHandle<assets::WorkRow> row,
		ChosenClothes& chosen
	);
	/// Whether a garment they went without as they last chose can be had now: they have come to see it, it was given to them,
	/// or whoever had it let it go. Looked for when something of that kind has happened, and every lookAgainHours, for what
	/// nothing tells of: they have come nearer, a way has opened, nobody is at it any more.
	[[nodiscard]] bool somethingTurnedUp(const ChainDecision& decision, const outfits::ColonyOutfits& colony, ChosenClothes& chosen);
	/// What they go without by `choice`, for somethingTurnedUp to go by.
	void noteLacking(
		const ChainDecision& decision, const outfits::ColonyOutfits& colony, std::span<const outfits::Candidate> candidates,
		const outfits::ClothesChoice& choice, ChosenClothes& chosen
	);
	/// What is asked of them now, and the `moment` it is read from; `toBed`, as it will be once they have set off to sleep.
	[[nodiscard]] ChosenClothes::Asked askedOf(
		const ChainDecision& decision, const outfits::ColonyOutfits& colony, const ChosenClothes& chosen, bool toBed, outfits::Moment& moment
	);
	/// The garments chooseClothes is given (outfits::ChooseClothesArgs::candidates).
	[[nodiscard]] std::vector<outfits::Candidate>
	garmentsFor(const ChainDecision& decision, const outfits::ColonyOutfits& colony, ChosenClothes& chosen);
	void changeInto(
		const ChainDecision& decision, const outfits::ColonyOutfits& colony, std::span<const outfits::Candidate> candidates,
		const outfits::ClothesChoice& choice, ChosenClothes& chosen
	);
	/// Shares and puts away what another garment has replaced, now that it is on.
	void letGoOfReplaced(const ChainDecision& decision, const outfits::ColonyOutfits& colony, ChosenClothes& chosen);

	void addWorkOptions(const ChainDecision& decision, struct DecisionTrace& trace);
	/// The order the colonist holds, on the player_order rung until its work is under way and on own_unfinished_work
	/// from then, put down or not; an order whose chain has ended, or that cannot be done, is dropped instead.
	void addOrderOption(const ChainDecision& decision, struct DecisionTrace& trace);
	/// Drop the order `colonist` holds, saying why in the log.
	void dropOrder(EntityID colonist, const char* why);
	/// A need's option (`selected`) taking `colonist` off `task`, the chain of the order he holds, puts the order down:
	/// it waits on its rung for him to take it up once the need is seen to. A task bumped from its target ends its order.
	void putOrderDown(EntityID colonist, const Task& task, const EvaluatedOption& selected);
	/// `task` runs the chain of the order `colonist` holds.
	[[nodiscard]] bool runsHeldOrder(EntityID colonist, const Task& task) const;
	/// `task` is interruptable work under way in `action`: a craft at its station, a strip of a field tilled, or the work
	/// of the order `colonist` holds. The switch gate ranks it on own_unfinished_work, whatever rung its option was on.
	[[nodiscard]] bool workUnderWay(EntityID colonist, const Task& task, const struct Action& action) const;
	/// `selected`, an urgent need's option, serves only needs that were already urgent when the work of the order `task`
	/// runs went under way: they wait for it (PlayerOrder::urgentAtWork).
	[[nodiscard]] bool urgentBeforeTheWork(EntityID colonist, const Task& task, const EvaluatedOption& selected) const;

	// --- Low-mood episodes (LowMoodEpisodes.cpp) ---

	/// Once a game hour on his own clock, for a colony member with a mood and low-mood behaviors: record his mood, drift
	/// his affinities, and, with no episode held and his cooldown over, roll for one at the curve's chance; on a hit, pick
	/// a behavior and hold it as his episode, and decide at once. A colonist the roll has not seen is given his tendencies,
	/// his first hour a drawn fraction of an hour away so a colony never rolls in one frame. `now` is
	/// TimeSystem::simulationSeconds. A colonist under the player's direct control rolls as any other, and an episode
	/// picked for him takes him from the player (releaseControl), which onControlTaken is told of.
	void rollLowMood(EntityID entity, world::WorldPoint position, const struct Memory& memory, struct Task& task, double now);

	/// Give a colonist the roll has not seen his tendencies, his first look a drawn fraction of an hour away.
	struct MoodTendencies& startTendencies(EntityID entity, double now, foundation::Pcg32& draws);

	/// Hold `picked` as `entity`'s episode on `drawn`: his affinity for it rises and his run of it counts, an episode takes
	/// him from the player's direct control, he is given its announcement about its target with his mood cause, and he
	/// decides at once. An episode whose chain only gives thoughts is given them and ends there, run its course, his task
	/// and control untouched.
	void beginEpisode(EntityID entity, assets::EntryHandle<assets::BehaviorEntry> picked, const ChainTarget& drawn, struct Task& task, double now);

	/// `name` kept for as long as the system lives, once however often it is given: an episode's target name, which its
	/// label and the options and tasks made from it point at.
	const std::string* keepTargetName(std::string name);

	/// What `behavior`'s target query is asked with for `asker`: its claims read on the low_mood rung, his own task's
	/// excepted.
	[[nodiscard]] queries::QueryRequest lowMoodTargetRequest(
		const queries::QueryRequest& asker, const CreatureChains::LowMoodBehavior& behavior, const struct Task& task
	) const;

	/// The episode `colonist` holds and has not started, whose option in `trace` was not selected: a higher rung took the
	/// decision, or it could not be had, so it is over. A selected one a non-interruptable action holds off waits.
	void settleUnstartedEpisode(EntityID colonist, const struct DecisionTrace& trace);

	/// The behavior his roll picks, each low-mood behavior of `creature` drawing its target first and taking part with its
	/// weight, in proportion to it; none when every weight is 0. The drawn target goes to `drawn`.
	[[nodiscard]] std::optional<assets::EntryHandle<assets::BehaviorEntry>> pickLowMood(
		EntityID entity, const CreatureChains& creature, world::WorldPoint position, const struct Memory& memory, const struct Task& task,
		float mood, double now, foundation::Pcg32& draws, ChainTarget& drawn
	);

	/// The episode he holds, on the low_mood rung; an episode whose chain has ended, that cannot be done, whose walk found
	/// no way, whose act has not begun within the tuning's time of the pick, or whose `<ends hours>` or an `<ends when>`
	/// row has come since its act began, ends instead.
	void addLowMoodOption(const ChainDecision& decision, struct DecisionTrace& trace);

	/// The episode `colonist` holds has started its chain.
	void markEpisodeStarted(EntityID colonist);

	/// The query engine a low-mood row's conditions read (conditions::QueryAccess), for one roll or one decision.
	class EpisodeQueries;

	/// What a query asked for `entity` where he stands reads of him, with no query, claims, or goal yet.
	[[nodiscard]] queries::QueryRequest askerOf(EntityID entity, world::WorldPoint position, const struct Memory& memory) const;

	/// The world a low-mood query reads at `now`: the colony's storage containers only when what is asked reads them
	/// (`listsStorageContainers`), and `generator` the one its weighted draw takes (none for a count or a fact, which draw
	/// nothing).
	[[nodiscard]] queries::QueryWorld lowMoodQueryWorld(bool listsStorageContainers, double now, foundation::Pcg32* generator);

	/// End the episode `colonist` holds, saying why in the log: relief when its chain finished or it reached one of its own
	/// ends (`ranItsCourse`), none for an interruption, and his cooldown begins.
	void endEpisode(EntityID colonist, const char* why, bool ranItsCourse = false);
	/// Drop the order `colonist` holds and has not started when its option in `trace` cannot be done and nothing above
	/// its rung was selectable (`selected`, none or on a rung no higher), so it was what he would do; behind a higher
	/// rung it waits.
	void settleUnstartedOrder(EntityID colonist, const struct DecisionTrace& trace, const EvaluatedOption* selected);
	/// `task` runs an order's chain whose order `colonist` no longer holds (replaced or dropped), or an episode's chain whose
	/// episode he no longer holds (ended by its own `<ends>`), or a change of clothes whose step was taken back: no hold keeps
	/// it.
	[[nodiscard]] bool runsWhatIsNoLongerHeld(EntityID colonist, const Task& task) const;

	/// What lets a colonist keep the work he is at, or takes it from him, whatever his options are (workHold).
	struct WorkHold {
		/// He left the colony and is at its work: he drops it, and no action, however uninterruptable, finishes it.
		bool leftColony = false;
		/// The player switched the work off since he took it (runsSwitchedOffWork): it ends at once, a cut under way included.
		bool switchedOff = false;
		/// Its entry stops when withdrawn and its goal or its root goal is gone: it ends at once, an uninterruptable action
		/// included. The player took the job back, or the region let its mark go (colony-orders.md, Cancel).
		bool withdrawn = false;
		/// He carries a load off, or a marked crate in his arms: the goal it left behind takes nothing from him, and he goes on
		/// to where it is set down.
		bool carryingOff = false;
		/// None of the above that ends it, and nothing else does: he may keep the chain he runs.
		bool mayKeep = false;
	};

	/// What has come to take `task` from `colonist`, as things stand now. Asked of everybody who acts, every update, so it is
	/// lookups by id, but for a change of clothes' few steps (runsWhatIsNoLongerHeld). Work its blueprint refuses is not here:
	/// the runner stops that itself (ActionSystem::advanceWork).
	[[nodiscard]] WorkLosses workLosses(EntityID colonist, const Task& task, const struct Inventory& inventory) const;

	/// He carries a load off, or a marked crate in his arms.
	[[nodiscard]] bool isCarryingOff(const Task& task, const struct Inventory& inventory) const;

	/// `task`'s hold on `colonist` as things stand now: its losses, and whether its work's blueprint refuses it.
	[[nodiscard]] WorkHold workHold(EntityID colonist, const Task& task, const struct Inventory& inventory) const;

	/// Offer work entry `workIndex` for `goal`, once for each item it is offered for (collectWorkItems), while the goal is
	/// offered: available, or a root waiting on its materials for work that brings goods to it or crafts, its root
	/// somewhere to stand, and a mark of the kind the work names.
	void offerWorkFor(const ChainDecision& decision, std::size_t workIndex, const GoalTask& goal, struct DecisionTrace& trace);

	/// The row of the player's work table `work` falls under (goalWorkRow).
	[[nodiscard]] assets::EntryHandle<assets::WorkRow> workRowOf(const struct GoalWork& work) const;

	/// The player switched work `workIndex` for `goal` and `item` off for the colonist, by the row it falls under. Goods
	/// already on their way toward the root, and a packaged thing in his arms, are still delivered. A cut whose kind waits
	/// on the source it finds is off here only when every row it could fall under is; its source query passes over the
	/// kinds that are off (askChainQuery).
	[[nodiscard]] bool switchedOff(
		const ChainDecision& decision, std::size_t workIndex, const GoalTask& goal, const GoalTask& root, uint32_t item
	) const;

	/// Into markGroups, the groups of the marks of work `workIndex`'s kind on placed things that he could take one of: he
	/// remembers such a thing, holds the tool a cut of it needs or could get one, and has its row switched on. The ones the
	/// player's priority adds most to come first, and those he goes for one tool for together.
	void readMarkGroups(const ChainDecision& decision, std::size_t workIndex);

	/// The player switched the work `task` runs off since he took it: no hold keeps it and no action. What he is bringing
	/// in is offered still (switchedOff), so he goes on with that.
	[[nodiscard]] bool runsSwitchedOffWork(EntityID colonist, const Task& task) const;

	/// Some row under which `item` could be carried in, to any root, is on in `priorities`.
	[[nodiscard]] bool mayCarry(const struct WorkPriorities& priorities, uint32_t item) const;

	/// What the cuts for one item are asked to give, and what is already there to meet it. Goods cut and left are on
	/// their way to no goal, so no goal's need falls as they are cut: a cut for a goal is offered against this instead.
	struct CutShortfall {
		uint32_t item = 0;
		/// What the build sites and crafting stations near him want that nobody is bringing and storage doesn't hold, and
		/// what the storage containers want toward their minimums that no other has to spare.
		uint32_t supplying = 0;
		uint32_t stocking = 0;
		/// The most the cuts under way whose goods will be left can give, his own aside.
		uint32_t coming = 0;
		/// Units lying loose (countLying), counted only for one who would leave what he cuts.
		std::optional<uint32_t> lying;
	};
	/// The shortfall of `item`, worked out once a decision, `lying` aside.
	CutShortfall& cutShortfallOf(const ChainDecision& decision, uint32_t item);
	/// Units of the item lying loose that the colony knows of, nobody has claimed, and someone can fetch or he can get to himself, and those in
	/// colonists' arms that no claim of theirs takes anywhere, set down or carried in before long; he sets his own armful
	/// down before he starts a cut to be left. No more are counted once these and what is coming cover `shortfall`.
	[[nodiscard]] uint32_t countLying(const ChainDecision& decision, const CutShortfall& shortfall);
	/// CutShortfall::coming for `item`.
	[[nodiscard]] uint32_t comingFromCutsLeft(const ChainDecision& decision, uint32_t item) const;
	/// How much of `item` is still to be cut for `root`. For one who `leaves` his goods, what no goods lying about, stored,
	/// or being cut to be left would meet; for one who carries his in, everything unless cuts under way to be left meet it.
	[[nodiscard]] uint32_t stillToCut(const ChainDecision& decision, const GoalTask& root, uint32_t item, bool leaves);
	/// Units of an item in storage: `all` of them, which a craft or a site may take, and those to `spare` above the
	/// storage containers' own minimums, which another storage container may (ecs::leavesMinimum).
	struct StoredUnits {
		uint32_t all = 0;
		uint32_t spare = 0;
	};
	/// The units of `item` in storage near him that nobody has claimed and one of fetchers can fetch.
	[[nodiscard]] StoredUnits countStored(const ChainDecision& decision, uint32_t item);

	/// Into fetchers, whoever could fetch `item` (listFetchers); the deciding colonist when that is nobody. Listed once for
	/// an item asked about again.
	void findFetchers(const ChainDecision& decision, uint32_t item);

	/// The row and the player's priority for the work options from `firstOption` on, once what each takes is settled: a cut's
	/// row is by what is cut.
	void settleWorkRows(
		const ChainDecision&  decision,
		std::size_t			  firstOption,
		const GoalTask&		  goal,
		const GoalTask&		  root,
		uint32_t			  item,
		struct DecisionTrace& trace
	);
	/// The same for one of them.
	void settleWorkRow(
		const ChainDecision& decision, const GoalTask& goal, const GoalTask& root, uint32_t item, struct EvaluatedOption& option
	);

	/// Offer the haul entry `workIndex` for a thing somebody owns that belongs in another storage container
	/// (StorageGoalSystem::ownedHauls), by its id: the first in rank order that he could fetch, to the best container he can
	/// bring it to, and the one he is on.
	void offerOwnedHauls(const ChainDecision& decision, std::size_t workIndex, struct DecisionTrace& trace);

	/// Offer work entry `workIndex`, whose goals are marks, for the marks nearest the colonist that he could take, as far
	/// out as a mark could still be the one selected (GoalTaskRegistry::forEachMarkedPlaceNearestFirst), and for every
	/// part-cut one.
	void offerMarkedWork(const ChainDecision& decision, std::size_t workIndex, struct DecisionTrace& trace);
	/// The most an option of marked work on a placed thing `meters` of walk from him scores, his skill bonus `skill`, for the
	/// marks that `markBonus` and the player's `priority` add to and nobody has begun
	/// to cut (ChainOffer::metersSaved).
	[[nodiscard]] static float markScoreCeiling(float skill, float meters, float markBonus, float priority);
	/// The least he walks from `goal`'s marked thing on to where it is carried off to, which its score counts too; 0 for
	/// work that isn't scored by the way on.
	[[nodiscard]] static float leastMetersOn(const WorkChains& resolved, const GoalTask& goal);

	/// Offer work entry `workIndex` for `goal` (whose root is `root`) and `item`; nothing when the root wants none of it.
	void offerWork(
		const ChainDecision& decision, std::size_t workIndex, const GoalTask& goal, const GoalTask& root, uint32_t item, struct DecisionTrace& trace
	);

	/// The most a load of `offer` set out for now may bring from `source`: the shortage alone out of a storage container of a
	/// higher level, which gives nothing for storing alone and would take the rest back; unbounded otherwise.
	[[nodiscard]] uint32_t mostForRefill(const ChainOffer& offer, const ChainTarget& source);

	/// Does he turn from `kept`, the source he is on his way to, to `other`: only when that can give him something and its trip
	/// costs less by more than the in-progress margin.
	[[nodiscard]] bool
	turnsFor(const ChainDecision& decision, const ChainOffer& offer, const queries::QueryCandidate& kept, const queries::QueryCandidate& other);

	/// A craft's option (WorkChains::crafts) for `goal`, read from its station as it stands: no row for a station that is
	/// no working station or has no job of a known recipe; a NoSource row (`unexplored`) while the room to stand at it is
	/// on ground nobody has seen, or (`awaiting`) while its store lacks an input of the job, the inputs summed; else the
	/// option, offered through the chain.
	void offerCraft(const ChainDecision& decision, ChainOffer&& offer, EvaluatedOption& option, const GoalTask& goal, struct DecisionTrace& trace);

	/// What a craft's row reads of its station: no craft, the room to stand at it unexplored, waiting on its job's
	/// inputs, or ready; and where it stands.
	struct CraftStationReading {
		enum class State : uint8_t { NoCraft, Unexplored, Awaiting, Ready };
		State			  state = State::NoCraft;
		world::WorldPoint position;
	};
	/// The station's reading, worked out the first time a colonist asks in an update (m_craftStations).
	const CraftStationReading& craftStationReading(EntityID station, world::WorldPoint goalPosition);

	/// Units of `item` one take for work lifts (pickupUnitsThatFit), judged with everything of his on him
	/// (ChainDecision::forWork).
	[[nodiscard]] uint32_t liftForWork(const ChainDecision& decision, uint32_t item);

	/// Whether he remembers a pile of `item` that work may take: a carryable item, something of it remembered as carryable.
	[[nodiscard]] bool knowsPileOf(const ChainDecision& decision, uint32_t item);
	/// The same of a pile `offer` may take from, where its sources are to lie near.
	[[nodiscard]] bool knowsPileFor(const ChainDecision& decision, const ChainOffer& offer);

	/// `option` as one he has no room for: it names no source and no holder.
	static void showNoRoom(EvaluatedOption& option);

	/// Whether `offer` brings what a minimum still lacks beyond the load he has in hand for that storage container. Work he set
	/// out on with none keeps this though others cover the rest meanwhile.
	[[nodiscard]] static bool fillsShortage(const ChainOffer& offer);

	/// Size `option`, work into storage whose source is found, and set what its score reads of it. He may have no room for it now:
	/// it is scored all the same, as he may bring in what he holds to go for it (weighTopUps). False when its source has nothing
	/// for the storage container.
	[[nodiscard]] bool settleStocking(
		const ChainDecision& decision, uint32_t containerRoom, uint32_t underWay, EvaluatedOption& option, ChainOffer& offer
	);

	/// What a storage container asks for of an item, net of what others bring: a fill of its shortage, and storing at its level
	/// for whatever else it has room for.
	struct StorageRequest {
		uint64_t		  root = 0;
		EntityID		  container = kInvalidEntity;
		world::WorldPoint at;
		float			  levelPoints = 0.0F;
		float			  fillPoints = 0.0F;
		uint32_t		  shortage = 0;
		uint32_t		  room = 0;
		bool			  names = false; ///< its rules name the item, so stored goods go there for storing alone (mayPull)
	};
	/// What each storage container of `roots` a decision would offer him to carry `item` in to asks for, its level read from
	/// `needs`, or from the world with none. `hasWay` is the decision's own test of a way there (chainRouteEnd, or hasWayTo
	/// outside one).
	[[nodiscard]] std::vector<StorageRequest> storageRequests(
		EntityID									   colonist,
		uint32_t									   item,
		std::span<const GoalTask* const>			   roots,
		StorageContainerRoomCache&					   rooms,
		RemainingNeedCache*							   needs,
		const std::function<bool(const ChainTarget&)>& hasWay
	) const;
	/// The same for the storage containers near him, once a decision for each item.
	[[nodiscard]] const std::vector<StorageRequest>& requestsNow(const ChainDecision& decision, uint32_t item);

	/// What a load brought for a storage container's minimum holds past it, where he stands with it.
	struct Rest {
		world::WorldPoint at;
		EntityID		  pulledFrom = kInvalidEntity; ///< it never goes back there
		bool			  wasStored = false;
	};
	/// How many units the requests scoring better than storing `rest` in `here`'s, at its level and with no walk, take between
	/// them. The terms are populatePriorityBonuses's for a carry-in: one added there that differs between storage containers
	/// is added here.
	[[nodiscard]] static uint32_t unitsElsewhere(std::span<const StorageRequest> requests, const StorageRequest& here, const Rest& rest);

	/// The pile of `item` lying `at`; null for none.
	[[nodiscard]] const struct ResourceStack* pileAt(uint32_t item, world::WorldPoint at) const;
	/// What the piles of an item he remembers could add to a score: the game hours the longest there has waited, and the
	/// storage containers they were cut for.
	struct PilesKnown {
		struct BoundPile {
			EntityID container = kInvalidEntity;
			PlaceKey key;
			float	 meters = 0.0F;
		};
		uint32_t			   item = 0;
		double				   longestWait = 0.0;
		std::vector<BoundPile> bound;
		std::vector<PlaceKey>  awaited; // isAwaitedInStorage, in order

		/// The pile nearest him of those cut for `container`, less those all spoken for or with no way to.
		[[nodiscard]] std::optional<PlaceKey> nearestFor(EntityID container) const;
	};
	/// Worked out once a decision for each item.
	[[nodiscard]] const PilesKnown& pilesKnown(const ChainDecision& decision, uint32_t item);

	/// Work into storage he has no room for but could go for once what he holds is in (roomIfHisTripEnds). It is shown as no
	/// room, and its source is asked for only once it could change what he does (unaskedMostFirst).
	struct AwaitingRoom {
		uint16_t chainOffer = 0;
		/// What its offer was made with, which sizes it once its source is found.
		uint32_t containerRoom = 0;
		uint32_t underWay = 0;
		/// The most it could score (mostWithRoom), once worked out.
		std::optional<float> most;
		/// Its row, once its source has been asked for.
		std::optional<EvaluatedOption> found;
	};
	/// The one `option` is; null for any other option.
	[[nodiscard]] AwaitingRoom* awaitingRoomOf(const EvaluatedOption& option);
	/// Ask for the source of `awaiting`, and score `option`, its row, from there. workOnceDelivered then reads it as any other.
	void findSourceOf(const ChainDecision& decision, AwaitingRoom& awaiting, EvaluatedOption& option);
	/// The most `awaiting`, whose row is `option`, could score wherever its source lies: scored as any option is, with all
	/// that goes by the source at its best.
	[[nodiscard]] float mostWithRoom(const ChainDecision& decision, AwaitingRoom& awaiting, const EvaluatedOption& option);

	/// Work of awaitingRoom not asked about yet: its row by its place in the options, and that row at the most it could score.
	struct Unasked {
		std::size_t		at = 0;
		EvaluatedOption atMost;
	};
	/// Those on `tier` that at their most beat `toBeat`, or all with none to beat; the most promising first, so past one that is
	/// beaten every other is too.
	[[nodiscard]] std::vector<Unasked> unaskedMostFirst(
		const ChainDecision& decision, const std::vector<struct EvaluatedOption>& options, uint8_t tier, const struct EvaluatedOption* toBeat
	);

	/// A work option's planned amount and a cut's expected yield, from its source; NoRoom at zero. `containerRoom` is a
	/// storage root's room net of others' inbound, unbounded toward any other root.
	void sizeWorkOption(const ChainDecision& decision, uint32_t item, uint32_t containerRoom, EvaluatedOption& option, ChainOffer& offer);

	/// File `offer` as the decision's next chain offer, and link `option`, its trace row, to it.
	void fileChainOffer(ChainOffer&& offer, EvaluatedOption& option, uint64_t stableKey);

	/// File `offer` as the decision's next chain offer, `option` its trace row with its first target resolved.
	void offerChain(
		const ChainDecision& decision, ChainOffer&& offer, EvaluatedOption option, uint64_t stableKey, struct DecisionTrace& trace
	);

	/// The units of seed `offer` brings for the strip it goes to: none when he has what he came with or sows on credit.
	[[nodiscard]] uint32_t seedToBring(const ChainDecision& decision, const ChainOffer& offer, const fields::StripKey& key) const;

	/// The place an idle row with `about` has him idle about (LastPlaces::idle), before its own query reads it: the one he
	/// has while its hours last, else one drawn afresh, else, with nothing to draw, where he fell idle.
	void settleIdlePlace(const ChainDecision& decision, ChainOffer& offer, const EvaluatedOption& option);

	/// Resolve `offer`'s first target (the first `go` it reaches, through unmet `have` steps and `run` steps) into
	/// `option` and `offer`: its status, target, distance, and Reserved holder. A need option asks a nearest-of round of
	/// that `go`'s query, widened as the creature's rounds of the query have been (SourceReachMemo::queryRoundWidening); any
	/// other asks one target.
	void resolveChainTarget(const ChainDecision& decision, ChainOffer& offer, EvaluatedOption& option);

	/// What a need's or an idle row's `option` reads once its target is resolved, from what the resolution reached
	/// (ChainOffer::takes): no room for a cut that is not a meal, where a need's option takes what it uses from
	/// (EvaluatedOption::fromWhere), and an idle row's own text for its status.
	void settleChainOption(const ChainDecision& decision, const ChainOffer& offer, EvaluatedOption& option);

	/// Run `query` for `offer` as its step reads claims (`kinds`), keeping `alternates` ranked survivors and asking `keep`
	/// (a thing or a storage container) or `keepSpot` (the goal's spot he holds) first; the colony's storage containers
	/// listed only when the query reads them. With `keepWorthSeconds` another thing wins over the one kept by beating it by
	/// more than that much trip. A step that takes a meal wants one sized to `mealShortfall`. A work entry's
	/// source query is gated on what each definition its take cuts asks (the tool, held or to be got, and the room its cut
	/// needs), and notes
	/// on `offer` a definition gated for want of room (ChainOffer::carryGated, ChainOffer::containerGated).
	[[nodiscard]] queries::QueryResult askChainQuery(
		const ChainDecision& decision, ChainOffer& offer, const EvaluatedOption& option, assets::EntryHandle<assets::QueryEntry> query,
			uint8_t									kinds,
			std::size_t								alternates,
			std::optional<PlaceKey>					keep,
			std::optional<uint16_t>					keepSpot,
			std::optional<float>					mealShortfall,
			float									keepWorthSeconds = 0.0F
	);

	/// The world a query of `decision` reads, its storage containers left for the caller to list.
	[[nodiscard]] queries::QueryWorld queryWorldOf(const ChainDecision& decision);

	/// Where a route to `target` ends for the deciding creature, none under a verdict or with no known way.
	[[nodiscard]] std::optional<world::WorldPoint> chainRouteEnd(const ChainDecision& decision, const ChainTarget& target);
	/// Whether chainRouteEnd, having found none, is sure of it. It isn't while the route that would prove a way is out, nor
	/// when he or the ground there is off the mesh (isRouteEndUnknown): then it is none for now.
	[[nodiscard]] bool knowsNoWay(const ChainDecision& decision, const ChainTarget& target);

	/// Start the selected chain option: ActionSystem::startChain with the option's targets, goal, and rung, its suspended
	/// records kept for a need, or for the storage container it goes to (loadGoesTo), or abandoned, the task filed with the claim index, and its route asked. A chain that does
	/// not start, or finished at once, leaves no task, and the next decision waits for the interval; one that does not
	/// start is refused on its first target (chainRefusals). A gathering leg runs on with `handedCargo`, the cargo the task
	/// before it hands on (nextGatheringLeg), or takes on a chain's suspended record of the same goods (a cut or the
	/// carry-in), and a carry-in of a gathering is a chosen delivery of the whole load. `draws` is the decision's (ChainDecision::draws).
	void startChainOption(
		EntityID entity, Task& task, struct MovementTarget& movementTarget, const EvaluatedOption& selected, world::WorldPoint position,
		struct Memory& memory, const std::optional<SuspendedWork>& handedCargo, foundation::Pcg32& draws
	);

	/// Take the holder's claims on `taken`'s target off his task and the index, mark his task bumped by `bumper`, and ask
	/// his decision at once, which ends the task through the switch path (Bumping.cpp).
	void bumpHolder(const ClaimHolder& holder, const Claim& taken, EntityID bumper);

	/// The cargo `task` hands to `selected` when it is the next leg of the same gathering: a cut, a pile pickup toward the
	/// root he gathers for, or the carry-in, for the root and item the task carries goods toward.
	[[nodiscard]] std::optional<SuspendedWork> nextGatheringLeg(const EvaluatedOption& selected, const Task& task) const;

	/// `option`, of this decision, carries goods of `item` the colonist holds in: a work chain whose source is what he
	/// carries.
	[[nodiscard]] bool carriesIn(const EvaluatedOption& option, uint32_t item) const;

	/// `option` can be taken, and brings goods of `item` he holds to a storage container.
	[[nodiscard]] bool bringsToStorage(const EvaluatedOption& option, uint32_t item) const;

	/// The root a carry-in `option` (carriesIn) of this decision delivers toward.
	[[nodiscard]] uint64_t carryInRoot(const EvaluatedOption& option) const;

	/// Each gathering option of this decision's work, from `firstOffer` on, takes its rank (gatheringRank) as the
	/// colonist's task stands toward its root and item. Of the cut, the loose pile, and the stored goods he could take
	/// for one root and item, or for any of what a category short of its minimum would take, the one whose trip costs
	/// him least a unit, less what a player's mark and the player's priority for the work are worth over the largest of
	/// those trips (queries::weighedCostPerUnit), goes before the others. While he gathers it tops his trip up, unless
	/// coming back for more once his goods are in would take him less. So does one for goods of another kind for the storage
	/// container his load goes to, if he can carry all it gives him; else it is weighed as work for after (weighTopUps).
	void rankGatheringLegs(const ChainDecision& decision, std::size_t firstOffer, struct DecisionTrace& trace);

	/// A refill, which fills a storage container short of its minimum, goes up to committed_work where it would win over the
	/// best tilling, sowing, building, or marked work on offer, its shortage counted as
	/// PriorityConfig::calculateRefillAgainstWork has it. One he has no room for goes up with the carry-in that makes room for it,
	/// where it would go before those he has room for. The score it is then picked by is unchanged, so refills rank among themselves as ever. One he is
	/// bringing goods in for goes up too. Work for a craft on offer or a crate in his hands
	/// keeps them all down, and the fetch of an item for a site, or of seed for a strip, those of that item.
	void weighRefillsAgainstWork(const ChainDecision& decision, std::vector<struct EvaluatedOption>& options);

	/// Score every option of this decision (rankChainOption), weigh the refills against other work (weighRefillsAgainstWork),
	/// then rank what goes before the score: what goes first (EvaluatedOption::leadRank), and what a gathering toward storage
	/// does next (weighTopUps).
	void scoreOptions(const ChainDecision& decision, std::vector<struct EvaluatedOption>& options);

	/// With goods in hand for storage, the best source he would add more from, of any kind, is weighed by its score against every
	/// other option he could do on its rung, carry-ins aside. Where another wins, or none is worth adding from, he brings in what he holds,
	/// to the best storage container that takes it, or to the one whose minimum he gathered it for while that is short, and his
	/// next decision takes the other: he never puts goods down to go sooner. Gathering for a craft or a build site is left as it is.
	void weighTopUps(const ChainDecision& decision, std::vector<struct EvaluatedOption>& options);

	/// The work `option` stands for once the colonist has put down his load, which `delivered` is one kind of: work of this decision for
	/// which he has the source, the way, and then the room. None for any other option, or when what others go for next
	/// (DecisionTrace::next) leaves none of it for him: no goods at its source, for a refill at any source he knows, or no room,
	/// or, for a refill, no shortage.
	[[nodiscard]] std::optional<DecisionTrace::NextWork>
	workOnceDelivered(const ChainDecision& decision, const EvaluatedOption& option, uint32_t delivered);

	/// The units of `item` he could lift once he has put down his load, which `delivered` is one kind of.
	[[nodiscard]] uint32_t liftOnceDelivered(const ChainDecision& decision, uint32_t delivered, uint32_t item);

	/// What he carries once he has put down his load, which `delivered` is one kind of, and its cargo mass. Goods whose claims
	/// have ended are a load of their own.
	struct LeftOnceDelivered {
		uint32_t  delivered = 0;
		Inventory carried;
		float	  cargoKg = 0.0F;
	};
	/// Worked out once a decision for each `delivered`; good until the next is asked for.
	[[nodiscard]] const LeftOnceDelivered& leftOnceDelivered(const ChainDecision& decision, uint32_t delivered);

	/// For `item` toward the storage container of `root`, which he has no room for now: what he could lift of it with the goods
	/// he holds for storage brought in. 0 unless his trip could end for it: he still has room for more goods, he is
	/// bringing them in to go for this next, or it `refills` and he is at other work, which he may leave for it (weighRefillsAgainstWork).
	[[nodiscard]] uint32_t roomIfHisTripEnds(const ChainDecision& decision, const GoalTask& root, uint32_t item, bool refills);

	/// Note in `trace`, its selection made, the work he goes for after the carry-in into storage he selected.
	void noteNextWork(const ChainDecision& decision, struct DecisionTrace& trace);

	/// What every other colonist goes for next, read from their traces once a decision.
	[[nodiscard]] const std::vector<DecisionTrace::NextWork>& nextOfOthers(EntityID colonist);

	/// A haul into storage of the very tool a cut offered him would fetch comes after that cut: the tool goes with him to the
	/// work, not off to a storage container he would take it out of again. One the player puts before the cut, by his numbers
	/// for the two, keeps its place.
	void rankToolHauls(const ChainDecision& decision, std::size_t firstOffer, struct DecisionTrace& trace) const;

	/// Read what he has gathered for storage (GatheredLoad) from the task.
	void readGathered(const Task& task);
	/// He gathers for `offer`'s storage container: goods of its kind or of any other.
	[[nodiscard]] bool addsToLoad(const ChainOffer& offer) const { return gathered.root != 0 && gathered.root == offer.goal.rootGoalId; }
	/// How much of a hurry he is in to bring his load in rather than add `item` to it: the largest share of a minimum missing
	/// without it, 0 while the storage container is short of any of it beyond what he brings.
	[[nodiscard]] float coveredShare(const ChainDecision& decision, const GoalTask& root, uint32_t item);

	/// What a unit of `item` would cost him were he to walk in what he carries toward `root` and come back empty-handed to
	/// the cheapest source this decision has seen, the ones his hands are too full for now included. One that adds too much to
	/// his walk in to join the load (joinsLoad) is not counted, or a far one would keep him from adding what lies near.
	[[nodiscard]] float returnTripPerUnit(
		const ChainDecision& decision, uint64_t root, uint32_t item, std::size_t firstOffer, const struct DecisionTrace& trace
	);

	/// Count `source`, which `offer`'s source query ranked, among those he could come back for; nothing while he does not
	/// gather for the offer's root, or for a source that adds too much to join his load.
	void noteReturnTrip(const ChainDecision& decision, const ChainOffer& offer, const queries::QueryCandidate& source);

	/// What the player's priority for `row`, the row of `offer`, is worth in score points. Fetching the goods he is already on
	/// his way to get, for the same goal, counts for no better a number than the fetch he is on, unless the player has just
	/// forbidden that. For a decision with priorities.
	[[nodiscard]] static float
	priorityPointsOf(const ChainDecision& decision, const ChainOffer& offer, assets::EntryHandle<assets::WorkRow> row);

	/// The trip for `source`, which `offer`'s source query ranked, favored by what the player's priority for the work is
	/// worth in walking beside what the query favors it by (a mark); none for a source no trip was worked out for.
	[[nodiscard]] std::optional<queries::SupplyTrip>
	tripFor(const ChainDecision& decision, const ChainOffer& offer, const queries::QueryCandidate& source) const;

	/// The metres of the distance factor `points` of score are worth: what a priority or a margin is worth in walking.
	[[nodiscard]] static float metersWorth(float points);
	/// The seconds of trip a pile cut for the minimum it fills is worth, once, however little of it there is.
	[[nodiscard]] static float boundGoodsSeconds(const ChainDecision& decision);
	/// The same where `source` is such a pile for `offer`, 0 for any other.
	[[nodiscard]] float boundPileSeconds(const ChainDecision& decision, const ChainOffer& offer, const queries::QueryCandidate& source) const;

	/// How many metres nearer another source must be to take him off the one he is on.
	[[nodiscard]] static float keepMarginMeters();

	/// A need's chain that finished as it started leaves a need it serves unmet: warn once per creature and chain.
	void warnIfFinishedUnmet(EntityID entity, const ChainOffer& offer);

	/// The leg of a gathering the work entry at `workIndex` makes toward `root` (WorkChains::gatheringLeg): none for a
	/// withdraw toward a storage container.
	[[nodiscard]] std::optional<GatheringLeg> gatheringLegToward(std::size_t workIndex, const GoalTask* root) const;
	/// The work entry at `workIndex` takes goods out of a storage container for another, `root`'s.
	[[nodiscard]] bool pullsToward(std::size_t workIndex, const GoalTask* root) const;

	/// The first action `option`, a chain option, performs needs free hands (its hands key, for `entity`). So does a search:
	/// nobody lugs a load about for the hours it may last.
	[[nodiscard]] bool needsFreeHands(EntityID entity, const EvaluatedOption& option);

	/// A chain task's route reached the choice at `index` of those it was asked for: the step's target moves there, and its
	/// claims with it, but for another place at the one site he delivers to, whose claims stay on the site. False when they
	/// cannot. A meal is sized again for the needs at that moment and the choice's own item.
	bool moveChainTarget(EntityID entity, Task& task, std::uint8_t index);

	/// The points of need a meal in the need chain `chain` is sized to: what its need is short of the bound of the eating
	/// the chain does (assets::mealFill).
	[[nodiscard]] float mealShortfallOf(const NeedsComponent& needs, assets::EntryHandle<assets::ChainEntry> chain) const;

	/// The chain task is at a `go` whose acting `do` takes a meal.
	[[nodiscard]] bool walksToMeal(const Task& task) const;

	/// The decision kept `task`, which `offer` matches: a meal it walks to is sized again to the needs it serves, and its
	/// share of a pile or storage container follows.
	void resizeMeal(EntityID entity, Task& task, const ChainOffer& offer);

	const assets::EntryLibrary*		 library = nullptr;
	queries::QueryEvaluator*		 evaluator = nullptr;
	const conditions::RowConditions* rowConditions = nullptr;
	const conditions::ConditionVocabulary* clothesVocabulary = nullptr;
	const outfits::OutfitWeights*	 clothesWeights = nullptr;
	/// The library offers some chain: a creature's need or idle row names one, or a work entry exists.
	bool offersChains = false;
	/// Some creature includes a low-mood behavior, so the roll runs; with none it costs an update this one test.
	bool rollsEpisodes = false;
	/// What a roll weighed: each behavior that took part with its drawn target and weight; reused across colonists.
	struct LowMoodCandidate {
		assets::EntryHandle<assets::BehaviorEntry> behavior;
		ChainTarget								   target;
		double									   weight = 0.0;
	};
	std::vector<LowMoodCandidate> lowMoodCandidates;
	/// A holder one claim of a bumping selection may bump, and the units his claim holds there; reused across selections.
	struct BumpCandidate {
		ClaimHolder holder;
		uint32_t	quantity = 0;
	};
	std::vector<BumpCandidate> bumpCandidates;
	/// The missing mood config has been reported, so it is reported once.
	bool reportedNoEpisodeTuning = false;
	/// Some work entry is a leg of a gathering (WorkChains::gatheringLeg), so a decision ranks the legs.
	bool gathersAny = false;
	/// What the others go for next (nextOfOthers); none until this decision asks.
	std::optional<std::vector<DecisionTrace::NextWork>> othersNext;
	/// The kinds of goods the deciding colonist has gathered for the storage root of his load; none once he has chosen to walk them
	/// in, and none for pulled goods, which nothing joins.
	struct GatheredLoad {
		uint64_t			  root = 0;
		std::vector<uint32_t> kinds;
	};
	GatheredLoad gathered;
	/// Where the deciding colonist's goods for storage go; none unless he holds some and could bring them in now.
	std::optional<LoadWalk> loadWalk;
	/// The work entry that carries in what he holds (`source="carried"`), whose rows say what he may carry.
	assets::EntryHandle<assets::WorkEntry> carryIn;
	/// The deciding colonist's chains its seeking needs name, with the needs naming each; reused across colonists.
	std::vector<NamedChain> namedChains;
	/// The deciding colonist's slot for each of its creature's need chain rows, kNoNeedSlot for a need it lacks; reused.
	std::vector<uint8_t> needChainSlots;
	/// The level below which he goes to meet that need by each of those rows (rowSeekLevel, and asleep never above the need's
	/// own seek level); reused.
	std::vector<float> needChainLevels;
	/// The wired library's need ids in each colonist's need list.
	NeedSlots chainNeedSlots;
	/// Every need some creature's chains meet, by its id in the wired library: one of these crossing into critical
	/// decides at once, whichever creature's chains meet it.
	std::vector<assets::NeedId> chainedNeedIds;
	std::vector<CreatureChains> creatureChains;
	std::vector<WorkChains>		workChains;
	/// This decision's chain options, by EvaluatedOption::chainOffer; reused across colonists.
	std::vector<ChainOffer> chainOffers;
	/// The options reconsiderOnArrival ranks; reused across colonists, and never the creature's own trace.
	DecisionTrace arrivalOptions;
	/// This decision's work awaiting room, each named by its offer (ChainOffer::awaitingRoomAt); reused across colonists.
	std::vector<AwaitingRoom> awaitingRoom;
	/// What requestsNow has worked out this decision; reused across colonists.
	struct RequestsRead {
		uint32_t					item = 0;
		std::vector<StorageRequest> requests;
	};
	std::vector<RequestsRead> requestsRead;
	/// What pilesKnown has worked out this decision; reused across colonists.
	std::vector<PilesKnown> knownPiles;
	/// What leftOnceDelivered has worked out this decision; reused across colonists.
	std::vector<LeftOnceDelivered> leftAfterDeliveries;
	/// What the deciding colonist's own state says of an item, whichever root it is for, each part once it is asked for:
	/// neither what he carries, nor his task, nor what he knows changes while he decides. Reused across colonists.
	struct ItemReading {
		uint32_t				item = 0;
		std::optional<uint32_t> lift;	   // liftForWork
		std::optional<uint32_t> held;	   // sharedQuantity on him
		std::optional<uint32_t> roomLater; // roomIfHisTripEnds, but toward the root he goes for next
		std::optional<bool>		knowsPile; // knowsPileOf
	};
	std::vector<ItemReading> itemReadings;
	/// This decision's reading of `item`; good until another item's is asked for.
	[[nodiscard]] ItemReading& readingOf(uint32_t item);
	/// The arbitration key of a chain option `currentTask`'s creature is offered, as the decision sets it.
	void rankChainOption(EvaluatedOption& option, const Task& currentTask);
	/// The same for one whose offer is among `offers`.
	void scoreOption(EvaluatedOption& option, const Task& currentTask, std::span<const ChainOffer> offers);
	/// The goals within kWorkDistanceLimitMeters of him but the marks', and those of the work he runs, in id order, found once
	/// a decision; reused across colonists.
	std::vector<uint64_t> nearGoals;
	/// The storage containers' own goals among nearGoals, less those with nowhere to stand; found with them.
	std::vector<uint64_t> storageRoots;
	/// A work entry's goals, in id order; reused across colonists.
	std::vector<uint64_t> goalOrder;
	/// The items a work entry is offered for toward one goal (collectWorkItems); reused across goals.
	std::vector<uint32_t> workItems;
	/// The tools the deciding colonist's work has looked for (lookForTool); reused across colonists.
	std::vector<ToolToGet> toolsToGet;
	std::vector<ToolLook> toolsLooked;
	std::vector<ToolChoice> toolChoices;
	/// The groups of marks he could take one of (readMarkGroups), what its mark bonus and the player's priority for each
	/// add, and the tool he goes for first, by its place in toolsToGet; reused across work entries.
	struct TakenMarkGroup {
		MarkedPlaceGroup		   group;
		float					   markBonus = 0.0F;
		float					   priority = 0.0F;
		std::optional<std::size_t> tool;

		friend bool operator==(const TakenMarkGroup&, const TakenMarkGroup&) = default;
	};
	std::vector<TakenMarkGroup> markGroups;
#ifdef DEVELOPMENT_BUILD
	/// Marks offerMarkedWork's walks have read since construction; tests read it to show how far a walk goes.
	uint64_t marksRead = 0;
#endif
	/// Into workItems, the items work is offered for toward `goal`: for a carry-in (`carriesIn`), each item he carries;
	/// else each item it names once, and toward a storage container with a category rule, each item of the category he
	/// remembers (a pickup).
	void collectWorkItems(const ChainDecision& decision, const WorkChains& resolved, bool carriesIn, const GoalTask& goal);
	/// A chain option a creature could not start, refused on its first target for kChainRefusalTicks AI updates. Read
	/// only by chain options: why a start fails (a claim on another step, a step with no target) need not be about that
	/// target, so it is no route verdict, and queries never read it. A place target is
	/// refused whatever the place, since a drawn place (`place="around"`) is another point at every decision.
	struct ChainRefusal {
		EntityID		  creature = kInvalidEntity;
		uint32_t		  chain = 0;
		uint64_t		  goalId = 0;
		ChainTarget::Kind kind = ChainTarget::Kind::None;
			RefusedTarget	  target;
		uint64_t		  until = 0;
	};
	std::vector<ChainRefusal> chainRefusals;
	/// How long a refusal lasts, in AI updates (m_tick), not seconds.
	static constexpr uint64_t kChainRefusalTicks = ticks::updatesFor(5.0);
	/// GoalTaskRegistry::removals and clears when the evaluator last dropped what it kept for goals gone.
	uint64_t goalRemovalsSeen = 0;
	uint64_t goalClearsSeen = 0;
	/// The (creature, chain) pairs already warned of a chain that finished as it started with its need unmet.
	std::vector<std::pair<std::string_view, uint32_t>> warnedFinishedUnmet;
	/// The storage containers the colony knows, and what they were listed from: listed again only when one of these has
	/// moved. A storage container written in place (storageChanged), a storage container's components added or removed,
	/// its room to stand worked out again, an asset reload, any memory of a storage container gained or lost
	/// (Memory::storageChanges), a Memory or a colony membership added or removed, or a thing given to somebody or shared
	/// again. Each is one compare, so a read with
	/// nothing changed costs no walk.
	struct StorageContainerListInputs {
		uint64_t storage = 0;
		uint64_t configurations = 0;
		uint64_t inventories = 0;
		uint64_t packaged = 0;
		uint64_t placedItems = 0;
		uint64_t registry = 0;
		uint64_t memoriesOfStorageContainers = 0;
		uint64_t memories = 0;
		uint64_t members = 0;
		uint64_t owners = 0;
	};
	/// Records the inputs as they stand now in knownStorageContainersFrom; true when the list was built from these same
	/// ones.
	[[nodiscard]] bool storageContainersCurrent();
	std::vector<queries::KnownStorageContainer> knownStorageContainers;
	uint64_t					   knownStorageContainersStamp = 0;
	bool						   knownStorageContainersBuilt = false;
	StorageContainerListInputs	   knownStorageContainersFrom;
	/// knownStorageContainers with each one's quantity above the minimum its own rules set for the item, those with none
	/// above it and somebody's own left out (storageContainersFor); listed again whenever knownStorageContainers is.
	std::vector<queries::KnownStorageContainer> storageAboveMinimum;
	uint64_t									storageAboveMinimumStamp = 0;
	bool										storageAboveMinimumBuilt = false;
	uint64_t					   storageRevision = 0;
	/// Its own memo of which storage containers the colony knows, worked out afresh for each listing, so a listing made
	/// after a member remembered more since the update began reads what he remembers now.
	ColonyStorageKnowledge storageContainerKnowledge;
#ifdef DEVELOPMENT_BUILD
	/// Times the storage container list was built since construction; tests read it to show it is built only after a
	/// change.
	uint64_t storageContainerListBuilds = 0;
#endif

	const assets::AssetRegistry& m_registry;
	/// The recipes a craft's station's current job is read against.
	const assets::RecipeRegistry& m_recipeRegistry;

	const world::globe::GroundKeeper* ground = nullptr;

	/// NavigationSystem for navmesh path queries (null only in headless tests: direct movement)
	NavigationSystem* m_navSystem = nullptr;

	/// Foundation outlines for the lone builder spot rule (null in tests that have none)
	const construction::ConstructionWorld* m_constructionWorld = nullptr;

	mutable DeliveryReach sitesReached;

	/// Colonists already warned about for lacking DecisionTrace or SourceReachMemo, so each is warned once
	std::unordered_set<EntityID> warnedMissingDecisionComponents;

#ifdef DEVELOPMENT_BUILD
	/// Candidates a need chain's query has visited since construction. Tests read it to show a need looks at the
	/// nearest few, not the size of the memory.
	uint64_t needSourceVisits = 0;
#endif

	/// Where a route from the deciding colonist to each target asked about in this decision ends (nullopt:
	/// no known way), so no target is tested twice in one decision. Reused across colonists.
	queries::RouteEnds m_routeEnds;

	/// Where builders stand to work each goal's spots and a wall's sides, shared by every colonist deciding in an update.
	queries::BuilderStands builderStands;

	/// Every root's remaining need, worked out at most once per (root, item, basis) per update
	RemainingNeedCache m_needs;

	/// Each storage container's room per item, read from the world at most once per update
	StorageContainerRoomCache m_storageContainerRooms;

	/// Each station's craft reading this update, read once whichever colonist asks first; cleared as each update starts.
	std::vector<std::pair<EntityID, CraftStationReading>> m_craftStations;

	/// The return trips to the sources the deciding colonist has seen for the roots and items he gathers for
	/// (noteReturnTrip), reused across colonists.
	struct ReturnTrip {
		uint64_t			root = 0;
		uint32_t			item = 0;
		queries::SupplyTrip trip;
	};
	std::vector<ReturnTrip> returnTrips;

	/// The deciding colonist's shortfalls (cutShortfallOf), and the piles one has been counted from; reused across colonists.
	std::vector<CutShortfall>	 cutShortfalls;
	std::unordered_set<PlaceKey> countedPiles;
	/// What came of looking for a cutter's own way to a pile, and at which count of them all.
	struct OwnWayAsked {
		bool		  hadWay = false;
		std::uint64_t count = 0; // 0 for never
	};
	static constexpr std::size_t kOwnWaySteps = 2000; // for all the piles of one count
	/// By cutter and item, of the piles her last count had to look for. It tells only which she asks about first.
	std::map<std::pair<EntityID, uint32_t>, std::unordered_map<PlaceKey, OwnWayAsked>> ownWaysAsked;
	std::uint64_t ownWayCounts = 0;
	/// Whoever could fetch `fetchedItem` (findFetchers), 0 before the decision asks.
	std::vector<Fetcher> fetchers;
	uint32_t			 fetchedItem = 0;
#ifdef DEVELOPMENT_BUILD
	/// Shortfalls worked out since construction; tests read it to show each is worked out once a decision.
	uint64_t cutShortfallsCounted = 0;
	/// Storage containers storageRequests has read since construction; tests read it to show each is read once a decision for
	/// an item, and nothing but storage containers.
	mutable uint64_t storageRequestsRead = 0;
#endif

	/// The cuts, piles, and stored goods the deciding colonist could take, as rankGatheringLegs orders them: by
	/// `weighedPerUnit` (queries::weighedCostPerUnit), `secondsPerUnit` being what one takes him
	/// (queries::tripCostPerUnit). `option` is each one's place in the trace. Reused across colonists.
	struct SupplyLeg {
		uint64_t			root = 0;
		uint32_t			item = 0;
		queries::SupplyTrip trip;
		float				secondsPerUnit = 0.0F;
		float				weighedPerUnit = 0.0F;
		bool				joins = true; // the goods in hand (queries::joinsLoad); any does with none
		bool				cuts = false;
		std::size_t			option = 0;
	};
	std::vector<SupplyLeg> supplyLegs;

	/// ActionSystem's piles by world key, for a remembered pile's live count; read once per update,
	/// null in a world without an ActionSystem (a pile's count is then unknown)
	const LoosePileIndex* m_loosePiles = nullptr;
	const CutWork*		  cutWork = nullptr;

	/// Every task's claims: built when first read after an update begins (ensureClaimIndex), then appended to by
	/// each acceptance.
	ClaimIndex m_claims;
	bool	   m_claimsBuilt = false;
	std::vector<HeldJob> heldJobs;
#ifdef DEVELOPMENT_BUILD
	/// The validator's fresh rebuild, kept so it reuses its storage.
	ClaimIndex m_claimsCheck;
#endif

	/// The ladder positions of the rungs options are ranked on, read from PriorityConfig at each update
	assets::DecisionRungs m_rungs;

	/// How often somebody walking to what he chose, in an episode, or with nothing to do decides again, in updates
	static constexpr std::uint32_t kReEvalInterval = ticks::updatesFor(0.5);

	/// How often somebody who strolls or idles looks for better work (Task::updatesSinceDecision), and
	/// the least time between decisions for new work while he acts
	static constexpr std::uint32_t kLookUpdates = ticks::updatesFor(1.0);

	/// workPrioritiesRevision as this update began
	std::uint64_t workTableRevision = 0;

	/// How often a wild animal re-evaluates: it has no work to be pulled onto, so it can wait.
	static constexpr std::uint32_t kWildReEvalInterval = ticks::updatesFor(4.0);

	/// The play this system was updated with. Regrowth waits, and how long a pile has lain, run on
	/// TimeSystem::simulationSeconds instead, the clock both are stamped on.
	ticks::Clock decisionClock;

	/// AI updates run, the clock verdicts age on (SourceReachMemo::kVerdictMinTicks)
	std::uint64_t m_tick = 0;
	std::optional<FieldLook> lookUnderWay;
	std::size_t				 lookStepsAnUpdate = kLookStepsAnUpdate;

	/// The number of the last route to land (NavPath::routeNumber)
	std::uint64_t m_routesLanded = 0;

	DecisionCounts counts;

	/// The episodes' target names (keepTargetName): a deque, so a name never moves once kept.
	std::deque<std::string> episodeTargetNames;

	/// Callback for dropping items on the ground (when chain is interrupted)
	DropResourceCallback onDropResource = nullptr;

	/// Told of a colonist an episode took from direct control
	ControlTakenCallback onControlTaken = nullptr;

	/// Callback placing a set-down packaged item on valid ground
	SetDownSpotCallback onSetDownSpot = nullptr;

	/// Callback asking the world when a remembered harvestable is ready to give again
	SourceRegrowthCallback onSourceRegrowth = nullptr;

	/// What the deciding colonist's queries were told of a source's regrowth in this decision, so two queries over one
	/// bush (the need's and the idle row's) ask the world once, by the source's place key. Cleared with m_routeEnds.
	std::unordered_map<PlaceKey, std::optional<double>> regrowthAnswers;
	/// What canCut found he can't cut this decision, and with `clears` apart. Cleared with m_routeEnds.
	std::unordered_set<PlaceKey> cantCut;
	std::unordered_set<PlaceKey> cantClear;
	/// onSourceRegrowth through regrowthAnswers: what the decision's queries ask.
	queries::RegrowthQuery decisionRegrowth = [this](uint32_t defNameId, world::WorldPoint position, double now) {
		const auto [answer, asked] = regrowthAnswers.try_emplace(placeKey(position, defNameId));
		if (asked) {
			answer->second = onSourceRegrowth(defNameId, position, now);
		}
		return answer->second;
	};
};

} // namespace ecs
