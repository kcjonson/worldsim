#pragma once

// Action System for Colonist Need Fulfillment
// Processes colonists that have arrived at their task targets and performs
// the appropriate action (eating, drinking, sleeping, toilet).
// Actions have duration and apply effects when complete.
// See /docs/design/game-systems/colonists/needs.md for design details.

#include "../ActionEntries.h"
#include "../AnimalKey.h"
#include "../ChainEntries.h"
#include "../CutWork.h"
#include "../DropResourceCallback.h"
#include "../EntityID.h"
#include "../ISystem.h"
#include "../LoosePileIndex.h"
#include "../NeedLevels.h"
#include "../SetDownSpotCallback.h"
#include "../components/Action.h"
#include "../components/ChainProgress.h"
#include "../components/ResourceStack.h"
#include "../components/Task.h"

#include <queries/QueryEvaluator.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace construction {
	class ConstructionWorld;
	class WallClosure;
	using SegmentId = std::uint64_t;
} // namespace construction

namespace world::globe {
	class GroundKeeper;
}

namespace assets {
	struct RecipeDef;
} // namespace assets

namespace ecs {

class World;
class AIDecisionSystem;
struct Inventory;

enum class ActionMoment : uint8_t { Started, Finished };

/// A colonist started or finished an action. An action finishes only when its effect takes (an Eat whose
/// food is gone, a pickup from a source already taken, or a deposit the target refuses does not), an action
/// cut short never finishes, and one taking up work already begun (a build on a site with build work on it,
/// a teardown already under way, a craft batch with a unit made) does not start.
struct ActionEvent {
	EntityID colonist = kInvalidEntity;
	/// The action entry the action was built from, which a thought source names.
	assets::EntryHandle<assets::ActionEntry> action;
	ActionMoment							 moment = ActionMoment::Started;
	/// The AssetRegistry id of the kind of thing the action is about (the food eaten, the bed slept in,
	/// the item crafted, the plant harvested); 0 when it is about no thing, as a sleep on the ground is.
	uint32_t aboutDefinition = 0;
};

using ActionObserver = std::function<void(const ActionEvent& event)>;

/// What the chain runner reads beyond the action entries. Everything named must outlive the ActionSystem.
struct ChainWiring {
	const assets::EntryLibrary* library = nullptr;
	const ChainEntries*			chains = nullptr;
	/// The one query evaluator, shared with the decision, which a `go` step's query runs on.
	queries::QueryEvaluator* evaluator = nullptr;
	/// The terrain a query's water facts read; none knows no water.
	const world::globe::GroundKeeper* ground = nullptr;
	/// When a remembered harvestable regrowing is ready again; none reads every source as ready.
	queries::RegrowthQuery regrowth;
	/// assets::MemoryConfig::recentSightingGameMinutes, for `<from kind>` rows naming a mover.
	double recentSightingGameMinutes = 0.0;
	/// Files a task's claims with the claim index once the runner has taken claims on a target it resolved itself, so a
	/// creature whose query runs later in the same update reads them (AIDecisionSystem::appendClaims). None files nothing
	/// until the next rebuild.
	std::function<void(EntityID creature, const Task& task)> appendClaims;
};

/// A chain to start on a creature, at a step, with the targets its option already has: the decision's selection.
struct ChainStart {
	assets::EntryHandle<assets::ChainEntry> chain;
	uint8_t									step = 0;
	/// The option's target (an order's, a low-mood behavior's, or the first step's target the decision resolved), and a
	/// work option's source and destination.
	ChainTarget target;
	ChainTarget source;
	ChainTarget destination;
	ChainGoal	goal;
	/// The rung whoever selected it ranked it on, as a ladder position.
	uint8_t tier = kUnrankedTier;
	/// The entry its option came from, and the needs it serves (ChainProgress's fields of the same names).
	ChainEntryKind							   entryKind = ChainEntryKind::None;
	assets::EntryHandle<assets::WorkEntry>	   work;
	assets::EntryHandle<assets::OrderEntry>	   order;
	assets::EntryHandle<assets::BehaviorEntry> lowMood;
	assets::EntryHandle<assets::WorkRow>	   row;
	NeedMask								   needs = 0;
	/// The idle row its option came from; none for every other entry.
	const assets::IdleRow* idleRow = nullptr;
	/// The cargo an earlier leg of a gathering hands the chain: the chain runs
	/// under its instance id and claim sequence, so the goods are never uncommitted between the legs, and sizes its claims
	/// from `goal`, whose `cargo` the caller sets to what is handed. None starts a fresh instance.
	const SuspendedWork* handed = nullptr;
};

/// How running a chain's steps left it.
enum class ChainRun : uint8_t {
	/// A step waits: a `go` walking, a `do` to act.
	Running,
	/// Its last step completed.
	Finished,
	/// It ended without finishing: no target for a step, a claim it cannot take, nothing to run.
	Failed,
};

/// A query's pick as a chain's target, with the claim the query says it takes.
[[nodiscard]] ChainTarget chainTargetOf(const queries::QueryCandidate& candidate);

/// Whether a `have` is met for `holder`, a creature holding `inventory`: it carries the chain's planned amount (`goal`)
/// beyond the cargo it was handed, less what an episode it is in took to set down, or the packaged `target` is carried or,
/// unless the chain is to carry it off, already at its placement target. A `have` of the source's tool is met while he has a
/// tool of his own that cuts `source`, or `source` takes none. The runner and the decision read it alike.
[[nodiscard]] bool haveMet(
	World&					world,
	EntityID				holder,
	const Inventory&		inventory,
	const ChainTarget&		target,
	const ChainTarget&		source,
	const ChainGoal&		goal,
	const assets::HaveStep& step
);

class ActionSystem : public ISystem {
public:
	/// `actions` must outlive the system.
	explicit ActionSystem(const ActionEntries& actions)
		: actionEntries(actions) {
		actionNeedSlots.wire(actions.needIds);
	}

	void update(float deltaTime) override;

	/// Priority 350: Runs after movement/physics, processes arrived colonists
	[[nodiscard]] int priority() const override { return 350; }
	[[nodiscard]] const char* name() const override { return "Action"; }

	/// A creature an action holds still, and the creature doing the action.
	struct HeldTarget {
		EntityID holder = kInvalidEntity;
		EntityID target = kInvalidEntity;
	};

	/// Whether `creature` is held still by an action still running (`holds="target"`): among those this system last
	/// ran, one whose holder still runs it.
	[[nodiscard]] bool isHeld(EntityID creature) const;

	/// Set callback for item crafted notifications
	/// Called with the recipe's label when a colonist finishes crafting something, and whether it
	/// came out crated (furniture, which waits for the player to place it)
	using ItemCraftedCallback = std::function<void(const std::string& itemLabel, bool crated)>;
	void setItemCraftedCallback(ItemCraftedCallback callback) { m_onItemCrafted = std::move(callback); }

	/// Set callback for spawning a crafted FURNITURE output as a PACKAGED entity at the station.
	/// Furniture (ItemCategory::Furniture) is never seated in the colonist's hands like a tool or
	/// resource: it comes out as a crate the app sets down beside `stationPos` with no target, and
	/// it stays a crate until the player places it. Fires from inside the ActionSystem view loop,
	/// so the app must ENQUEUE the spawn (deferred-spawn rule), never spawn synchronously here.
	using SpawnPackagedAtCallback = std::function<void(const std::string& defName, world::WorldPoint stationPos)>;
	void setSpawnPackagedAtCallback(SpawnPackagedAtCallback callback) { m_onSpawnPackagedAt = std::move(callback); }

	/// Set callback for dropping loose units on the ground (fell remainder, hand overflow,
	/// stowed-tool drop).
	void setDropResourceCallback(DropResourceCallback callback) { m_onDropResource = std::move(callback); }

	/// Lays what somebody takes off to sleep, or carries off a site, a doorway, or a field, on the ground as near them as it can lie, clear of
	/// the bed and of what else is there (DropOrder::CloseFirst), where any other drop goes where a heap of it has room.
	void setLayGearByCallback(DropResourceCallback callback) { m_onLayGearBy = std::move(callback); }

	/// Where a packaged thing a creature sets down before it sleeps lands.
	void setSetDownSpotCallback(SetDownSpotCallback callback) { onSetDownSpot = std::move(callback); }

	/// The ground a thing lying about covers, about its point.
	using ThingGround = std::function<GroundBox(EntityID thing)>;
	void setThingGround(ThingGround ground) { thingGround = std::move(ground); }

	/// Told with the colonist as his episode's act begins, once an episode, so a behavior that never reaches its act is
	/// never announced to the player: the scene raises the behavior's toast. Fires from inside the system's update.
	using EpisodeActCallback = std::function<void(EntityID colonist)>;
	void setEpisodeActCallback(EpisodeActCallback callback) { m_onEpisodeAct = std::move(callback); }

	/// What a harvest or pickup found its source to be at the moment it completed.
	enum class SourceState : uint8_t {
		Gone,		// already removed (another colonist's cut or clear, a fell): yields nothing
		Ready,		// standing and harvestable: yields
		OnCooldown, // standing but regrowing from an earlier cut: yields nothing
	};

	/// How a completing harvest or pickup leaves its source.
	enum class SourceTake : uint8_t {
		Remove, // felled, picked up, or cleared
		Regrow, // cut: starts its regrowth cooldown, unless it is already on one
		Keep,	// left as it is
	};

	/// Set callback that takes a harvested or picked-up source from the world as the action completes,
	/// returning the state it was in just before. The world is the truth at completion: a source
	/// already gone or regrowing pays nothing, whatever the task expected when it set out, so two
	/// colonists finishing on one plant never both get its yield. A single-shot source is taken before
	/// it pays; a pooled one is checked with Keep before its pool is drawn, then removed (its pool with
	/// it) once the draw empties the pool or a clear takes it. `regrowthSeconds` is read for Regrow.
	/// Unwired (unit contexts with no world behind them), every source reads Ready.
	using TakeSourceCallback =
		std::function<SourceState(const std::string& defName, world::WorldPoint at, SourceTake take, float regrowthSeconds)>;
	void setTakeSourceCallback(TakeSourceCallback callback) { m_onTakeSource = std::move(callback); }

	/// Set callback for removing a specific world entity by id.
	/// Used when the system already holds the exact entity to remove (a drained loose pile),
	/// so the app removes that entity directly instead of re-scanning by position - two
	/// same-material piles in one cell would otherwise alias each other.
	using RemoveEntityByIdCallback = std::function<void(EntityID entity)>;
	void setRemoveEntityByIdCallback(RemoveEntityByIdCallback callback) { m_onRemoveEntityById = std::move(callback); }

	/// Hears every action a colonist starts and finishes, once the update's pass over the colonists is over.
	void addActionObserver(ActionObserver observer) { m_actionObservers.push_back(std::move(observer)); }

	/// The loose ground piles a pickup draws from, filed by makeLoosePile and unfiled by
	/// destroyWorldEntity.
	[[nodiscard]] LoosePileIndex& loosePiles() { return m_loosePiles; }
	[[nodiscard]] const LoosePileIndex& loosePiles() const { return m_loosePiles; }

	/// The work done on each part-cut plant and rock.
	[[nodiscard]] CutWork&		 cutWork() { return m_cutWork; }
	[[nodiscard]] const CutWork& cutWork() const { return m_cutWork; }

	/// How far through the thing it cuts a running cut is, whoever did the work, from 0 to 1; none for any other action.
	[[nodiscard]] std::optional<float> cutProgress(const struct Action& action) const;

	/// Result of withdrawing from a harvestable's resource pool.
	struct ResourceDraw {
		uint32_t removed = 0;	  // Units actually taken (clamped to what the pool held)
		bool	 depleted = false; // True if the pool is now empty (entity should be removed)
	};

	/// Set callback for withdrawing from an entity's resource pool.
	/// Called when harvesting an entity with a resource pool, only once the take-source callback has
	/// found the source still standing. `requested` is how many yield units the colonist wants this
	/// chop; the callback removes up to that from the pool and reports how many it actually took plus
	/// whether the pool is now empty.
	using DecrementResourceCallback = std::function<ResourceDraw(const std::string& defName, world::WorldPoint at, uint32_t requested)>;
	void setDecrementResourceCallback(DecrementResourceCallback callback) { m_onDecrementResource = std::move(callback); }

	/// Set callback fired when a Build action completes a structure (workDone reached workTotal).
	/// ActionSystem lives in libs/sim and does not know ConstructionWorld; the app wires this
	/// to flip the ConstructionWorld structure state to Built and mark its render dirty.
	/// The StructureBlueprint component's phase is already set to Complete before this fires.
	using StructureCompletedCallback = std::function<void(EntityID blueprintEntity)>;
	void setStructureCompletedCallback(StructureCompletedCallback callback) { m_onStructureCompleted = std::move(callback); }

	/// Set callback fired when a Deconstruct action finishes tearing down a structure
	/// (workDone reached 0). The app wires this to remove the structure from ConstructionWorld,
	/// issue the material refund, and run the demolish cascade. See building-construction D7.
	using StructureDeconstructedCallback = std::function<void(EntityID blueprintEntity)>;
	void setStructureDeconstructedCallback(StructureDeconstructedCallback callback) {
		m_onStructureDeconstructed = std::move(callback);
	}

	/// The topology store a wall's band and sides are read from, so a wall does not complete over a colonist
	/// the player controls or with its builder shut in. Null (headless contexts): walls complete as their
	/// work does.
	void setConstructionWorld(const construction::ConstructionWorld* topology) { constructionWorld = topology; }

	/// Set callback fired once when a colonist the player controls starts holding a wall whose work is done,
	/// by standing in its band. Fires again only after the wall has been free of such a colonist.
	using WallHeldCallback = std::function<void(EntityID blueprintEntity, EntityID colonist)>;
	void setWallHeldCallback(WallHeldCallback callback) { onWallHeld = std::move(callback); }

	/// Give the chain runner the library, its resolved chains, and the query evaluator. Unwired, a task running a chain
	/// is an error and ends at once. Every running chain holds handles into `wiring.library`, so whoever reloads the
	/// library ends every task first.
	void setChains(ChainWiring wiring) {
		chainWiring = std::move(wiring);
		chainNeedSlots.wire(chainWiring.library != nullptr ? chainWiring.library->needIds : std::vector<std::string>{});
	}

	/// The library the running chains come from; null while unwired.
	[[nodiscard]] const assets::EntryLibrary* entries() const { return chainWiring.library; }

	/// Start `start.chain` on `entity` at `start.step`: its action in progress is cleared, its task becomes the chain
	/// (a new claim identity), the claims of every step whose target is already known are taken, and the steps run up
	/// to the first that waits (a `go` walking, a `do` acting). Running then; Finished, with the task ended, when its
	/// last step completed at once; Failed, with the task ended and the reason logged, when it cannot start (no step
	/// target found, a claim it cannot size). The targets its steps find are drawn from `draws`, the starting decision's own.
	ChainRun startChain(EntityID entity, const ChainStart& start, foundation::Pcg32& draws);

	/// Whether `chain` has an `asleep` step from its step `from` on, in the chains it runs too; `depth` chains are around it.
	[[nodiscard]] bool sleepsFrom(assets::EntryHandle<assets::ChainEntry> chain, std::size_t from, uint8_t depth) const;

	/// Whether the first action `start` would perform needs free hands (the hands key at selection): the first `do` it
	/// reaches, through unmet `have` steps and `run` steps, an action group's member for that step's target. False for a
	/// chain that performs no action, or one the runner is not wired for.
	[[nodiscard]] bool firstActionNeedsHands(EntityID entity, const ChainStart& start);

	/// The `go` a task's chain walks moves to `target` (the source a nearest-of route reached): the claims the `do` after it
	/// names move from the old target to it, filed with the claim index. The task's route and position are the caller's.
	/// False (logged) when the claims cannot be taken.
	bool moveGoTarget(EntityID entity, const ChainTarget& target);

	/// The first `go` or `do` a chain started at `start` reaches, through unmet `have` steps (as `inventory` meets them)
	/// and `run` steps, and the `do` acting on what that `go` walks to; nothing when it reaches neither. The decision
	/// resolves an option's first target from it; the runner reads the same walk.
	struct ReachedStep {
		const assets::GoStep* go = nullptr;
		const assets::DoStep* firstDo = nullptr;
		/// The `do` right after `go` with no `on`, which acts on what it walks to; null when there is none.
		const assets::DoStep* acting = nullptr;
	};
	[[nodiscard]] ReachedStep firstReachedStep(EntityID holder, const Inventory& inventory, const ChainStart& start) const;

	/// A point this close to where a target was is the same spot: a target moved further has gone, a creature target
	/// further has left, and a leg's source or target is reached within it.
	static constexpr float kSameSpotMeters = 0.5F;

	/// Within this of its task's target a colonist acts. Colonists bound for one point (a station, a shore point) push
	/// one another apart, so no more than one could ever reach the point itself. Inside the haul and placement legs'
	/// kSameSpotMeters, so a leg that arrives this way is at its source or target.
	static constexpr float kActionReachMeters = 0.4F;

	/// The `<work>` guards a start passes: a build needs the blueprint under construction with no demolish order; a
	/// teardown needs work done above 0. The decision offers a `<work>` only where they pass.
	[[nodiscard]] static bool workMayStart(const WorkRow& row, const struct StructureBlueprint& blueprint);

	/// The `<craft>` guard a start passes: the station's store (none: no store) holds every input of a unit of `recipe` made
	/// of `material` (0 for one that hasn't settled, which has no more than its named inputs), an item on
	/// several lines summed, and one in `claimed` is not held. The decision offers a craft only where it passes.
	[[nodiscard]] static bool
	craftInputsHeld(const World& world, const struct Inventory* store, const assets::RecipeDef& recipe, uint32_t material, const ItemsClaimed& claimed = {});

	/// Whether `task`, a work chain whose source is a foundation's builder spot, has lost that spot: the goal no longer
	/// has its index, or where he stands for it no longer serves it by the rule the query accepted it by
	/// (construction::standServesBuilderSpot), `topology` holding the foundation's outline. A cut made the floor
	/// smaller: his work ends, the decision holds no walk to it, and he takes a spot on what is left.
	[[nodiscard]] static bool builderSpotLeft(World& world, const construction::ConstructionWorld* topology, const struct Task& task);

	/// Give the thoughts of every `<think>` step of `chain`, in order, as `entity` running it on `target` would where he
	/// stands. An episode whose chain only gives thoughts is given them at the roll, his task untouched.
	void giveThoughts(EntityID entity, const ChainTarget& target, assets::EntryHandle<assets::ChainEntry> chain);

	/// Up to `quantity` of `item` taken from `entity`'s inventory and left as a pile where he stands, by the drop
	/// callback; what he holds of it bounds what goes. The units set down.
	uint32_t dropOnGround(EntityID entity, uint32_t item, uint32_t quantity);

private:
	/// The same, laid by `lay`.
	uint32_t dropOnGround(EntityID entity, uint32_t item, uint32_t quantity, const DropResourceCallback& lay);
	/// The values every action this system starts takes from its entry.
	const ActionEntries& actionEntries;
	/// The action entries' need ids, and the chain library's (a `<need>` step's), in each creature's need list.
	NeedSlots actionNeedSlots;
	NeedSlots chainNeedSlots;

	ChainWiring chainWiring;
	/// A chain met with the runner unwired has been reported.
	bool reportedUnwiredChains = false;

	/// The creature an action's effect rows apply to.
	struct Actor {
		EntityID			   entity;
		world::WorldPoint	   position;
		struct NeedsComponent& needs;
		struct Inventory&	   inventory;
		struct Memory&		   memory;
	};

	/// Which of an action's rows apply now.
	enum class RowsDue : uint8_t {
		All,
		/// All but its `<restore>` rows, which an action paying along has paid as it went.
		AllButRestores,
		/// All but the row an open-ended action ran until, which it paid as it went.
		AllButBound,
	};

	/// Advance an action one tick: its time and what it pays along, or its open-ended bound. Marks it Complete once it
	/// has run its course. See /docs/technical/queries-and-chains.md (An action entry, Paying out as it goes).
	void advanceAction(float deltaTime, const Actor& actor, struct Action& action);

	/// Advance a fixed-duration action's time.
	void processAction(float deltaTime, struct Action& action);

	/// Pay an action paying along the share of its `<restore>` rows earned since the last tick, shaped by its curve.
	void payAlong(struct Action& action, struct NeedsComponent& needs);

	/// Advance an open-ended `<restore>`: its amount per its seconds, stopping at upTo, Complete once its need is there.
	void advanceRestore(float deltaTime, const RestoreRow& row, struct Action& action, struct NeedsComponent& needs);

	/// Advance an open-ended `<consume>`: every seconds, one round of every row in the order written; Complete once its
	/// need reaches upTo, a round takes nothing, or one leaves no edible unit held.
	void advanceRounds(float deltaTime, const ConsumeRow& row, const Actor& actor, struct Action& action);

	/// Apply the action's due rows in the order written. A row that takes nothing stops the rest; false then.
	bool applyRows(const Actor& actor, struct Action& action, RowsDue due);

	/// Pay the `<restore>` row at `index` of the action's values `amount`, counting it toward what the action reports
	/// it restored when the row is the need it serves.
	void payRestore(std::size_t index, const RestoreRow& row, float amount, struct Action& action, struct NeedsComponent& needs);

	/// An action just started (its start routine filled it in): a duration from the target's durability turned into
	/// seconds at the creature's work rate in the entry's skill, the start logged and, unless it takes up work already
	/// begun, reported.
	void actionStarted(EntityID entity, struct Task& task, struct Action& action, const struct Memory& memory);

	/// The rows a completing action has not yet paid, applied in the order written, its completion logged, and its
	/// finish reported when every row took. True when they all took.
	bool finishAction(
		EntityID			   entity,
		world::WorldPoint	   position,
		struct Action&		   action,
		struct NeedsComponent& needs,
		struct Task&		   task,
		struct Inventory&	   inventory,
		struct Memory&		   memory
	);

	// --- The chain runner: a Task's chain, its steps run in order (systems/action/ChainRunner.cpp). ---

	/// How a `do` step's start went.
	enum class DoStart : uint8_t {
		Started,
		/// A take whose goods the creature already carries: done as having lifted them, with no action.
		AlreadyHeld,
		/// Nothing to start: the target gone or no longer what it was, a tool missing, nothing to act on.
		Refused,
		/// A `<work>` its guards do not let start (its target built, torn down, gone, or ordered demolished): the chain
		/// ends and the creature decides again at once, as a builder arriving after completion is cleared; no refusal.
		Ended,
		/// A put whose goods all go elsewhere (AIDecisionSystem::mostToPutIn): the chain ends the same way, his next decision
		/// bringing them in.
		GoesElsewhere,
	};

	/// What a take lifted: units of an item.
	struct ChainLift {
		uint32_t item = 0;
		uint32_t quantity = 0;
		/// The item itself, when the take was of one by its id.
		EntityID uniqueItem = kInvalidEntity;
	};

	/// The creature's components the runner reads and changes.
	struct ChainActor {
		EntityID			   entity;
		world::WorldPoint	   position;
		struct Task&		   task;
		struct Action&		   action;
		struct NeedsComponent& needs;
		struct Memory&		   memory;
		struct Inventory&	   inventory;
		/// What the targets its steps find and a harvest's yield are drawn from; null where no step is run.
		foundation::Pcg32* draws = nullptr;
	};

	/// One tick of a task's chain: its step's end events, a `go` arriving, a `do` starting, advancing, and completing,
	/// and the steps after them run up to the next that waits.
	void runChain(float deltaTime, const ChainActor& actor);

	/// Run the steps from the current one up to the first that waits (a `go` walking, a `do` to act). The first `go`
	/// run walks to `given` when it is set (the target the option already resolved) instead of finding its own. Running
	/// while a step waits; Finished or Failed once the chain has ended.
	ChainRun runSteps(const ChainActor& actor, const ChainTarget* given);

	/// The step the chain is on: the innermost running chain's current step.
	[[nodiscard]] const assets::ChainStep& currentStep(const struct Task& task) const;

	/// The current step is done: the next one in its chain.
	void nextStep(struct Task& task) const;

	/// Whether the chain still has an `asleep` step to do, the current one included: what Task::boundForSleep holds.
	[[nodiscard]] bool sleepsAhead(const struct Task& task) const;

	/// The current step is the last of the outermost chain: a walk there ends where the movement does, not within
	/// reach of its target.
	[[nodiscard]] bool walkEndsChain(const struct Task& task) const;

	/// End the chain and the task, its action and claims with it; `why` is logged. The creature decides again at once.
	void endChain(const ChainActor& actor, const char* why);
	/// endChain for a colonist whose turn this may not be.
	void endChainOf(EntityID worker, const char* why);

	/// File the task's claims as they now stand with the claim index (a released claim leaves it), so a creature reading
	/// the index later in the same update sees them.
	void fileClaims(const ChainActor& actor);

	/// A `do` start that started nothing ends the chain as endChain does, and the creature decides again at its normal
	/// interval rather than at once, so a refusal never repeats every frame.
	void refuseChain(const ChainActor& actor, const char* why);

	/// The target a `go` walks to: its query's pick, or the option's target it names. Unresolved when there is none.
	[[nodiscard]] ChainTarget goTarget(const ChainActor& actor, const assets::GoStep& step);
	/// He is after a shared tool of `toolType` from now on, having given up on those he owns.
	void setOutForShared(const ChainActor& actor, const std::string& toolType) const;
	/// The type of the tool `fetching` goes for: what the cut of its source takes.
	[[nodiscard]] const std::string& toolFetched(const ChainProgress& fetching) const;
	/// Aims the walk to `target`, a site that takes deliveries anywhere (DeliveryStands.h), at the stand nearest him, and
	/// names every stand for its route to pick from (Task::sourceChoices), each under the site's own verdict key. A stand he
	/// was held short of, which has a verdict itself, is left out; with none left he heads for the site's own place. Any
	/// other target is left alone.
	void chooseDeliveryStands(const ChainActor& actor, ChainTarget& target) const;

	/// A `go` walked to `target`: the claims the `do` after it names are taken on it. False (logged) when they cannot be.
	bool claimForGo(const ChainActor& actor, const ChainTarget& target);

	/// Point the current `go` at `target`: the task's target, the stand point beside an obstacle, a fresh route.
	void headToTarget(EntityID entity, struct Task& task, const ChainTarget& target);
	/// Whether `target` is an item used from its use areas, whose stand point a creature must reach, not just come near.
	[[nodiscard]] bool usedFromUseArea(const ChainTarget& target) const;
	/// The placed item `target` is, as he remembers it standing there; kInvalidEntity for anything else, a pile lying on one
	/// included.
	[[nodiscard]] EntityID placedItemAt(const ChainTarget& target) const;
	/// `step` would use a placed item (a bed) that is another colonist's by now.
	[[nodiscard]] bool usesSomebodyElses(const ChainActor& actor, const assets::DoStep& step, const ChainTarget& target) const;
	/// `item` is still `taker`'s to take from `source`, when that is a colonist or somebody else's laid-by pack
	/// (holderToTakeFrom). Always so of any other source.
	[[nodiscard]] bool stillGivesUp(EntityID source, EntityID item, EntityID taker) const;
	/// `item` has been taken off `carrier`, or out of the pack they laid by, by its owner: a cut they are at with it ends, and so does
	/// a haul of nothing else.
	void takenFrom(EntityID carrier, EntityID item);

	/// He is beside the creature `target` names, or the colonist it takes a tool from: within kActionReachMeters of its edge, where it stands when `follows`, else
	/// where it stood as the walk set off (the target's position). Two creatures push each other apart, so neither ever
	/// reaches the other's own spot.
	[[nodiscard]] bool besideCreature(const ChainActor& actor, const ChainTarget& target, bool follows) const;

	/// He is at the crate `target` names: against the ground it covers, whichever side he comes from, or on it. Its point is
	/// on that ground's south edge, so within reach of the point he could be standing in the crate.
	[[nodiscard]] bool besideCrate(const ChainActor& actor, const ChainTarget& target) const;

	/// Where the walker places the creature he walks to: a colony member, or one in his sight (or he holds no sighting
	/// of), where it stands; else where he last saw it. None once it no longer exists.
	[[nodiscard]] std::optional<world::WorldPoint> sightedAt(const ChainActor& actor, EntityID creature) const;

	/// He saw `creature` within the memory config's in-sight window (assets::MemoryConfig::inSightGameMinutes).
	[[nodiscard]] bool inSight(const Memory& memory, const MoverName& creature) const;

	/// The `do` step after the current `go`, which acts on what it walks to; null when the next step is anything else.
	[[nodiscard]] const assets::DoStep* doStepAfterGo(const struct Task& task) const;

	/// The target a `do` step acts on: the option's target it names with `on`, else what the last `go` walked to.
	[[nodiscard]] static const ChainTarget& doTarget(const struct Task& task, const assets::DoStep& step);

	/// The one start path of every `do` step: the action entry (an action group's member for the target), with the
	/// step's target, item, and amount as its effect context and target data, and its duration from the entry, the
	/// target's durability, or the station's job.
	DoStart startChainAction(const ChainActor& actor, const assets::DoStep& step, ChainLift& alreadyHeld);

	// The start path's builders, one per kind of target data (systems/action/ChainRunnerActions.cpp). Each fills
	// `started`'s effect, false (logged) when there is nothing to act on.

	/// The member of action group `group` whose `on` matches `target`; none when no member acts on it.
	[[nodiscard]] assets::EntryHandle<assets::ActionEntry> memberFor(const assets::ActionEntry& group, const ChainTarget& target) const;
	/// `<take>`: from a packaged thing, a storage container, a harvestable, or a loose pile. AlreadyHeld when the chain's goods beyond
	/// what it was handed and has taken are carried already.
	DoStart
		 buildTake(const ChainActor& actor, const assets::DoStep& step, const ChainTarget& target, Action& started, ChainLift& alreadyHeld);

	/// What a take of amount `full` or `pack` lifts of `item` where he stands: what fills the need the eating after it eats
	/// toward, or what his pack has room for, no more than `available` and the target's claim; 0 for any other amount.
	[[nodiscard]] uint32_t episodeTakeUnits(const ChainActor& actor, const assets::DoStep& step, uint32_t item, uint32_t available) const;

	/// The units of `item` in storage container `target` a take on the rung his task holds may have: what it holds, less
	/// the shares claims his rung may not bump hold.
	[[nodiscard]] uint32_t containerUnitsFor(const ChainActor& actor, const assets::DoStep& step, const ChainTarget& target, uint32_t item);

	/// `every`: the step's walked storage container target moves to the best item of the step's capability it holds that
	/// his pack has room for and his rung may take, ranked after `taken` (0: from the best), with its claim; true when it
	/// found one. Asked as the first take starts and after each take that lifted goods, so the step runs once an item.
	bool takeNextOfEvery(const ChainActor& actor, const assets::DoStep& step, uint32_t taken);
	/// Refused with nothing to put or nowhere to put it; Ended when its storage container is to have none of it now
	/// (AIDecisionSystem::mostToPutIn).
	DoStart buildPut(const ChainActor& actor, const assets::DoStep& step, const ChainTarget& target, Action& started);
	/// `<work>`: Started on a blueprint its guards let it start on, else Ended.
	DoStart buildWork(const ChainActor& actor, const ChainTarget& target, Action& started);
	/// `<till>` and `<sow>`: Started once his stretch of the strip is begun, or goes on; else Ended, as nothing there is open to
	/// him now.
	DoStart buildStripWork(const ChainActor& actor, const ChainTarget& target, Action& started);
	/// `<craft>`: Started on the station's current job while its store holds every input of it, else Ended, as the
	/// station holds nothing to make.
	DoStart buildCraft(const ChainTarget& target, Action& started);
	bool	buildInstall(const ChainActor& actor, const ChainTarget& target, Action& started);
	/// `<wear>` on a garment he holds, `<undress>` on one he has on: Refused on any other.
	DoStart buildChangeOfClothes(const ChainActor& actor, const ChainTarget& target, bool puttingOn, Action& started);
	/// `<kill>`: Started on a huntable creature still about and beside the creature, timed from its huntable's durability;
	/// Ended on one gone or no huntable, Refused while it is out of reach.
	DoStart buildKill(const ChainActor& actor, const ChainTarget& target, Action& started);

	/// Units of `item` the creature carries toward the chain's root: all it holds of anything but food and tools, of
	/// those only what its claims carry; all it holds when the chain has no root.
	[[nodiscard]] uint32_t carriedForChain(const ChainActor& actor, uint32_t item) const;

	/// A `do` step completed with its effect taken: its own claims drop, and after a take the claims that follow the
	/// goods are rewritten to what it lifted, capped at the root's live need plus the handed cargo. A gathering's take that
	/// lifted its goods by a cut, or onto cargo it already carried, asks for a decision at once. False when the chain
	/// ends there: a take that lifted nothing with no cargo on its claims, or a root that is gone.
	bool doStepDone(const ChainActor& actor, const assets::DoStep& step, ChainLift lifted, bool took);

	/// `task` is on its way to fetch or cut, with none of the goods in hand, for a storage container that is at its limit,
	/// has no room, or no longer takes them. Nobody's promise is counted, and a minimum met on the way ends nothing.
	[[nodiscard]] bool fetchesForAFullContainer(const Task& task) const;

	/// `task` runs a leg of a gathering (AIDecisionSystem::runsGathering): the decision's one definition of a leg, so a take
	/// the decision ranks as no leg follows no gathering rule here either.
	[[nodiscard]] bool gathers(const Task& task);

	/// A start that fails before its task is touched retires the cargo `start` was handed from the claim index, as a chain
	/// that ends under the handed instance does (endChain), so the goods stay carried for the next carry-in.
	void retireHanded(EntityID entity, const ChainStart& start) const;

	/// The claims `step` names drop: its use or source share on its target, its slot, and the goods it delivered.
	void releaseStepClaims(struct Task& task, const assets::DoStep& step) const;

	/// Take the claims `step` names on `target`, where the creature does not hold them yet (raising one it holds smaller),
	/// and file them with the claim index. False (logged) when a claim cannot be sized or the task has no room for it.
	bool takeStepClaims(const ChainActor& actor, const assets::DoStep& step, const ChainTarget& target);

	/// A sleeper sees nothing, but forgets the placed bed he lies on once it no longer stands there.
	void feelBedGone(const ChainActor& actor) const;

	/// Whether one of the events `ends` names has happened to the current step.
	[[nodiscard]] bool stepEndEvent(const ChainActor& actor, uint8_t ends) const;

	/// Units of `item` the creature carries, which `held_gone` watches.
	[[nodiscard]] static uint32_t heldUnits(const ChainActor& actor, uint32_t item);

	/// The creature starts work that begins by getting it a tool, with one of that kind among the goods its last task leaves
	/// (Task::abandoned): it keeps one for its own.
	void keepLeftTool(const ChainActor& actor, const ChainStart& start) const;

	/// Walk `chain` from `from`, taking the claims of every `do` step whose target is known while `claiming`, into the
	/// chains its unmet `have` steps run (claiming) and its `run` steps run (not claiming); `given` is the target the
	/// first `go` reached walks to, consumed by it. False (logged) when a claim cannot be taken.
	bool takeKnownClaims(
		const ChainActor&						actor,
		assets::EntryHandle<assets::ChainEntry> chain,
		std::size_t								from,
		const ChainTarget*&						given,
		uint8_t									depth,
		bool									claiming
	);

	/// Keep a haul of one thing for its owner bound for where it belongs. One whose storage container no longer takes it, can't
	/// be stood at, or has no known way to it, or whose owner has changed, is headed for the best there is now that he can
	/// get to. False, with the chain ended, when there is none, or the thing is now the hauler's own.
	bool keepsHaulBound(const ChainActor& actor);

	/// Re-query the current `go`'s target: its query asked again, the claims moving from the old target to the new one,
	/// and the walk pointed there. False, with the chain ended for `why`, when the go names no query or finds nothing.
	bool requeryGo(const ChainActor& actor, const assets::GoStep& go, const char* why);

	/// An episode in bursts whose walk, last to `walked`, is drawn to another creature `drawn`: its label names him from
	/// then on, on his task line too.
	void nameEpisodeTarget(const ChainActor& actor, const ChainTarget& walked, const ChainTarget& drawn);

	/// A burst's walk to a colonist sets off: how far off the colonist is, for the first look a game minute on.
	void startBurstWalk(const ChainActor& actor, const assets::GoStep& go, const ChainTarget& walked);

	/// A burst's walk looked at once a game minute: a colonist out of range, or one a minute's walking has not closed on
	/// (given up on, less likely in the draw), is drawn again among who is in range now. False, with the chain ended,
	/// when nobody is.
	bool checkBurstWalk(const ChainActor& actor, const assets::GoStep& go);

	/// How far off a burst's walk is from its colonist: where the colonist stands, or the spot a walk that does not follow
	/// ends at.
	[[nodiscard]] float burstWalkMeters(const ChainActor& actor, const assets::GoStep& go, const ChainTarget& walked) const;

	/// An episode in bursts whose colonist died before the run under way landed: the run starts over, drawing among who is
	/// left (the chain ends when nobody is). One who died after his burst landed leaves the run to finish.
	void restartBurstRun(const ChainActor& actor);

	/// Whether another creature's claim takes the current `go`'s target from this one, as its query reads claims, or the
	/// step after it would use what is now somebody else's.
	[[nodiscard]] bool goTargetTaken(const ChainActor& actor, const ChainTarget& target);

	/// Where `target` stands now: its entity's position while it exists, else where it was resolved.
	[[nodiscard]] world::WorldPoint standingAt(const ChainTarget& target) const;
	/// Where the entity `target` names is now; nowhere for none, or for one that is gone.
	[[nodiscard]] world::WorldPoint livePlaceOf(const ChainTarget& target) const;

	/// The decision system whose claim index and storage container list the runner reads, found once; none in a world without one.
	[[nodiscard]] AIDecisionSystem* decisionSystem();
	AIDecisionSystem*				aiDecisionSystem = nullptr;

	/// The items the tasks are on their way for by their ids, which every take and count by name leaves to them.
	[[nodiscard]] ItemsClaimed claimedItems();

	/// The claims a step's query reads (ClaimReading) for the creature's chain: the kinds the `do` acting on the go's
	/// target names, the needs the chain serves, and its rung.
	[[nodiscard]] queries::ClaimReading claimReading(const ChainActor& actor, const assets::DoStep* acting) const;
	/// The root the step the task is on takes goods for, which decides whether it leaves a storage container its minimum; 0
	/// while he gets a tool, which is for himself.
	[[nodiscard]] uint64_t rootTakenFor(const Task& task) const;

	/// `<think>`: the thought to its recipients, as `entity`, standing at `standing`, gives it about `target`. With `bursts`,
	/// a burst of the episode `entity` holds: each thought given to another is sized by the bursts its receiver has heard,
	/// this run's counted once however many of its thoughts reach him. Whether one was given to another.
	bool giveThought(
		EntityID entity, world::WorldPoint standing, const ChainTarget& target, assets::ThoughtRecipient to, ThoughtEventTypeId thought, bool bursts
	);

	/// `<drop>`: what the chain's takes lifted set down by the drop path, or `toGround` as a pile where he stands whatever
	/// storage container is within reach, and the claims that followed it released.
	void dropTaken(const ChainActor& actor, bool toGround);

	/// The world a runner's query for `actor` reads for a chain serving `rootGoalId` (0 for none), the colony's storage
	/// containers listed and what is in its laid-by pack only when `readsStorageContainers`. Good until it is next asked for.
	[[nodiscard]] queries::QueryWorld chainQueryWorld(const ChainActor& actor, bool readsStorageContainers, uint64_t rootGoalId);
	/// The rows of the creature's laid-by pack chainQueryWorld lists.
	std::vector<queries::KnownStorageContainer> ownPack;
	/// The rows of its tools on others chainQueryWorld lists.
	std::vector<queries::KnownStorageContainer> givenTools;
	/// The stand points of goals' spots and sides a runner's query asks, kept for one update.
	queries::BuilderStands builderStands;

	/// TimeSystem::simulationSeconds.
	[[nodiscard]] double clockSeconds() const;

	/// The action `task` just started begins its episode's act, when the task runs the episode `entity` holds, no act has
	/// begun, and the action is not a fetch's: the episode's `<ends>` count from its start. An episode in bursts begins a burst
	/// at each run's first such action.
	void markEpisodeAct(EntityID entity, const Task& task) const;
	/// The step `progress` is on is under a `have`'s fetch, which readies a chain's act and is no part of it.
	[[nodiscard]] bool inFetch(const ChainProgress& progress) const;

	/// A held food's nutrition (0-1 scale), 0.3 for one whose definition gives none.
	[[nodiscard]] static float nutritionOf(const std::string& food);

	/// Point the task at its next leg's target, Moving, for the AI to route: its MovementTarget follows,
	/// and the old leg's route and any route still out for it are dropped. Every change of a task's
	/// target in action code goes through here.
	void headTo(EntityID entity, struct Task& task, world::WorldPoint target);

	// --- The primitive effects: one per effect row kind, the only implementation of each. ---

	/// `<restore>`: move the row's need, the creature's own or the target creature's, by `amount` (restoredAmount, or
	/// the share of it earned).
	void applyRestore(const RestoreRow& row, float amount, const EffectContext& context, struct NeedsComponent& needs);

	/// The need a `<restore>` row moves: the creature's own, or the target creature's; null when the target has none.
	[[nodiscard]] struct Need* restoredNeed(const RestoreRow& row, const EffectContext& context, struct NeedsComponent& needs);

	/// `<consume>`: use up the row's count of a held unit with its capability, chosen as it applies, and set the
	/// action's context to that unit and its nutrition. False, using up nothing, when no such unit is held.
	bool applyConsume(const ConsumeRow& row, struct Action& action, struct Inventory& inventory, const struct LowMoodEpisode* episode);

	/// The held unit a `<consume>` row uses up, edible being the one capability the resolver lets it name: `preferred`
	/// when he holds one, else the first, by name, of the edible units in his pack and hands; null when he holds none. A
	/// `<consume>` goes on eating what it set out to eat, and an eating after a chain's take sets out to eat what the take lifted. Units
	/// `episode` (his, or null) took to set down are not his food (setAsideUnits).
	[[nodiscard]] static const std::string* heldEdibleUnit(
		const struct Inventory& inventory, uint32_t preferred, const struct LowMoodEpisode* episode
	);

	/// The action is missing the target data a primitive acts on (its `do` set none): a warning naming the action, and
	/// the row takes nothing.
	bool refuseWithoutTarget(const struct Action& action, const char* element);

	/// `<take>`: take from the action's target into hands or pack. A harvestable, a loose pile, or a storage container (a
		/// TakeSource): pool-withdraw vs single-shot, source removal or cooldown, or for a region's mark (TakeSource::clears)
		/// removal whatever it is. A packaged item (a PackagedThing): lifted into both hands once they are cleared.
		/// `colonistPosition` is where a tool stowed to free the hands is put away or dropped from. False when nothing came
		/// off the source and no clear removed it, or the package is gone, placed, or carried.
		bool applyTake(EntityID taker, const struct Action& action, world::WorldPoint colonistPosition, struct Inventory& inventory, struct Memory& memory);

		/// Move an item he has on the belt or in the pack into a hand, one-hand items in the way stowed first. Whether it is
		/// in his hand now; his hands full of what can't be stowed leave it in the pack.
		bool drawToHand(EntityID taker, struct Inventory& inventory, EntityID item, world::WorldPoint colonistPosition);

		/// Take from a harvestable, a loose pile, or a storage container, a clear (TakeSource::clears) removing the source
		/// whatever it is. By name it takes shared goods; one item by its id (TakeSource::uniqueItem) is that item, while
		/// `taker` may take it.
		bool
		takeFromSource(EntityID taker, const struct Action& action, world::WorldPoint colonistPosition, struct Inventory& inventory, struct Memory& memory);

	/// Lift the packaged item into both hands, cleared first.
	bool liftPackaged(EntityID taker, const struct Action& action, struct Inventory& inventory);

	/// `<put>`: put what the creature carries into the action's target (a storage container, a craft station's store, a
	/// blueprint's manifest), metered to what it still needs and has room for. What the target does not
	/// take stays in the hand or pack slot it is in. False when the target took nothing.
	bool applyPut(EntityID putter, const struct Action& action, struct Inventory& inventory);

	/// `<work>` completing: the bound is crossed, so the structure is built, or torn down and refunded. False when the
	/// action has no work target.
	bool completeWork(const WorkRow& row, const struct Action& action);

	/// `<craft>`: the completion service (see craftReady for its start). Checks again that the station's store
	/// holds every input, spends them, makes the outputs (furniture packaged through the deferred spawn queue, a tool into
	/// storage within reach or down by the station, since it is nobody's yet, anything else to the crafter's hands, belt,
	/// pack, then stored or dropped), fires the item-crafted event, and advances the
	/// job. False, making and spending nothing, when the store no longer holds every input.
	bool applyCraft(const struct Action& action, struct Inventory& inventory);

	/// `<spawn>`: a thing of the row's definition where the creature stood when the action started (`standing`), or
	/// with `into="hands"` given to it, hands first, then belt, pack, and stored or dropped. A thing on the ground is an
	/// entity, so it waits in `spawns` for makeSpawns. Nothing when `spawner` walked to a thing with the row's `unlessAt`.
	bool applySpawn(const SpawnRow& row, EntityID spawner, world::WorldPoint standing, struct Inventory& inventory);

	/// Makes the things spawned on the ground this update, once its view loop is over.
	void makeSpawns();

	/// `<install>`: put the packaged item the creature carries down at its placement target and unpackage it. False
	/// when the package is gone or already placed.
	bool applyInstall(const struct Action& action, struct Inventory& inventory);

	/// `<wear>`: the garment he holds goes on for the reason its step gives, what it clashes with is settled, and the step
	/// is done. False when he no longer holds it, it is somebody else's, or he is no longer told to.
	bool applyWear(const Actor& actor, const struct Action& action);

	/// What he carries of his own that fills a slot `garment`, just put on, does is put away (ecs::whereItGoes), unless he is
	/// to put it on: a colonist carries no two garments for one slot when there is somewhere for one.
	void putAwayWhatItReplaces(const Actor& actor, EntityID garment);

	/// He is about to take up `garment`, to put it on or away: with no hand, belt slot, or pack slot free he sets one of
	/// his own things down where he stands, to pick up again after, or with none a counted stack out of the pack.
	void makeRoomForGarment(const ChainActor& actor, EntityID garment);

	/// `<undress>`: the garment comes off and is settled, and the step is done. False when it is not on him, or he
	/// is no longer told to.
	bool applyUndress(const Actor& actor, const struct Action& action);

	/// `<undress what="gear">`: every pack and piece of armour he has on comes off and lands beside him, each with a step
	/// filed to go back on. The pack keeps what is in it (LaidByPack), but for the goods of work he goes back to.
	void layGearBy(const Actor& actor);

	/// What is in each pack laid by goes back to its wearer once he wears the pack again, and beside the pack once it is his no
	/// longer (he died, left, or it was given away).
	void settleLaidByPacks();

	/// Put a garment that has come off where it goes (ecs::whereItGoes): one bound for a storage container stays in his
	/// hand or his pack, or lies beside him when neither has room, with a step filed to carry it there.
	void settleTakenOff(const Actor& actor, class Goods garment);

	/// `<kill>`: the hunted creature dies, its huntable's yield is dropped where it stands, and its mark is done. False when
	/// the creature is gone.
	bool applyKill(const struct Action& action);

	/// Destroy the creatures killed this update, once no view of this update iterates them, and forget them in every
	/// memory.
	void removeKilled();

	/// A craft the `<craft>` service may start: the craft at the station (the recipe's repeated input lines summed) and
	/// the job's work amount.
	struct CraftReady {
		CraftAtStation craft;
		float		   workAmount = 0.0F;
	};

	/// The `<craft>` service's start: the unit in progress of the station's job, when the station's store holds every input;
	/// none (logged) otherwise.
	[[nodiscard]] std::optional<CraftReady> craftReady(const struct CraftingJob& job, uint64_t stationEntityId);

	/// A running craft's tick: `gameSeconds` of work at the job rate onto its station's current job, which keeps it
	/// when the craft is interrupted, up to the recipe's work amount.
	void addCraftWork(float gameSeconds, const CraftAtStation& craft);

	void startCutWork(const struct TakeSource& source);

	/// A running cut's tick: `gameSeconds` of its work onto the thing it cuts, which keeps it when the cut is interrupted.
	/// The cut that finishes leaves none: a bush that stands is cut from the start next time.
	void addCutWork(float gameSeconds, const struct Action& action);

	/// `<work>` paying along: advance the work on the action's blueprint by the rate of the skill level it started
	/// with x dt, up or down as the row says, clamped at its bound, Complete when the bound is crossed. Keeps the
	/// construction guards each tick: a builder arriving after completion, or at a site ordered demolished, or at a
	/// teardown already at 0, is cleared without adding work or completing; completion fires once, whatever the
	/// number of builders; a teardown begins once; a wall waits while it would shut someone in; a builder whose
	/// foundation spot has left where he stands (a cut made the floor smaller) is cleared, and the start then
	/// ends his chain so he decides again (builderSpotLeft). @param worker is the colonist doing the work.
	/// @return true if the action reached completion this tick.
	bool advanceWork(float deltaTime, const WorkRow& row, struct Action& action, EntityID worker);

	/// `<till>` and `<sow>` (systems/action/FieldActions.cpp): moves his stretch on by `gameSeconds` of work and him along with it,
	/// and completes at its end, or where the seed he sows runs out. His chain ends, what is done being kept, when something lies
	/// on a half metre he comes to, when the stretch is over, or when he is too far from it. One who can't get near enough to begin
	/// passes that end by for a while.
	void advanceStripWork(float gameSeconds, const Actor& actor, struct Action& action);
	/// Spends one more unit of the seed he brought for that strip. False when none of it is left.
	bool spendSeed(EntityID worker, const fields::StripKey& strip);

	/// Readies the wall `blueprintEntity` to complete, true when it may. It is held, moving nobody, while it
	/// would shut in one of its builders (construction::WallClosure::shutsIn; his whole chain ends, so he decides
	/// again and goes to a side it allows), or anyone else not under the player's control whose task is
	/// taking them out of the room it closes, or while a colonist the player controls stands in its band
	/// (construction::wallBand). Otherwise anyone else in the band steps out to a side its builders may stand
	/// on, the side he is on when it is one, and it may complete. True for a wall with no band.
	bool clearWallToComplete(EntityID blueprintEntity);

	/// What completing the wall `blueprintEntity` closes, worked out again when the topology or a door's setting has changed.
	const construction::WallClosure& wallClosure(EntityID blueprintEntity, construction::SegmentId segment);
	/// The structure `task` raises, at work or on the way: a work chain whose acting `<work>` counts up, the target
	/// that step acts on; none for any other task.
	[[nodiscard]] EntityID raisedBy(const struct Task& task) const;
	/// Whether `task` raises a wall.
	[[nodiscard]] bool raisesAWall(const struct Task& task) const;
	/// Drop what is kept for a wall: its hold toast and its closure. Done as it completes, and in update for
	/// walls that are gone or complete.
	void forgetWall(EntityID blueprintEntity);
	void forgetGoneWalls();

	/// Put down what a creature falling asleep has in both arms, in a bed or where it stands: a packaged thing as it is,
	/// an armful into storage within reach or onto the ground (ecs::storeOrDrop). What one hand holds stays in it. The
	/// delivery it was on ends, so whoever wants the goods, the sleeper too once awake, fetches them from there.
	void setDownForSleep(const ChainActor& actor);

	/// Clear colonist hands for two-handed pickup
	/// Stows items to backpack if possible, drops if not (2-handed or full backpack)
	/// @param colonist Whose hands they are: only their own tool stays with them
	/// @param inventory Colonist's inventory to modify
	/// @param dropPosition Position to drop items that can't be stowed
	void clearHandsForTwoHandedPickup(
		EntityID colonist,
		struct Inventory& inventory,
		world::WorldPoint dropPosition
	);

	/// Stow any held ONE-hand tool out of the hands (belt -> pack -> drop) so both hands are free
	/// for a two-hand armful (wood). Called just before lifting an armful at harvest/haul time so a
	/// crafted axe in hand doesn't block the pickup. A one-hand tool the belt/pack can't take is
	/// put in storage within reach, else dropped loose at `dropPosition` (ecs::storeOrDrop). A two-hand
	/// item already held is left alone.
	void stowHeldToolsForArmful(
		EntityID colonist,
		struct Inventory& inventory,
		world::WorldPoint dropPosition
	);

	/// Clear a single hand slot
	/// Helper for clearHandsForTwoHandedPickup - stows to backpack or drops
	/// @param colonist Whose hand it is
	/// @param handSlot The hand slot to clear (leftHand or rightHand)
	/// @param inventory Colonist's inventory for backpack storage
	/// @param dropPosition Position to drop items that can't be stowed
	/// @param handName Name for logging ("left" or "right")
	void clearHandItem(
		EntityID						 colonist,
		std::optional<struct ItemStack>& handSlot,
		struct Inventory& inventory,
		world::WorldPoint dropPosition,
		const char* handName
	);

	/// Hold for the action observers that the colonist started or finished the action.
	void reportAction(
		EntityID entity,
		const struct Action& action,
		ActionMoment moment,
		const struct Task& task,
		const struct Memory& memory
	);

	/// True when starting the action takes up work already begun: a Build on a blueprint with build work
	/// done, a Deconstruct of a structure whose teardown has begun, a Craft of a batch with a unit
	/// already made, or a cut of a part-cut thing.
	[[nodiscard]] bool continuesWork(const struct Action& action) const;

	std::vector<ActionObserver> m_actionObservers;
	std::vector<ActionEvent>	m_reportedActions;
	/// The creatures a `<kill>` killed this update, destroyed as it ends, each with who it was, which its entity no longer
	/// tells once it is gone.
	struct Killed {
		EntityID  entity = kInvalidEntity;
		MoverName who = kInvalidEntity;
	};
	std::vector<Killed> killed;
	struct GroundSpawn {
		std::string		  def;
		world::WorldPoint standing;
	};
	std::vector<GroundSpawn> spawns;
	/// Each creature an action holds still (`holds="target"`), with the creature doing it, as this system last ran them.
	std::vector<HeldTarget> held;

	/// Callback for item crafted notifications
	ItemCraftedCallback m_onItemCrafted = nullptr;

	/// Callback for spawning a crafted furniture output as a packaged entity at the station
	SpawnPackagedAtCallback m_onSpawnPackagedAt = nullptr;

	/// Callback for dropping loose units as a ground pile
	DropResourceCallback m_onDropResource = nullptr;
	DropResourceCallback m_onLayGearBy = nullptr;
	SetDownSpotCallback	 onSetDownSpot = nullptr;
	ThingGround			 thingGround = nullptr;

	EpisodeActCallback m_onEpisodeAct = nullptr;

	/// Callback taking a harvested or picked-up source from the world
	TakeSourceCallback m_onTakeSource = nullptr;

	/// Callback for removing a specific world entity by id (drained loose pile)
	RemoveEntityByIdCallback m_onRemoveEntityById = nullptr;

	/// Every loose ground pile by world key
	LoosePileIndex m_loosePiles;

	CutWork m_cutWork;

	/// Callback for decrementing entity resource count
	DecrementResourceCallback m_onDecrementResource = nullptr;

	/// Callback fired when a Build action completes a structure
	StructureCompletedCallback m_onStructureCompleted = nullptr;

	/// Callback fired when a Deconstruct action finishes tearing down a structure
	StructureDeconstructedCallback m_onStructureDeconstructed = nullptr;

	const construction::ConstructionWorld* constructionWorld = nullptr;
	WallHeldCallback					   onWallHeld = nullptr;
	std::unordered_set<EntityID>		   wallsHeldByControlled;
	struct CachedClosure {
		construction::SegmentId							 segment = 0;
		std::uint64_t									 version = 0;
		std::uint64_t									 doorSettingVersion = 0;
		// Shared, not unique: WallClosure is only declared here, and a shared_ptr's deleter is fixed where it is
		// made, so ActionSystem's implicit destructor needs no complete type.
		std::shared_ptr<const construction::WallClosure> closure;
	};
	std::unordered_map<EntityID, CachedClosure> wallClosures;
};

} // namespace ecs
