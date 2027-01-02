# Task claims

Status: Partly built, on main. [What is built](#what-is-built) draws the line; everything not built is
marked Planned where it appears.
Created: 2026-11-09
Epic: WOR-46 (goal-driven task generation), reservation phase

How colonists avoid working against each other. Goals generate a few hundred goal-level tasks
([Task Registry](../design/game-systems/colonists/task-registry.md),
[Task Generation Architecture](./task-generation-architecture.md)), and each colonist pulls work
by scoring options against its own Memory
([Colonist Task Arbitration](./colonist-task-arbitration.md)). Without claims nothing stops two
colonists from choosing the same tree, both fetching the last unit a recipe needs, or both cutting
toward one goal until it is over-harvested. Claims record what a colonist has committed to, on its
task, visible to every other colonist while it decides.

---

## What is built

Built:

- Claims on tasks (`Task::claims`, `instanceId`, `claimSeq`, `SuspendedWork`), the claim index
  (`ClaimIndex`), and its development-build validator.
- Chain claims for every chain shape that runs: harvest with carry-in, fetch from stock (pile and storage container),
  carry-in from possession, placement, the Craft slot, build-site clears, and need tasks.
- Remaining need at the root (`GoalTaskRegistry::remainingNeed`), read from the world, with its
  per-update cache (`RemainingNeedCache`).
- Carry-in from possession (the `carry_in` work entry, `source="carried"`), and the gathering's legs handing
  their cargo on (`nextGatheringLeg`).
- Batching: several cuts or pickups per trip before the carry-in.
- Provisions and equipment: a colonist's own food and tools are never cargo.
- Suspended records across a need, with the sleep release.
- The failed-route rule.
- The decision's options and queries reading claims, with `Reserved` and `NoRoom` rows in the decision trace.
- One work option per goal, item, and work entry, its sources ranked by the entry's source query and tried in
  rank order ([Reserved rows, and option dedup](#reserved-rows-and-option-dedup)).
- Hunger from the pack, bushes, loose piles, and storage containers, with eater urgency and making room
  to eat.
- Bumping by rung ([Bumping](#bumping)): a chain selected on a rung the ladder marks `bumps` takes a target's
  use or source share from holders on lower rungs who have not reached it. `low_mood` is the one rung marked.

Not built:

- The crafter's hold on a part-done craft, specified in
  [Interruptable Crafts](./interruptable-crafts.md). A crafter holds its station only through the
  Slot claim the `craft_at_station` chain's `do` names (`claims="slot"`), taken at selection, which goes with
  the task.
- Player-facing output beyond the task panel's workers, quantities, known-to colonists, and
  all-claimed status, the dossier's per-colonist list, and the trace's `Reserved` rows (see
  [Player-facing output](#player-facing-output)).
- sim-cli ([Sim CLI](./sim-cli.md)) and its scenarios.
- Idle-machine readings of the benchmarks under [Performance requirements](#performance-requirements).

---

## Model

A claim is data on the task that took it. When a colonist accepts work, its task records a claim
list for the whole planned chain: the source and quantity it will take, the station slot it will use,
the quantity it will deliver to a destination, the quantity it is bringing toward a goal. As
steps complete the task rewrites its own list (the source claim drops after pickup, the inbound
claim stays until deposit). When the task is cleared or destroyed its claims are gone, because
they were never anywhere else. There are no release calls and no timeouts.

A claim index (`ClaimIndex`) is derived from task data. It is a cache for lookups, is never saved,
and a development-build validator checks it against the tasks.

Assignment stays agent-pull. Colonists are autonomous and directed indirectly
([Game Philosophy](../design/game-philosophy.md)); there is no dispatcher. A colonist reads claims
while it scores options and never receives work from them.

Why not a stored reservation table: RimWorld stores reservations owned by (pawn, job) with a
stack count and a max-pawns limit, and still ships a periodic verify sweep plus a purge on load
because reservations leak when a job ends by a path that forgot to release. Oxygen Not Included
keeps item reservations as quantities on the item, unserialized and scoped to entering and
leaving a chore state, which is the shape adopted here. None of RimWorld, ONI, Dwarf Fortress, or
Factorio uses timeouts; a timeout releases work that is still legitimately in progress and hides
the leak instead of removing it. In worldsim's code a task ends at many clear sites (navigation
recovery, player control, action failures, arbitration switches); data on the task makes every one of
them correct without touching it.

---

## Vocabulary and scope

A **claim** is a short-lived commitment by one task: "this task will take 14 wood from that pile",
"this task will deposit 14 wood into that storage container". It lives exactly as long as the task, or the part
of the task that needs it.

**Ownership** is a long-lived stored permission: whose coat, axe, or bed a thing is, a work order
restricted to a named colonist. It filters what a colonist may target at all. What it means is in
[Ownership](../design/game-systems/colonists/ownership.md), and how an item keeps its owner in
[Items that are their own thing](./physical-stack-inventory.md#items-that-are-their-own-thing); this
spec only fixes the boundary and the query order (below).

**Possession** means goods carried by a colonist: hands, belt, or pack. Nobody else can take them,
so they need no claim on themselves; what they carry is a claim on where they are going (inbound,
in-flight). Goods stored in a storage container are not possessed. A storage container is a source like a pile, and taking
from it is claimed with a source quantity claim.

**Task** means the `Task` component (`libs/sim/ecs/components/Task.h`): one per colonist, the
current activity. A `GoalTask` in `GoalTaskRegistry` is not a task in this sense. Goals never own
claims; they are what in-flight claims count toward. Claims are owned by the colonist's `Task`
and by the suspended work records in its load (see interruption below), each under its own task instance id.
Planned: a crafting job's crafter would hold its station's slot without a task (see
[Craft binding](#craft-binding-planned)).

Every claim is keyed by the task instance that holds it, never by the colonist. RimWorld's later
"enroute" store for inbound counts is keyed by pawn, so ending one job drops the pawn's inbound
claims for a different job it still has queued; keying by task instance makes a colonist's current
and suspended work independent.

### Query order

A colonist deciding about a target applies, in order:

1. Discovery: the target is in its own Memory ([Memory](../design/game-systems/colonists/memory.md)).
   A colonist never targets something it has not seen. The one exception is storage the colony
   has placed, as a source for storage-to-storage transfer, for a craft's materials, and as food for a hungry colonist: it is common
   colony knowledge, gated by `ColonyStorageKnowledge` (any colonist remembers the storage container), and any
   colonist may use it. Storage containers are things the colony built, and transfer, driven by the item's
   priority in each storage container, should run reliably rather than wait for a colonist who personally saw the
   source storage container. The exception covers colony-placed storage only. Its cost is handled by the per-update
   memo under performance requirements.
2. Permission: `mayTake` (`libs/sim/ecs/Ownership.h`). An item somebody else owns is passed over, except by whoever
   hauls it for its owner ([Hauling what somebody owns](./queries-and-chains.md#hauling-what-somebody-owns)). What a
   colonist takes by name leaves out every owned item; a storage container's minimum and maximum count them. A bed somebody else owns is passed over by whoever would sleep
   in it. Work orders restricted to someone are planned.
3. Claims: what is left after other tasks' claims.
4. Scoring: (tier, score) arbitration.

Claims are colony-wide common knowledge for anything the colonist already knows about. A colonist
considering a tree in its memory sees that another colonist has claimed it, even if that colonist
learned of the tree separately. Claims never reveal targets: a colonist does not learn of a pile
because someone else claimed it.

### Target keys

Each claim's target (`ClaimTarget`) is a variant with one alternative per key space: a `PlaceKey` (the 0.1 m cell
and the definition themselves), an `EntityID`, a `GoalId`, a wild animal's `AnimalKey`, or a field's strip by its `StripKey`. No integer is read in two key spaces, and a target
holds only its own kind's key. Its constructors are typed (a `PlaceKey`, a `GoalId`, an `AnimalKey`, a `StripKey`, or `ClaimTarget::entity`), so a
bare integer is no target, and none builds an empty one: where there may be no target, it is a
`std::optional<ClaimTarget>` (`ChainTarget::claimedTarget()` for a place or an unresolved target).

The kinds:

| Kind | Key | Example |
|---|---|---|
| WorldKey | the Memory place key, `placeKey(point, defNameId)` (`ClaimTarget::place()`) | tree, berry bush, ground pile |
| Entity | `EntityID` (`ClaimTarget::entityId()`) | storage container, crafting station, blueprint, packaged item, colonist |
| Goal | `GoalTask::id`, as a `GoalId` (`ClaimTarget::goalId()`) | craft, storage umbrella, construction umbrella |
| Animal | `AnimalKey`, which outlasts its entity ([Wild Animals](./wild-animals.md)) | hunted deer |
| Strip | `StripKey`, the same however the strip is cut (`ClaimTarget::stripKey()`, [Ground state and strips](./ground-state-and-strips.md#cutting)) | 10 m of a field's row |

The place key is what a chain's target holds for a remembered thing (`ChainTarget::identity`), so claims on
remembered things use the key every colonist computes for the same object. A pile is both a WorldKey
(how colonists know it) and an `EntityID` (its `ResourceStack`); claims use the WorldKey, and
`LoosePileIndex` (below) resolves it to the pile entity.

---

## Claim kinds

| Kind | Counts | Target | Lifetime |
|---|---|---|---|
| Use | exclusive use, quantity 1 | WorldKey, Entity, Animal, or Strip | until the work on it ends (harvest done, item picked up). A strip's keeps its stretch alive: once no claim of the worker's is on it, the stretch ends, and what was done is joined |
| Source quantity | units to be taken from a source | pile (WorldKey), storage container (Entity) | until pickup or withdraw |
| Slot | one slot, optionally a numbered one | station, a foundation's builder spot (numbered); planned for bed, interaction spot | while the task that took it lives |
| Inbound | units to be deposited at a destination | storage container, station store, blueprint manifest | until deposit, or until the goods are dropped |
| In-flight | units on their way toward a root goal | Goal (with item) | until deposit, or until the goods are dropped |

The data on the task (`Task.h`):

```cpp
enum class ClaimKind : uint8_t { Use, SourceQuantity, Slot, Inbound, InFlight };
struct GoalId { uint64_t value; };

// built through ClaimTarget::worldKey, ::entity, ::goal; no default, no bare integer
struct ClaimTarget : std::variant<PlaceKey, EntityID, GoalId, AnimalKey, fields::StripKey> {};

class Claim {                   // built only through per-kind factories, typed by the key they take
    ClaimTarget on;
    uint32_t    item;           // 0 for Use and Slot
    uint32_t    count;          // 1 for Use and Slot
    uint16_t    slotNumber;     // numbered slots (builder positions); kAnySlot otherwise
    ClaimKind   claimKind;
};

struct SuspendedWork {          // one interrupted work task, kept across a need
    uint64_t instanceId;        // the interrupted task's id, kept so its claims stay its own
    uint64_t claimSeq;
    uint64_t rootGoalId;
    uint32_t itemDefNameId;
    BasicClaimList<2> claims;   // that item's inbound and in-flight, for the goods still held
};

// On Task:
uint64_t instanceId;            // assigned at acceptance, never reused
uint64_t claimSeq;              // acceptance order, for deterministic tie-breaks
ClaimList claims;               // BasicClaimList<4>; a chain holds at most three
std::vector<SuspendedWork> load;  // a record an item at most, in the order added
```

`BasicClaimList` is a fixed-capacity array with a count. Overfilling one is a programming error and
aborts in development builds. Both ids come from one counter on `GoalTaskRegistry`
(`allocateClaimSeq`): at acceptance a task takes the next number as its instance id and its sequence
alike; a task that takes over cargo or adopts a record keeps that record's older ones.

The factories fix the key space by their argument's type, so no claim can be filed where its queries never look:

- Use takes a `PlaceKey` for a remembered thing, an `AnimalKey` for a wild animal, a `StripKey` for a strip of a field, or an `EntityID` for any other entity.
- SourceQuantity takes a `PlaceKey` for a remembered pile or an `EntityID` for a storage container.
- Slot and Inbound take an `EntityID`.
- InFlight takes a goal id.

A target's `kAnySlot` is
its one unnumbered slot (a station) and conflicts with every slot on that target, numbered or not;
two numbered slots conflict only with themselves.

Inbound and in-flight look redundant for a haul but guard different limits. Inbound protects a storage container's
physical room (two hauls into one storage container must fit in it together). In-flight protects the goal's need,
including harvests that have not produced goods yet. A haul carries both; a harvest carries Inbound
only for the goods earlier cuts of its gathering already put in the colonist's hands. Inbound at a
station store or a blueprint is recorded but not read; the root's in-flight already bounds them.

### Built now and planned

Built, each by a chain that runs:

- Use on harvest sources (trees, bushes) and on packaged items being placed.
- Use on one exact item, by its id, wherever it is. It claims no source quantity: counts and takes by name
  leave out an item claimed this way.
- Source quantity on loose piles and on storage containers drained by storage-to-storage pulls or by a craft's fetch.
- Inbound at storage containers, crafting station stores, and blueprint manifests.
- In-flight toward storage, craft, and construction root goals.
- The craft station slot, from the craft's selection, held while its chain (`craft_at_station`) lives.
- A foundation's builder spots, one numbered slot on the blueprint each, from the build option's selection,
  held while its chain lives (Build and Deconstruct, below).
- Need chains claiming the food they walk to (Use on a bush, source quantity of one meal on a pile or
  storage container), so two hungry colonists do not converge on the last berries.
- Sleep claiming its bed (Use on the bed, `claims="use"` on the sleep step), from selection until the sleep
  or the chain ends, so one sleeper lies in a bed; the ground is a place and is never claimed. The claim is also what
  keeps two colonists from both coming to own a shared bed, since only the one holding it can fall asleep there.

Planned, none of which needs a new kind: medical slots,
Chain_Rescue's patient and medical bed, taming (on the animal's own key, as a hunt's Use claim is), slots on deconstruction, and colonist death and
incapacitation, which do not exist in `libs/` yet.

---

## Goal structure

Availability is computed per item at the root goal: the craft goal, the storage umbrella Haul
goal, or the construction umbrella Build goal. In-flight claims name the root. Child goals stay as
markers of which source kinds are open for an item (Harvest: cut a source that yields it; Haul:
fetch known stock of it, loose or stored), kept for a craft and a build site alike by `ColonySupply`
([provisioning model](./crafting-provisioning-architecture.md)), with no counters of their own: a Harvest and its sibling Haul see one need
and one in-flight total, and nobody re-cuts what a sibling task is already bringing. A deposit never
touches goals; each goal system retires the children whose item its root no longer needs on its own
poll. The construction umbrella names in `acceptedDefNameIds` the materials that are due (empty
while clearing or while a wall or opening waits on its host), and its remaining need is zero for
anything else, so goods are not carried to a site before it wants them.

The carry-in after a harvest is part of the harvest task, not a separate goal: the cut's chain
(`cut_and_carry_in`) goes on from the landed cut to its deposit in place, the way a haul's pickup
goes on to its deposit, so the cut yield never sits in the colonist's hands with no task and no
claim. Every way into a deposit (a pickup, a withdraw, goods already held, a landed cut) is the next
step of the same chain. So:

- There is no separate carry-in goal after a harvest, and construction has no per-material
  inventory-source Haul goals.
- A cut by a colonist forbidden to carry its goods in (`cut_and_leave`) holds Use(source) alone and sets the goods down where
  he cut them. No goal's need falls for it, so nobody is kept from goods at hand while he cuts; what keeps two choppers from cutting
  too much is a count, not a claim ([Cutting without hauling](./queries-and-chains.md#cutting-without-hauling)).
- Goals carry no `targetAmount`/`deliveredAmount`; the root's need and in-flight decide whether
  another cut is wanted.
- Craft fetch Haul children stay (they open fetch-from-stock), with no counters.
- One carry-in-from-possession option (the `carry_in` work entry) serves every root: for any root goal
  still wanting an item the colonist carries, offer to deliver it. This covers plain storage, and goods
  left over after a cut, an interruption, or a switch. The colonist's provisions and equipment (below)
  are offered to no root. The option is sized to the smaller of the
  cargo and the root's available need (remaining need net of other tasks' in-flight), and for a
  storage root also to the storage container's room for the item net of others' inbound.

### Provisions and equipment

A colonist's own food is its provisions and its own tools are its equipment, never cargo
(`carriedAsOwn`): no carry-in offers them to any root, a cut does not sweep them along with what it
lands, and a fetch does not count them as already picked up. Food or a tool is cargo toward a root
only while the colonist's task or suspended record carries it there: berries it was sent to fetch
from a pile or cut for that root, or a loose axe it picked up for a storage container, which its
Inbound names. Everything else a colonist carries is cargo for any root that wants it. So:

- a carry-in of food or a tool is sized to what its task or record carries toward that root, which is
  how a delivery on its way, or one a need interrupted, keeps going: the claims mark the goods as cargo
  and the carry-in keeps or adopts them;
- a cut toward a root counts as already carried only food an earlier cut handed on, and a landed cut
  commits what that cut landed plus that, never the colonist's own;
- a pickup of food or a tool commits what the pickup lifted, and a haul on its way to its source
  counts what the colonist already holds of the item as its own, not as goods already in hand: a
  colonist holding an axe picks up the loose axe it was sent for all the same;
- a deposit never takes more than the task carries, and takes from the pack before the hands, so the
  meal stays in the pack and a tool held ready stays in the hand.

A tool a cut's chain fetches for the cut
([A cut whose tool he goes for](./queries-and-chains.md#a-cut-whose-tool-he-goes-for)) is his own from the take on: it is
seated in a hand, on the belt, or in the pack, no weight counted, no claim or record carries it, and he keeps it when the
cut is called off. An armful wants both hands, so with every belt slot and pack slot taken, and no counted stack or
spare tool to go instead, he puts the tool down where he cuts two-hand goods, and goes back for that one before the next cut: it is still his, and nobody else takes it. A shared
one he used while he owns another of its type is the exception: set down, it is anybody's, and he doesn't go back for it.
Before the take a shared tool is one unit under SourceQuantity, on the pile or the storage container, and his own is held by its id under Use, beside the cut's own Use, Inbound, and In-flight: the four claims a
task may hold.

A tool on the belt is equipment the same way; nothing that counts carried goods reads the belt. What
the colonist would fetch or cut for a root nets out its cargo for that root, never its provisions
or equipment. Eating is not limited by this: a hungry colonist eats from its pack, cargo included, and a
record whose goods were eaten shrinks to what is left.

#### Cargo whose delivery ends

Claims end with the goods undelivered when the task is cleared or replaced by other work, when the
colonist comes under direct control, when a deposit puts in fewer than were brought, when a chain ends
holding goods, and when a suspended record is abandoned (below, Interruption). What happens to the
goods depends on what they are:

- A tool is set down. One lifted for a root never becomes the colonist's equipment by its claims
  ending: nothing would deliver it, and no one else could have it.
- Food is kept. It becomes the colonist's provisions, as food it carries under no claim always is: it
  eats it, and no carry-in offers it.
- Goods of any other kind, materials, go to whichever root wants them (Carry-in from possession), and
  are set down when none does.

Every such end notes the units the claims carried on the task (`Task::abandoned`, one entry an item,
which survives `Task::clear()`): `Task::clear()` notes what the task's own claims carry
(`Task::abandonCargo`), `Task::abandonRecord()` what a record's do, and the chain runner calls
`Task::abandonCargo` before it drops a chain's claims. A chain's claims on its goods are sized from
its plan until a take rewrites them, so of those only what it holds is noted: what it was handed, what
its takes lifted, and for a carry-in chain (`ChainGoal::carried`) the amount it planned, which it
carried from its start. After a put the runner notes the rest he holds of a material too, claimed or
not: a cut gives by its yield, so a bench that wanted one stick leaves him with two nobody ever claimed.
A marked cut (`cut_marked`) ends at the cut, with no claim on the goods and no put, so the runner notes a material as
a work chain's take lifts it too. What the claims carry of it comes off the note at the next update, so of a
gathering's cut only the rest is noted, and that stays with him while its bench or site is asking.
The AI settles the tools and the food among what was noted at the start of its next update, before anyone
decides (`AIDecisionSystem::setDownAbandonedCargo`), and the materials in the colonist's own next
decision, which is what knows whether anything takes them:

- a material a carry-in could deliver now stays with him, still noted, until a carry-in takes it on or a
  later decision finds no taker. Any other he sets down at once
  (`AIDecisionSystem::setDownUnwantedGoods`), all he holds of it beyond his claims, and decides again
  next update with what he has left. So goods a storage container no longer takes when he gets there go
  to another that does, or onto the ground beside it, and never ride in his pack for good;
- a tool, which `setDownWhenAbandoned` names, never waits for a decision;
- what is set down goes through `storeOrDrop`: into a storage container within reach that takes it, else
  onto the ground as a pile where the colonist stands, an ordinary source with no claims that any root
  can ask for, the root it was meant for included;
- of a tool only the count the claims carried is set down, taken from the pack before the hands and never
  from the belt, and never units the task's claims or its record carry, so the colonist's own tool
  stays with it.

What is somebody's own is no cargo: a thing he or another colonist owns is never counted, noted, or set down here, nor is
anything he wears. A thing he hauls by its id, another's or his own, is set down by `setDownWhatIsNotHisToKeep`, as soon as the haul ends ([Items that are their own thing](./physical-stack-inventory.md#items-that-are-their-own-thing)). A thing
with an id that is set down is the same thing where it lies.

So a marked bush's sticks that nothing takes lie beside the bush, and he goes on to the next mark. Sticks something takes
stay with him from mark to mark, since marked work outranks stocking, and go in after the last.

A note keeps where the goods were bound (`GoodsBound`): for storage or not, for goods pulled out of a storage container
which one that was, and for those and goods gathered for a minimum which one they are for (`boundFor`). A carry-in takes that on
again, and a pile they are set down in keeps the last (`ResourceStack::boundFor`).

Goods no work of his gathered (a dev verb's gift) carry no note and stay with him until a put of the same item.

Each kind of a load is noted by itself, so what one put leaves over is settled without touching the records of the rest.

One tool of those noted he keeps, when the work he turns to begins with getting one of that kind and he has none of his
own: it is his from there, and the rest are set down (`ActionSystem::keepLeftTool`).

The claims name only cargo the colonist holds. Units that leave him while the task lives come off its
Inbound and In-flight at once (`cargoGone`): what a deposit put in, and what an interruption put away
or dropped from his hands. So a unit already delivered or already on the ground is never noted as
well, which would set down as many again from what was his own. Units of an item are alike, so what an
interruption drops counts as the task's cargo first, up to the cargo its claims carry and no further:
a colonist who held one of his own and one for a root, and had one dropped, keeps one as his own and
leaves one as a pile, whichever hand or slot each was in.

Cargo that goes on under other claims is not abandoned. A gathering's next leg and a carry-in that
adopts a record take the cargo on: the old task's or the record's cargo is noted, and what the new
task's claims carry is netted out (`carryAbandonedOn`, in `AIDecisionSystem::acceptClaims`), so the
part a root no longer wants is settled like any other. A carry-in chain, which only a
`<work source="carried">` entry offers, has what its option plans to deliver netted out as it starts
(`AIDecisionSystem::startChainOption`), and holds that amount from then on. A record kept across a
need holds the cargo while the task it came from is cleared.

A deposit never takes goods out of the world. It takes from the colonist only what its target has room
for, and the rest never leaves the hand or slot it is in.

---

## Chain claims

What each chain claims at acceptance (named on its steps, the craft's station slot on its `do`) and when each
claim drops. Q is the
quantity the option was sized to.

### Harvest with carry-in (`cut_and_carry_in`)

Craft provisioning, construction delivery, and storage stocking.

| Step | Claims held |
|---|---|
| Accept | Use(source), Inbound(destination, yield, C) when C > 0, In-flight(root, yield, C + E) |
| Harvest completes | The task converts to its deposit leg. Use drops. In-flight and Inbound become its cargo, C plus what this cut landed, capped at its own in-flight and at the root's remaining need net of other tasks' in-flight. Nothing carried, or nothing still needed, ends the task and leaves the goods uncommitted. The colonist decides again at once (batching, below) |
| A further cut | The deposit leg hands its instance id and cargo claims to the next cut for the same root and item, which adds Use on the new source and raises In-flight by its E |
| A loose pile | The leg hands its cargo claims to a pickup of a known pile of the item for the same root, which adds SourceQuantity(pile, Q) and raises Inbound and In-flight to C + Q; it lifts Q and delivers C + Q |
| Deposit | all drop with the task |

C is what the colonist already carries toward the root: the cargo an earlier cut of the same
gathering handed on, or an adopted suspended record's (or, with neither, what it carries of the
item, unless the item is food or a tool, which is then its own), capped at what it holds and at the root's
available need (remaining need net of other tasks' in-flight). E is the source's most per cut
(`amountMax`; a pooled source gives at most that per cut too), capped by what still fits in the
colonist's carry and by the root's available need less C. Over-estimating only makes another
colonist briefly see less available; under-estimating would bring back over-harvest. Units landed
beyond the cap are carried uncommitted. A cut gives its whole yield: what the colonist can't carry
drops beside the source as a loose pile, a one-hand yield like a fell's overflow, an ordinary new
source with no claims. The cap reads the claim index, and the leg never commits more
than its own in-flight there: another colonist converting a cut in the same ActionSystem update read
that figure, so the two together never pass the need. The need itself is read from the world at that
moment.

#### Batching

A colonist gathering for a root delivers when one of these holds:

- its trip is full for the item: the room left is too little for another cut (below), or none (the
  cut shows NoRoom);
- what it carries covers the root's remaining need net of others' in-flight;
- it knows no source of the item that is ready, reachable, and not reserved. The plant it has just cut is one while
  its pool lasts, and so is the pile or the storage container he has just taken from, when more is wanted than he
  claimed of it: a further take there is the trip's next leg (`chainMatches`).

Toward storage these are asked of each item he could add, those he has none of included
([A load of several kinds](./queries-and-chains.md#a-load-of-several-kinds)). Toward a craft or a build site a trip is for
one item.

Until then the next leg for the same root and item, or for the same storage container, outranks the carry-in, as long as it is worth the walk and, toward
storage, no other work scores higher (below).
Of the cuts, piles, and stored goods known for one root and item, the one whose whole trip costs him least (less what
a player's mark on it is worth) goes first ([What a source costs](./queries-and-chains.md#what-a-source-costs)):
the walk and the work, a little less for goods already harvested. Within a tier the order (`EvaluatedOption::gatheringRank`, compared after tier and
before score) is: the carry-in the colonist has already chosen (2), then the cheapest source for the root he
gathers for (1), then every other option, the carry-in it has not chosen yet and the cheapest source of a fresh
trip included (0), then last a source that another known one for the same root and item beats (-1; as he sets out, a cut
whose work he puts at a better number than every cheaper source's stays at 0, and the score decides), and after that the haul to storage of the tool a cut open to him would fetch (-2,
[A cut whose tool he goes for](./queries-and-chains.md#a-cut-whose-tool-he-goes-for)). A pile is
offered for every root that wants the item, construction sites included. A pile known unreachable (a "no known
way" verdict in `SourceReachMemo`, or ground not connected to him) is no source and holds nothing back. A pickup
is decided again at once, like a landed cut, the trip's first included, as the price of a small source counts on
adding to it on the way. A first pickup that covers the need or fills his hands leaves nothing to decide.

With goods in hand he adds a source only when a unit from it costs him no more now, as a detour on the way in,
than it would if he walked his goods in first and came back for as much as he could then carry, from the best
source he knows. Toward storage, a load of nothing but food and tools aside, only sources that add little enough to his walk in count for
either: at most 100 m, and down to 23 m once his load covers all the container is short of
([What a source costs](./queries-and-chains.md#what-a-source-costs)). Otherwise it ranks last (-1) and he walks his goods in.

Toward storage he adds one only while it also outscores all other work he could do on its rung
([Storage](./queries-and-chains.md#a-trip-that-ends-for-other-work)). Otherwise his carry-in takes its place (1).

The source he is on his way to counts as 10 m nearer (the in-progress bonus read as distance), so he does not
turn round for one hardly cheaper.

A top-up cut (one toward a root the colonist already carries goods for) is offered only when the room
left takes at least the smaller of the source's largest yield (`amountMax`) and what the root still
wants beyond what is carried; otherwise he delivers. So a trip of ten taking cuts of three is walked at
nine rather than spending a fourth plant on one unit, and no tree is felled for a sliver of its wood.
A pile leg has the same threshold: room for at least the smaller of what the pile has left for him and
what the root still wants, so a gatherer with one unit of room does not walk to a remembered pile for
it; a pile too big for that room is passed over for the next one, in rank order, that fits. A cut for a storage container, the first of a trip included, also needs the storage container's room for the item,
beside what the colonist already carries toward it and net of others' inbound, to take at least the
smaller of the source's largest yield and what the storage container's rules still ask (the larger of what the item's own minimum and its category's
lack, less what is on its way, whatever its room): a storage container one unit short of full is not cut for with
a plant that gives three, which would leave two carried about.
A cut can still land more than fits (the first cut of a trip into a small pack), and the surplus drops
as a pile. A source that is regrowing, unreachable, or reserved is passed over at selection, so the
carry-in is taken as soon as no source is left.

Once he has chosen to deliver, he delivers, every kind of his load (`Task::chooseDelivery`). A delivery leg that a landed cut or pickup has just
become is open: the decision that follows weighs it against the next leg. Once a decision keeps or
selects a Haul past its pickup (`Task::deliveryChosen`), the colonist is no longer gathering for that
root: no cut or pile toward it ranks as a leg of the trip, and the chosen carry-in ranks above every
other option in its tier, so a source that regrows or is released on the walk in, or on the arrival
frame before the deposit starts, does not turn him back. This holds for any delivery past its pickup,
plain pile-to-storage hauls included: once kept, an `opportunistic_work` haul to a storage container outranks every
other `opportunistic_work` option until it is deposited. A build-site clear brings nothing toward a need and is never a leg of a
gathering. While it gathers, the colonist's in-flight toward the root covers what it carries plus the
cut it has accepted, so another colonist does not cut what those cover, and the cargo moves from task
to task under one instance id with no window in which it is uncommitted (`handOverCargo`, then `ChainStart::handed`
for the next leg's chain). A chain's leg handed cargo that does not run ends under the
cargo's instance, so its end retires the cargo's claims from the index (`ActionSystem::endChain`, `ClaimIndex::append`)
and the goods stay carried for the next carry-in. A need that interrupts the
gathering, or a chain's pull, keeps the goods as a suspended record (below), which the next cut or the carry-in adopts. Cargo passes only
from a gathering chain to a gathering chain's leg for the same item (`nextGatheringLeg`). When the next leg toward the same
storage container is for another item, the goods become a record of the load instead (`suspendGoods`) under the claims they
had, and a suspended record is adopted only by a
gathering leg toward its root, item, and destination (`recordToAdopt`).

### Fetch from stock (`haul_from_pile`, `haul_from_container`)

Loose pile to storage, loose pile to a crafting station store (craft fetch), loose pile to a build
site, and storage container to storage container (storage-to-storage pull, source is a storage container Entity).

| Step | Claims held |
|---|---|
| Accept | SourceQuantity(source, item, Q), Inbound(destination, item, Q), In-flight(root, item, Q) |
| Pickup or withdraw | The pickup asks for Q (its SourceQuantity; a pile pickup that took a gathering over delivers its cargo with it). SourceQuantity drops. Inbound and In-flight become the units lifted, capped at Q. A pickup that lifts nothing ends the haul at the source. Arriving at the source or the destination already carrying the item as cargo skips the pickup and rewrites the same way, to what is carried; food or a tool of the colonist's own is not cargo ([Provisions and equipment](#provisions-and-equipment)), so the colonist picks up all the same |
| Deposit | Inbound and In-flight shrink by what the deposit put in, and the rest drop with the task. A load for storage, food and tools aside, puts in what the container is short of, if anything, and of the rest what would not score better elsewhere (`mostToPutIn`). What it keeps is claimed toward the other only at his next decision. The records of the rest of his load keep their claims. Cargo the deposit left is abandoned ([Cargo whose delivery ends](#cargo-whose-delivery-ends)) |

Q for a pile is the smallest of the root's available need less the colonist's cargo for it, what a
pickup would lift now (`pickupUnitsThatFit`, the rule the pickup itself takes by), and what the pile
has left once others' source claims are taken out, so a colonist already carrying something claims no
more of a pile than he takes off it. Q for a storage-to-storage pull is the smallest of the source storage container's
drainable quantity (stock above the item's own minimum and its category's) less others' source claims (for the
category's, those on any item of it), the destination's want
and room, and what a withdraw would lift now; the pull is offered only while that is at least one
unit. Two pulls cannot drain a storage container below its minimum together. A fetch for a craft or a
build site is sized the same way, except that the source's minimum keeps nothing back from it
(`ecs::leavesMinimum`): its Q comes out of everything the storage container holds. A work chain's query reads the
stock its goal may take (`AIDecisionSystem::storageContainersFor`), claims the source storage container by entity, and
its withdraw rewrites Inbound and In-flight to the units lifted, capped at Q, the destination's need not read
again (`ActionSystem::doStepDone`).

### Carry-in from possession (`carry_in`)

The colonist already carries the goods. Accept records Inbound(destination, item, n) and
In-flight(root, item, n), n sized as above; deposit ends the task. A load of several kinds is one carry-in after another at
one visit, each adopting its kind's record while the other records for that storage container stay. Metered deposits keep the rules
from [Crafting & Material Provisioning](./crafting-provisioning-architecture.md): the colonist
deposits exactly what is needed, and the rest holds no claim: another taker gets it, or he sets it down
([Cargo whose delivery ends](#cargo-whose-delivery-ends)).

A two-hand armful kept this way, or left when its root is gone, fills the colonist's carry, so every
haul and cut reads no room. A colonist about to idle, by wandering or by gathering food, while holding a
two-hand armful that no root it knows wants (no carry-in of it is offered; one to a destination it believes it cannot reach is not) puts it down where it stands through the drop path, which
merges it into a pile at the spot (`AIDecisionSystem::putDownUnwantedArmful`); the pile is an ordinary
source with no claims, hauled once a root wants it. A carried
packaged item is never put down as a pile (`place_packaged`, below).

He also puts it down before he starts work that does not move it, wanted or not (`putDownArmfulFor`). Marked cuts are
committed work and stocking is not, so the wood of the first marked tree would otherwise be in his arms until the last was
felled. A cut or a fetch of the same item for a goal keeps the armful, which goes in with what it adds, and so does any leg
toward storage, another kind's put included, for an armful that was itself for storage, while a carry-in to storage can
still take it. Work on the rung of its
carry-in to storage never comes to that: goods he holds for storage, on his record or noted as abandoned too, are brought in before it
(`AIDecisionSystem::weighTopUps`).

### Place a packaged item (`place_packaged`)

The placing chain names Use(packaged entity) on its lift, which its `have` runs only while the
colonist neither carries the item nor finds it already at its spot, and on its install. Both are one claim, taken at
selection unless he carries the item; the lift completing releases it, since a carried item is possessed, and an item
already at its spot is held from selection to the install's end. The placement target is fixed on the packaged item, so
no slot is needed.

A carrier whose decision picks anything but placing the item it carries, or a need that leaves the
hands free, sets the item down where it stands, still packaged and no longer carried
(the set-down hands rule, `AIDecisionSystem::setDownCarriedPackage`): its placement was cancelled, its target became
unreachable, or other work outranks it. One who chooses sleep carries it to his bed and sets it down by the
same rule as the sleep starts (`ActionSystem::setDownForSleep`). Once a placement is offered again, a colonist picks it up from
there. The pickup is offered only while the placement target is reachable, so a carrier with no way to
the target does not pick the item up again only to set it down. An install under way is not interruptable, but one whose
placement was cancelled meanwhile, or given another spot or turn, installs nothing when it ends
(`ActionSystem::applyInstall`): the item stays packaged, set down beside him if he carried it, and a new spot or turn is
offered as any placement is.

### Craft (`craft_at_station`)

Provisioning (harvest with carry-in, fetch from stock, carry-in from possession) takes no station
claim; any number of colonists may provision one order in parallel through in-flight claims. The
colonist that selects the craft itself records Slot(station) at selection, named on the `craft_at_station` chain's
`do` (`claims="slot"`), so two crafters do not walk to one station: a second colonist sees the craft option as
Reserved, "station in use by Alice". The slot lives as long as the craft's task: if the crafter switches to a need before the craft
starts, the slot goes with the task and the station is free to anyone. (The Craft action itself is
not interruptable once it starts.) Planned: crafts become interruptable and a crafter keeps the
station for a unit it has started ([Interruptable Crafts](./interruptable-crafts.md)). The optional
output deposit is a carry-in from possession.

### Chain_Rescue (planned)

Use(patient), Slot(medical bed). Pickup drops the Use; the bed slot stays until deposit.

### Build-site clear

A foundation clears its site through marks ([Colony orders](./colony-orders.md#region-marks-clearing-through-marks)):
the site marks each thing on its footprint, and the marked cut (`cut_marked`) names Use(source), taken at selection and
ending with the chain. It removes the thing and brings nothing toward a need, so it has no in-flight, takes no cargo
over, and is never a leg of a gathering. Each mark is its own goal, so two colonists never cut one thing, and several
clear one site, each his own. What the clearer can't carry lies where the tree stood, on the site, and
what he then lets go of lies where he stands. The game's planner lays goods on a footprint only when they are cut or let
go of there and the foundation is still clearing or awaiting materials (`sitesBeingCleared`, `DropResourceCallback`);
every other drop goes off it, as does one on a foundation under construction, where nothing marks it any more, and one on a
part of a floor being taken up.

A loose pile on the footprint, or a placed thing that can be carried (a stone), is left for the deliveries while the
blueprint still needs its material. Any other, and a thing somebody owns whatever it is, gets a Carry off mark, whose
work (`carry_off_marked`) lifts an armful under SourceQuantity(source), carries it to the mark goal's destination, and
drops it there; a big pile takes several trips, or several colonists. It never holds the site in Clearing, so materials go
on arriving, and building waits for it. Once lifted the load has no claim: it is the chain's own cargo
(`ChainProgress::carriesOff`), noted as abandoned when the chain ends short, so he sets it down at his next decision. The
mark goes as soon as the pile is off the ground, and he carries the load on all the same; only a critical need or a higher
rung, a failed route, the site cancelled, or Clear site switched off stops him. Somebody's own thing is lifted by whoever
does the work (`TakeSource::setsAside`) and stays its owner's, as one hauled to storage does.

Where it goes down is `GroundOffSites`: 0.5 m past the nearest edge that leads to ground off every unbuilt site and
every floor being taken up, and every built door's doorway, a courtyard in one of them counting as part of it, that a mover can stand on and walk to from
the pile, off built floors and with no built wall between where there is such ground. Out of a doorway, a built floor is as good. It is found from the outlines and the
nav mesh when a thing is first marked, and again when the structures change or, where there was none, when the mesh does.

A foundation is built on bare ground. As it enters construction (`ConstructionSystem::bareSites`),
every placed static still on its footprint (the freestanding grass, a rock) leaves the placement index
with nothing to show for it; what could be carried is gone by then. A foundation the dev tools complete at once is bared
the same way, trees and bushes included, and what could be carried, crates too, is set down beside it, since nobody worked it.

A packaged item lying on the footprint is carried off by `carry_off_crate`, which holds Use(target) until it is lifted, as
its placement does, so the two never fetch it at once. Only a colonist who has seen it there is sent for it. He carries it
to its end as he does a load, stopped by the same things. It is set down by the rule a colonist setting one down uses:
walkable ground off every unbuilt footprint, but for the one he stands on while that is still being cleared, a part of a
floor whose work hasn't opened among them, where it lies beside him and is marked again. Its placement,
if it has one, is unchanged. "On the footprint" is read from the item's position, while the app's set-down rule keeps its whole ground
off (a box north of the position), so an item whose position lies just outside an edge on the +y side is left in place.
Two are left where they are: one a colonist carries for another job, and one whose placement is on the footprint (it is
installed there).

The footprint here is the foundation's ring (`FootprintBounds`), as it is for the clear gate, the
site's marks, and the drop planner. A point is on the footprint when it is inside the ring
or on its edge, with the ring's bounding box as the broad phase. The clear gate and baring the ground
ask more of a placed thing (`FootprintBounds::overlappedBy`): it is on the footprint when its position
is, or when one of its colliders, as the nav mesh cuts it with its 50 mm pad, meets the ring, so a
tree whose centre stands just outside with its trunk over the edge is cleared, and one whose trunk
stops short of the edge is left, even if its canopy hangs over. The site marks exactly what the gate
finds, inside or reaching over, so the work offered is the work the gate waits on. For a
foundation that is not a rectangle (an L, a diagonal strip), the ground inside its bounding box and
outside the floor is neither cleared nor bared. The nearest edge of an L can be the inner one that
opens onto the notch.

### Build and Deconstruct

A foundation takes one builder a spot. Its Build umbrella carries `builderSpots`, the points its
builders work from, spaced round the ring and round each hole, 0.5 m in from their own edge (along the
bisector at a corner, on the ring where that would not be inside; `construction/BuilderSpots.h`), never
nearer each other than `builderSpotMinSpacingMeters` round a hole: where the floor between two rings is too
narrow for a spot of each, one moves along its ring or is left out. The count is from `constraints.xml`
`builderCapBase`, `builderCapPerSquareMeter`, and `builderSpotMinSpacingMeters`. They are set as the goal turns
Available and kept until it stops being Available, so an index names one spot for that whole time.

The `build` work entry's option on such a goal is for one spot, its source, picked by the `builder_spot`
query (`<from goal="spots"/>`) at each decision: the spot the colonist already holds on that goal first, so
a builder mid-walk or mid-work never hops, then the free spots (no other task holds their slot) nearest
first. A spot serves when `nearestPathablePoint(spot, agentRadius)` gives a stand point that
`construction::standServesBuilderSpot` accepts, and the colonist can get to that point; one that doesn't
serve is passed over for the next, in the same decision, and the first that serves is taken. With more than
one spot, the stand point lies within `construction::builderSpotSlack` of its spot (less than half the
distance to the nearest other spot), so two spots never share one. A lone spot has no other spot to share
with, so its stand point must lie on the floor or no further off its edge than half
`builderSpotMinSpacingMeters`; at the shipped values (one spot, plus one per whole 10 m2) every foundation
under 10 m2 has exactly one spot, so that is a common case. A lone spot with no stand point that passes is
never offered, and its site waits. The same test holds a running build (`ActionSystem::builderSpotLeft`),
so the query never takes a spot the build would end, and a builder walking to a spot that fails it is
not held to it (`AIDecisionSystem::workRefused`). The stand point depends on the spot and the colonist's radius, not on who asks, so
it is worked out the first time a colonist of that radius needs it in an update and shared with every
colonist of that radius deciding later in the same update (`queries::BuilderStands`); whether he can get to
it stays his own test. The chain's source is the spot (its key the spot's index), walked to at its stand
point, and the build step's `slot` claim holds `Claim::slot(blueprint, index)`. With no mesh yet, the spot
itself is the target and no test is asked. A builder deciding again keeps the task only for the same spot
(the running chain is the option only while its source is the same spot, less than half a metre from where it
lay), and his own spot comes first only
while its index is one the goal has now, so a stored index the goal no longer has (it left Available and
came back with fewer spots) is never read and the decision is a fresh pick.

With every spot held by others the option reads Reserved and names the holder of the first of them, as a
taken station does, and the colonist takes other work. With spots free but none serving him it is NoSource. The slot is
released only by the task going away (finished, replaced by a need or other work, or its route failing,
which leaves only carried goods indexed); no construction code releases it.

A Build goal with no spots (a wall's, an opening's, or a foundation's when no construction world is
wired, as in headless tests) caps no builders: any number work it, and it takes no claim. A wall's goal
carries instead the sides of the wall a builder may stand on (`GoalTask::wallStands`,
`construction::wallStands`): both, unless completing the wall closes a loop of built walls, and then the
sides that open onto open ground or onto a room joined to it through built doors (a room whose only
openings are windows or door blueprints has no way out), or both again when neither does.
`ConstructionSystem` sets them as the goal turns Available and works them out again on the frame after
a segment or an opening is built, added, or removed. A builder walking to the wall takes the new sides at
his next decision; one already at work there keeps working until the completion check below sends him
round. A builder takes the side whose stand point is nearest, among those he can get to. A side's stand
points lie off the wall's line by half its thickness, the builder's radius, and 0.1 m, beside its middle
first and then toward each end, held a stand offset short of either end; the side's point is what `nearestPathablePoint(point, agentRadius)` gives
for the first of them it serves: on that side, no farther from that stand point than that offset, and
level with the segment, never across its line or past its end, and not in the room the wall would shut in (`construction::WallStand::serves`,
`ecs::wallStandPoint`; worked out once per site, side, and radius in an update,
`queries::BuilderStands`). The sides are the `builder_spot` query's candidates for a wall's goal, and a
side is no slot. With none, the option is NoSource, and when no allowed side can be stood
on at all by a builder of the default radius, the selected wall's panel, which asks the mesh itself,
reads "No ground to build from" (`ecs::noGroundToBuildFrom`).
With no mesh yet the stand point itself is the target. A wall's goal with no construction world wired
has the nearest walkable point to its centre as its one target. An opening's Build, and a Deconstruct
of a built wall or a window, is worked from a stand point beside the built wall the target lies in, and a
built door's Deconstruct from its doorway (below). Deconstruct takes no claim either.

A wall whose work reaches its total completes only on a tick in which time passes and nothing holds it
(`ActionSystem::clearWallToComplete`; what it would close is worked out once per topology change,
`construction::WallClosure`). Four things hold it, and while any does nobody is moved. In the region it
would shut in (`WallClosure::shutsIn`: the side with no way out, when the other side has one; another
sealed room elsewhere is not its): a builder of it (a colonist whose build chain raises it, at work or
walking there; `ActionSystem::raisedBy`), whose whole chain ends if he is at work, so that he decides again and
goes to a side it allows (`ecs::wallStandPoint`, more than his reach from the wall's line where there is such a
place, since a walk ends within reach of where it goes); a colonist not under the player's control whose build chain raises another wall, his work left going (waited for until that work ends, his route
not found wanting); and anyone else not under the player's control who is on the way out. And a
colonist under the player's control in its band (the band `WallCollisionSystem` pushes out of once it is
built), which raises one "Wall waiting" toast naming them as the hold begins, and again only after a
release. On the way out means a task under way (its route not found wanting) whose point, the one its
current leg walks to (`Task::targetPosition`: a wander's point, a need's source, a work stand, a haul's
pickup, or the deposit for a carry-in of goods already carried), or a later leg's (a haul's deposit, a
packaged item's placement), is not shut in. Someone whose task keeps them inside, with no task or one
whose every point is inside (crafting, eating, or sleeping there), is not waited for, and neither is a
colonist under the player's control who is inside but not in the band. While it waits, the Build action
is interruptable, so the builder may be taken away as from any interruptable work: by a higher tier, or
a same-tier option that wins its hysteresis margin. Once nothing holds it, any other colonist in the band
steps out of it as it completes, to the allowed side he is on, or to the allowed side when he is on the
other. The dev tools' free build and forced completion do not wait.

A site ordered demolished takes no more build work: a build action on it ends on the next tick it
would add work, before it could complete, and a builder still walking there starts nothing on arrival.
Either way the build chain ends and the colonist decides again (`ActionSystem::advanceWork`, and the
`<work>` start's guards ending the chain with no refusal, the same path a blueprint removed mid-build
takes). From the next decision it is no longer offered as build work, though its Build goal stays
Available until `ConstructionSystem`'s next pass removes it (the offer gate: a `<work>` is offered only
where its guards let it start), so no colonist selects it again and no builder spot on it is taken; a
builder walking there is not held to it against lower rungs either (`AIDecisionSystem::workRefused`). A
builder carries nothing for a build, so nothing is stowed or dropped.

#### Where a delivery is put down

Materials for a foundation or a wall still to be built go down anywhere in its area, at the place nearest by walk
that the colonist can get to (`DeliveryStands.h`). A colonist already on the foundation puts them down where he
stands. Otherwise, as he sets out, he takes the nearest point of the area by straight line, up to 30 points round a
foundation's edges and its holes', half a metre in (along a wall, its line, half a metre in from each end), and the
site's own place, and asks one route for all of them (`Task::sourceChoices`): it ends at the first it reaches. Each
place is where his disc stands clear beside the point, on the point's side of every built wall, and points on ground
not joined to his are left out. So a middle he can't reach doesn't close the site, nobody hands goods through a
finished wall, and two haulers each go to their own side. A hole is no part of the area. A wall too short to have a
place of its own clear of the built wall it leaves is delivered to past its free end, within a disc's width of that end. Only a site with no such place on
his ground is delivered to from whichever side of a wall there is room to stand beside its middle; a place in a room
with no way in counts as one, so a wall that short in there waits for a door.

The site is offered while one of these can be stood at, and who can supply it is read the same way. A site with none
for the ground he stands on is kept as such (`DeliveryReach`) until the mesh or the construction changes, and meanwhile
only the point nearest him is asked about. A route that fails for all of them puts its verdict on the site. One that fails
later, for the place chosen, or a walk held short of it, rules out that place alone, the middle like any other
(`SourceReachMemo::TriedPlaces`), and his next decision asks for the others. Held by another
mover he rules out nothing, since that one moves on. With none left he makes for the middle, and
failing there puts the verdict on the site. The places he tried are kept until then, or two minutes after the last, apart from the
verdicts: those lapse as the ground changes elsewhere, and he would go between the same few places for ever. An opening
takes its materials at its own place, below; so do storage containers and stations at theirs.

An opening's place, and a built wall's own, is on the wall's centreline. In a built wall that is inside
the band, where no route ends: its delivery, its Build, and a Deconstruct of it or of the wall are routed
to a stand point beside the wall (`NavigationSystem::standPointsBeside`): one on each side, straight out from
the target to where the colonist's disc clears every built band, both asked of one route each time he
asks, so the answer is the side he can get to as he now believes, and a wall he learns on the way sends
him round to the other. The target stays the opening or wall (`Task::obstructedTarget`); he is judged
there standing at the stand point. With neither side clear, the route fails with no stand point.

A target on the floor against a built wall's face (a loose pile, an item dropped beside it) is not inside
the band, but his disc does not fit there either. It is routed to the nearest point on its own side where
the disc clears the wall, within a disc's width, and judged there the same way; a need's source gets that
point when it is chosen among several. With no such point the route fails with no stand point, and a source
is no source.

A built door's centre is walkable, so a door ordered demolished is worked from the doorway. An opening on a wall
still a blueprint is not inside anything solid, so its delivery goes to its own place; once the wall is
built, the next route asked for it finds the band and its two sides.

### Need chains' claims

A need chain's claims are named on its `do` steps. `human/fetch_food`'s take claims Use on a bush, or SourceQuantity
of one meal on a pile or storage container; `human/eat_a_meal`'s own steps take none, since food in the pack is possessed;
and `human/gather_food`, an idle row's chain, claims its bush the same way. Drinking takes no claim from unbounded
water. Sleep claims Use on the bed it walks to and none on the ground. Relieving claims Use on the toilet it walks to and
none on the ground.

A hungry colonist with no food in its pack asks one query (`human/food_to_eat`, the `human/fetch_food` chain's),
which weighs each food's distance against its quality ([Food preference](./queries-and-chains.md#food-preference)): a ready harvestable whose yield is edible, a loose pile of an edible item it remembers,
and a storage container the colony knows (the `ColonyStorageKnowledge` rule the storage-to-storage pull uses) that
holds an edible item; a packaged storage container is no source.
Food already in the pack is eaten first with no search. A storage container's own minimum does not keep its food
from a hungry colonist; stored food is the buffer between harvests. One meal is what takes the need
to 95, where the eating stops, at the item's nutrition, at least one unit (with Berry at 0.3 nutrition, two berries
from 35% hunger, three from 30%), capped by what a pile or storage container has left
for this colonist; what the pack holds does not size it. It is sized again whenever the colonist
re-decides and keeps the task, and its claim on a pile or storage container follows. A hunger task does not re-decide
the moment its need turns critical (the crossing-into-critical trigger is skipped while the colonist
already serves a critical need, and the hunger task he is on now is one); his next decision on the
0.5 s interval re-sizes the meal. Between two foods in one storage container at the same distance, the
lower item id is taken first. A bush is cut whole, because a cut gives what it gives; a pile or storage container
gives the meal and no more, because stored food is the colony's and anything taken past the meal
would become one colonist's provisions, out of everyone else's reach. The pickup or withdraw meets the meal chain's
`have`, and the chain goes on to a place to eat and eats there, the way it does after a harvest.

A full pack never stops a colonist eating, whatever kind the source is. No room is checked when the
food is chosen; the take itself (the cut of a bush, the pickup from a pile, the withdraw from a storage container)
starts by making room, at the source, through one rule (`ecs::makeRoomToEat`, in `FoodServices.h`). Without it a
cut into a pack with no room takes nothing, the bush stays ready, and the colonist picks it again
forever. Making room frees what limits the take and no more than the meal needs, and never costs a
tool (equipment) or food:

- a slot (the pack has no stack room for the meal): the pack's last stack that is neither a tool, food, nor
  somebody's goes whole; if only tools and things somebody owns hold the slots, one moves to a free belt
  slot or a free hand, which keeps it. A shared tool a suspended record carries moves only when nothing
  else can, and then to a free hand, never the belt, where its record would lose count of it; with no hand
  free it is set down, since eating comes before the delivery;
- weight: just enough units of such goods to carry the meal (or what the slots let in), from the pack's
  last stack first, then the hands; tools weigh nothing as cargo and are never touched. With no such goods
  left, a garment of his own in the pack, then one in a hand, moves to a free belt slot, where it weighs nothing as cargo;
- goods under no claim go before cargo a suspended record carries, which goes only when nothing else
  can.

What goes is put in a storage container within reach (1.5 m, with no wall between) that takes it, else dropped as a
pile where the colonist stands (`storeOrDrop`); a record that loses goods this way shrinks to what is
left before the next index rebuild. A bush's cut still lands whole: the room made covers the meal, and
the rest of a cut that doesn't fit drops beside the bush as a pile. If every pack slot holds a tool or a
thing somebody owns and the belt and hands are full too, or his own clothes weigh all he can carry and the
belt is full, no room can be made: the take lifts nothing and he picks the source again. That is a known limit. Gathering food into the pack is idle work, not a meal: it makes no room, so it is
offered only while the pack holds no food at all and has room for one unit of the yield (with no room
it shows NoRoom).

What a pile or storage container has left for a hungry colonist is its live count less the shares of eaters at
least as urgent. Work claims on food (a haul of berries to a storage container, a pull between storage containers, a craft fetch)
never hold it: the hungry colonist takes it, and a hauler that arrives after finds less or nothing,
and its empty pickup ends the haul (or, re-deciding first, it sees the pile taken and lets it go).
Such a held source still comes after a free one, as for bushes.

The regrowing-food wait is the food query's wait (`QueryEvaluator`): when the query passes every food it
knows over (every bush regrowing, every pile or storage container taken), it is not walked again until the first
bush is ready or what it read changes: the colonist remembers or forgets a world entity, a route verdict comes or
goes, a storage container changes, or (when a source was passed over as taken) the claims do. A storage container
that gains berries, or a pile that appears, is found at once. The decision answers a bush's regrowth once a
decision for the need's query and the gather-food row's alike. The colony's storage containers are listed once and
listed again only when one changes (`AIDecisionSystem::storageContainers`, told by `ecs::storageChanged`).

A hungry colonist reads a bush, pile, or storage container share as an eater's only when the holder is a hunger
task (not the idle gather) at least as urgent: a tier no higher a number than its own (lower tier
wins, equal tiers keep first-come). Such food is taken: the search passes it over, and if nothing else
is found the Hunger option reads Reserved, naming the holder. Any other holder (a less urgent eater, a
work claim such as a cut toward a goal, or the idle gather-food option) only holds the food: it is
still the colonist's to take, but a source nobody holds is preferred when one is reachable and ready,
so the search passes over a held source and comes back to the nearest held one only when nothing free
is left. Both colonists then hold it; whoever cuts first gets the yield. The gather-food option is
idle work and gives way to any holder, so it takes the nearest free bush.

The less urgent eater is not flagged. At its next decision it sees the source held by an eater at
least as urgent and looks elsewhere; if it reaches the bush first it eats, and if it arrives second
the bush pays nothing (gone or regrowing), its task ends, and its next decision passes the regrowing
bush over like any other, so it never loops on it. Colonists can starve only if they never find food:
food reads as taken only when another colonist at least as hungry is about to eat it, for one meal or
one harvest.

---

## Availability

Every count is in items, except a storage container's slots. Self-exclusion applies to all of it: when a colonist
evaluates, every claim it holds is left out (`ClaimExclusion`, by the holder's colonist): its current task's,
its suspended records', and those of a job held for it while it dresses, so the work it is doing does not read as taken. Without it, every re-evaluation
would see its own target as claimed and its own in-flight eating the remaining need, the option it is
executing would vanish, `isSameTask` would fail, and the switch path would clear the task.

- Root available (item) = remaining need (item) - in-flight (root, item) (`GoalTaskRegistry::needLeft`, and
  `RemainingNeedCache::left` within an AI update). Toward a storage container whose category has a minimum or a maximum, what
  is in flight of the category's other items counts against the category's (`arrivingAt`).
- What a colonist would still go and get (fetch or cut) also nets out what it carries of the item
  toward that root (`offerWork` for the work entries, through `netOfOwnCargo` and `carriedToward` in
  `WorkServices.h`): its own goods are already on their way. Whether it cuts
  more before delivering them is the batching rule above.
- Source available = live quantity - claimed quantity, for source quantity claims; a Use target is
  available when no other task holds it. Use is exclusive for every cut, clears included: several
  colonists may clear one site, each its own plant.
- Destination available, station store or blueprint: the store is sized to the bill of materials or
  manifest, so root available is the capacity check.
- Destination available, storage container (item X) = room in X's own stacks (its existing partial stacks
  plus the slots its own inbound already opens, less inbound X), plus (free slots - slots promised to
  all inbound) x stackSize(X). Inbound at a storage container is converted to slots per destination: each inbound
  item first fills its own partial stacks, the rest needs ceil(rest / stackSize) slots. Different
  items share the storage container's free slots, so three hauls of three items cannot all count on the same last
  slot. The tail of a slot promised to X counts as room for more X; only other items lose it
  (`StorageContainerRoomCache::roomNetOfInbound`). A colonist's own inbound is left out, but a pile or a cut he would
  fetch also leaves the slots that goods of other items he carries there will take (`slotsForOtherCargo`). A carry-in or
  a put leaves none: with two items on him and one slot, each would make way for the other and neither go in.
- A harvest toward a storage root is offered only while the storage container has room for at least one unit of the
  yield net of others' inbound, though it holds no inbound until its cut lands.

An option's quantity is the minimum of root, source, and destination availability and the
colonist's carry. Equivalent to ONI's remaining need = target - stored - outstanding in-flight.

### Remaining need

Remaining need is target minus what has landed at the destination, per item:

| Root | Target | Landed |
|---|---|---|
| Storage umbrella | to haul known stock: the nearer of the item's configured max and its category's, or physical room when neither is set; to stock by harvesting: whichever of the item's own minimum and its category's lacks more, each its max when that is lower, and never past either max | stored quantity of the item in the storage container, and for a category's number of everything under it, taken or not |
| Craft | the station's next job's bill of materials; for an input that takes any one of a group, the item the job settled on, or while it hasn't, each item there is enough of | station store contents |
| Construction umbrella | the blueprint manifest, for materials that are due | `delivered[]` |

Storage need is bounded per item, by its category's max, and by the storage container's slots through the destination check above, so
per-item needs cannot sum past what the storage container holds. Either storage target is also capped by the storage container's
physical room for the item, and a loose haul stops at the nearer max, as does a deposit, which
keeps the surplus carried. A rule naming the item gives it its priority in place of its category's
(`StorageConfiguration::governingRule`), and numbers of its own. The category's minimum and max are totals over
everything under it, and hold beside an item's own (`StorageLevel`, `StorageLevels.h`). An item and a category have one
rule each at most, and no max is no limit. Setting an item's rule leaves its category's as it was, and an item
at its taken category's priority with no numbers has no rule of its own, whichever was set last
(`StorageConfiguration::setRule`). A category that isn't taken still has its three values, kept apart from the rules:
setting them takes nothing, moves the items taken in it that were at its old priority to the new one, and its numbers
hold for them. An item can also be ruled out
by name while its category is taken (`StorageConfiguration::refuseItem`): no rule governs it, so the storage container needs none of it, and what is
already inside counts as the lowest priority with no minimum, as for any item no rule takes. Values of its own are kept beside
an untaken category's, where nothing reads them until it is taken again. A packaged storage container (crafted and not
yet placed, or being moved) needs nothing, is no pull source, and has no umbrella. Each goal system
touches only the goals it owns: `StorageGoalSystem` retires a storage container's umbrella tree when the storage container is
packaged, a packaged storage container with a spot holds only `BuildGoalSystem`'s PlacePackaged goal, and once the
storage container is placed that goal goes and a new umbrella, under a new root id, follows. An installed storage container keeps
its umbrella, and so its root id, while it has rules and its owner stays the same, full or not: a full storage container simply needs nothing, and
goods on their way toward it, a suspended record's included, keep counting toward the same root when
room returns. One given to a colonist gets a new umbrella that accepts no shared goods and has no stocking cuts, for the hauls of its owner's things alone: `StorageGoalSystem` polls at once when any owner changes, so the old tree goes
before anybody decides again, and hauls of shared goods bound for it end as any whose root is gone. A put of shared goods into it is
refused besides. The shared goods in it are pulled out by the other storage goals: each names, beside what its rules name,
the items lying in owned storage that its category rules take, and `ecs::mayPull` lets those out of an owned container
whatever the levels. Out of a shared one a category rule pulls only while the storage container is short of the
category's minimum, and the goal then names what other shared ones hold of it. One helper,
`GoalTaskRegistry::remainingNeed(world, root, item, basis)`, reads the
target and what has landed from the world on every call (the station's next job and store, the
manifest, the storage container), so a deposit or a consumed input shows at once with no counter to keep in step;
its cost is the recipe's inputs, the manifest's entries, or the storage container's rules and slots, never a walk
of goals or colonists. The AI, the goal systems, the deposit leg, and the task panel all use it.

The AI asks it per goal, per item, per deciding colonist, so it reads it through a per-update cache
(`RemainingNeedCache`): each (root, item, basis) is worked out the first time any colonist asks in
that update and read from the cache after, in reused storage that allocates nothing once warm. What a storage container
holds of each category is counted once for all its items, and only while a category has a minimum or a max. Deposits
and consumed inputs land in ActionSystem and the goal systems, outside it. The one change inside an AI
update is a colonist dropping a chain for a need, which puts its goods away in a storage container within reach
(`storeOrDrop`); the AI then works out again what it cached for that storage container (`AIDecisionSystem::storageContainerChanged`:
its root's needs, its room, and the storage containers holding food), so later deciders and the colonist's own
claims read the storage container as it is. Only the in-flight exclusion and the colonist's own goods are worked out
per decision. ActionSystem (the deposit leg's commit, a deposit) never reads the cache: other deposits
may have landed earlier in the same ActionSystem update, so it reads `remainingNeed` itself.

### Live source quantity (a deliberate compromise)

A colonist reads the live count of a pile or storage container it already knows about (a pile's `ResourceStack`,
a storage container's inventory), the way the haul path reads destination inventories. Memory gates whether the
colonist knows the source exists; it does not store counts. This is a game compromise, less realistic
than colonists remembering what they last saw in a pile, chosen because remembered counts cost memory
and update traffic and the pickup check corrects any error anyway. It may be revisited; it is not the
intended end state.

A remembered pile the world cannot find (taken since it was seen) has no count to read. It is offered
at the wanted size while no other task claims it, so one colonist walks over and corrects the stale
memory on arrival, and Reserved once someone has.

Piles are found by key: `LoosePileIndex` maps a WorldKey to the pile entity, maintained where piles
spawn and are removed (`makeLoosePile`, `destroyWorldEntity`), so a live count is one lookup. It
indexes world truth, not claims, and is not part of the claim index. ActionSystem owns the one
instance and the AI reads it.

---

## Interruption

### Interruption by the colonist's own needs

The colonist stows or drops carried goods (`AIDecisionSystem::handleChainInterruption`, driven by
the first action's entry's `hands` and the goods' `handsRequired`; see [Task Chains](../design/game-systems/colonists/task-chains.md)).
A one-hand item goes to the belt, else the pack, with one exception: a tool the task carries for a root
goes to the pack and never the belt, which nothing that counts carried goods reads, so there it would
be lost to its record and pass for the colonist's own (a tool beyond the task's cargo is the
colonist's own, and takes the belt). A tool that belongs to him is put away first: on the belt, else in the pack, else in
the slot of a stack he hauls, which is set down to make room. With no such stack he keeps it in his hand; a two-hand load he
goes on to lift sends it to the pack in place of a counted stack or else a spare tool (`storeOrDropHeld`), and out of his hands, still his, only when
there is neither. A two-hand armful, or one-hand goods with no belt or
pack room, go through `storeOrDrop`: into a storage container within reach that takes them, else onto the ground as a
pile, when the selected task's first action needs free hands. A carry-in delivers what the colonist
holds, so it needs none: a switch from one carry-in to another (a site that starts wanting the wood an
armful bound for a storage container holds) takes the goods along. Only a strictly higher tier interrupts a task carrying a two-hand armful its root still wants (a
carry-in of it to that root is offered), and of the needs only a critical one (an urgent or ordinary need waits for the
delivery, interruptable-crafts.md decision 12), and never a cut of the same item: anything else would drop the
armful, so the delivery is held. That covers an armful on a record too, while he brings another kind of his load in to
storage. Between two legs, with no chain running, an urgent or ordinary need waits as well: he takes the carry-in first.
So does one whose work the player switched off on the way to its goods; one bringing goods in already goes on. The table at
the guard in `AIDecisionSystem.cpp` has every case. He may go for another kind instead at any time before he has taken
any of this one, when it goes to the armful's own container: the armful goes along.
Once the root wants none of it, or the route to it has failed, nothing is held. A suspended record is
created only when the interrupting selection is a need task:

- Only a haul past its source (no Use or SourceQuantity left) or a cut carrying what earlier cuts
  of its gathering landed (its Inbound; its Use and the uncut part of its in-flight are not kept)
  holds goods of its own; a placement's packaged item has no root to carry it toward, so it leaves no
  record.
- If the colonist keeps the goods (stowed, or the need does not use hands), the interrupted work
  becomes the suspended record: its instance id, claim sequence, root goal, item, and claims
  rewritten to Inbound and In-flight for the goods held (nothing on sources not yet reached). Records are a
  list, `Task::load`, with one an item at most. The records of the same load, for the storage container the interrupted
  task was going to, stay beside the new one; any others it was keeping are abandoned, their cargo settled as cargo whose
  delivery ended. A need ends the chosen delivery, so he may add to the load again after it.
- If it puts the goods away or drops them, no record of them is kept. An armful put down for a critical need takes only its
  own record with it, and the pack goods keep theirs. A dropped pile is an ordinary new source
  with no claims; anyone can haul it, the original colonist included. No ownership.

Before each AI update's index is built, a record is trued up to the goods and to its root
(`refreshLoad`): capped at what the colonist still holds of its item, and discarded when none is
left (eaten, used, dropped), so a colonist seeing to a need never holds a goal's in-flight with goods
it no longer has. A record whose root goal is gone, or whose root wants no more of the item (its
remaining need read from the world, whatever is on its way), is abandoned: its claims go, so it nets
that root down for no one, and its cargo is settled as cargo whose delivery ended
([Cargo whose delivery ends](#cargo-whose-delivery-ends)), for goods of every kind.

Seed in a sower's hands makes no record, as it was for the strip and not for a delivery that could be taken up again. It is
cargo whose delivery ended ([Crops, Sowing](./crops.md#sowing)).

On later selections:

- another need task keeps the records;
- the carry-in-from-possession option for a record's root, item, and destination, or a further
  cut or pile for that root and item, adopts it: the new task takes the record's instance id, sequence, and
  claims (a build-site clear is no cut toward a need and never adopts one, even of the same site);
- a gathering's leg into a storage container keeps the other records that go there;
- any other selection (other work, Wander, a player move) abandons them, so a stale record never
  holds a goal's in-flight.

Sleep releases the hold. A record keeps its goods and can still be adopted when the colonist wakes,
but while the colonist sleeps (from choosing a chain bound for an `asleep` action, the walk to a bed included, `Task::boundForSleep`) the record counts as no in-flight and no
inbound for anyone else, so another colonist is offered the fetch or cut those goods would have
covered. Sleep is long, and a goal should not wait out a night on goods lying in a pack. This is for
what one hand, the belt, or the pack holds: as the sleep starts a two-hand load is put down, and the
record of its delivery ends there. A record
kept by eating, drinking, or the toilet keeps counting, and the rule follows the task holding the
record, whatever created it: a record kept through a meal stops counting if the colonist then sleeps,
and counts again once it wakes. Awake, the carry-in adopts the record if the root still wants the
goods; if the other colonist's delivery covered the need, the record is abandoned at the next update,
asleep or awake, and its goods go to another taker or are set down at his next decision; a tool is set
down at once, and food is the colonist's provisions from then on.

A search for food or water he knows none of ([The place he idles
about](./queries-and-chains.md#the-place-he-idles-about)) may last as long, so it releases the hold the same way. It is
marked on the record itself (`SuspendedWork::letGo`), so that nothing is held again in the moment between one walk of the
search and the next, and any chain he starts that is not a search takes the hold back. A two-hand load, or a packaged
thing he carries, is put down as the search starts.

Work preempted by other work (`committed_work` over `opportunistic_work`, or a same-tier switch past the hysteresis margin)
keeps no record; its claims end with the task, and carried goods are uncommitted until the colonist
picks carry-in from possession. A tool among them is set down, food is kept as provisions, and a material
nothing takes is set down at his next decision.

`Task::clear()` leaves the suspended records alone: the switch path in `AIDecisionSystem::update` calls
`handleChainInterruption` and then `task.clear()`, and the records must survive that. Ending one is a
separate, explicit operation, called by the selection rules above (in `AIDecisionSystem::startChainOption`),
by `refreshLoad`, and by `enterControl`: `Task::abandonRecord`, or `Task::abandonLoad` for all of them, when its delivery has
ended with the goods held or a task adopted it, `Task::discardRecord` when the goods are gone. A destroyed
colonist takes its Task with it.

Two existing behaviors to keep in mind. Pickup, withdraw, and deposit actions are not
interruptable (their entries' `interruptable`), and the switch path's non-interruptable gate holds regardless of tier, so
a critical need waits for the current action to finish. And the switch path clears an interruptable
action (sleep, craft, build, harvest) along with the task and its claims, the use of the plant he was cutting
included, so another may take it up; the work done stays on the job, the blueprint, or the plant.

### Death and direct player control

Direct player control returns half-done work to the pool at once: `enterControl` clears the task and
Action, retires the task's and its records' instance ids from the index, and abandons the records. Carried goods, an armful too, stay
with the colonist, food the task or record carried for a root as provisions; a tool they carried for a
root is set down, and materials wait for his first decision after the player lets him go ([Cargo whose delivery ends](#cargo-whose-delivery-ends)). Death will do the same through entity destruction (no claims survive the task);
spawning the dead colonist's carried goods as piles is planned. A player's order that targets a claimed
thing takes nothing from anyone; only a mood episode takes a target from another colonist ([Bumping](#bumping)).

### A job held while its colonist dresses

Somebody who puts down a need, an order, or a mood episode for a job changes, and puts on what they laid by to sleep, before
they begin it, and holds the job meanwhile, or another would take it and, out of bed for it, they would lie down again. The
hold begins at a decision that puts something down for work and finds clothes to change first, or that selects a step of
their change while they could go back to sleep. Each later one that selects a step, or work they still don't begin, files it
again: the day's clothes are chosen once the pack is back on, with the job selected and nothing under way. As such a
decision ends, whichever way it does (`JobToHold`), `AIDecisionSystem::holdJob` files what the work selected, or else the
best job they could take, would claim (its source, its slot, and the goods it would bring) under an instance id of its own. No task has those claims, so every rebuild of the index adds them
again, and nobody bumps them. The hold lasts until their own next decision, which reads the job as free and files it again
or doesn't: it ends with an urgent need, a player's order, a job that is gone, or the job's own start, and it goes with a
colonist who dies or whom the player takes control of. The tool the job may have to fetch is not held.

### Bumping

A colonist in a mood episode takes the thing his episode is for even when another colonist on a lower rung is on his
way to it, and that colonist does something else. Nothing else ever takes a target from a colonist: not a need, not a
starving colonist, not the player's orders, not any work. Which rungs bump is the ladder's data: a `<rung>` in
`assets/config/arbitration/priority-tuning.xml` with `bumps="true"` (`PriorityConfig::bumps`; [Queries and chains,
Rungs](./queries-and-chains.md#rungs)), and the ladder marks `low_mood` alone. No claim, query, or bump code names an
episode or a rung. Letting a colonist the player ordered do the same is a possibility the owner may take up once
player orders that use things exist; it is no rule and is not scheduled.

Decided by the owner (2026-12-11): "AI decisions should not "bump". not even starving. nor should player orders. its an
extremely rare case.", mood episodes being the one exception; an order whose target an episode takes is "cancelled,
not delayed"; and the colonist who loses it is told nothing: "no, "bumped" is not a game concept to the player".

**Rank.** A claim's rank is the rung of its task (`priorityTier` in the code), read at each index
rebuild, so rank follows rung changes. A higher rung ranks higher; within a rung the earlier
`claimSeq` ranks higher (`outranks`, which also names the top holder). A suspended record ranks with the task that
holds it.

**Rules.**

- Only a claim held on a lower rung is taken; the same rung or a higher one never is, so two episodes never take from
  each other and a critical need keeps what it holds.
- A holder who has reached the target (`TaskState::Arrived`, read from his live task, `bumpable`) keeps it, whether or
  not his action can be interrupted, so a sleeper keeps his bed and a colonist at a bush keeps it.
- Goods a colonist carries are never taken: a bumper reads only Use and SourceQuantity, the claims a target query's
  candidates carry (a thing, a loose pile, a storage container); goods carried are claimed as Inbound and InFlight, and
  a suspended record's claims are under an instance id its colonist's task does not hold. A Slot (a station, a
  builder spot) is never taken either.
- The claimant list is `ClaimIndex::forEachClaimant`. The holder's claims on the target leave his task and the index
  at once, so the target is never claimed twice over; his task carries `Task::bumpedBy` (engine state, never shown),
  and his next decision ends it through the switch path as any interruption does. Whole holders are taken from, never
  shrunk.
- An order the player gave a colonist whose target an episode takes ends with his task, as an order a higher rung
  takes over does, and is never resumed.
- The colonist who loses the target is told nothing: no thought, no trace line, no toast.

**Reading.** Every claim reading on a bumping rung reads a bumpable holder as holding, never taking
(`queries::ClaimReading::bumps`, set from the reading's rung wherever a reading is made; `queries::takes`): a use he
holds reads `held` and leaves the candidate drawable, and his share of a source counts as claimed but not taken.
Everything else that passes a candidate over is unchanged: a holder on the same or a higher rung, a holder at work,
regrowth, verdicts, reach. That is a low-mood behavior's target draw at the roll, an option's query at a decision,
a later leg's query in the chain runner, and the runner's check that a walked-to target is not taken
(`ActionSystem::goTargetTaken`).

Every lower rung reads what a bumping rung's chain claimed as taken, food included: the food rule under [Need
chains' claims](#need-chains-claims), where a hungry colonist reads a non-eater's claim as only holding, does not
apply to it (`queries::takes`, `AIDecisionSystem::sourceHeldAgainst`), so the eater it bumped does not walk back to
the same food.

**When.** Wherever the chain takes its claims on a target (`ActionSystem::takeStepClaims`, then
`AIDecisionSystem::bumpLowerRungs`): at its selection for the targets its option names, and on a later leg for the
target that leg's query finds. An episode draws its target at its roll, and the roll asks for a decision at once; the
bump comes when that decision selects the episode and its chain claims the target. The bumper's claim is filed before
anyone is bumped, so the target is never free in between. The bump is final: a bumper whose route later fails, or
whose chain ends, gives nothing back. A bump in the chain runner, outside an AI update, reads the same claim index
the update's decisions did, built then if nobody has read it since the update began.

**What is taken.** From a use, every bumpable holder, unless a holder it may not bump still holds it (one who
reached it after the pick, while a non-interruptable action held the episode off), and then nobody is bumped: the
target is taken, and the bumper's chain finds it so on arrival, as any chain does. From a source, only the shortfall:
what the source holds (`takeableUnits`) falls short of every claim on it, the bumper's included, by some units, and the
bumpable holders are bumped from the lowest-ranked, latest up, as many as their shares take to cover those units; a
holder whose share still fits keeps it, and a holder is bumped whole, so one who could have kept part of his share
starts again at his decision and takes what is left. A shortfall the bumpable shares cannot cover (the count fell since
the reading, as on a later leg or a pick an action held off) bumps nobody, since stripping them all would leave the
bumper short as well. A source whose count the world does not hold (a remembered pile that is gone) is short of
nothing: the reading reads it at the size wanted while nothing takes it (`ecs::sourceAvailability`), and passes it over
once a holder it may not bump claims it, so the bump takes from nobody and the bumper and its holders all walk there,
the first to arrive finding it gone or taking what is there.

**The bumped colonist** (`bumpHolder`). His claims on the target leave his task and the index at once, so whoever
reads the claims next reads the target as the bumper's. The rest of his task stays, the goods it carries toward a goal
still claimed, so nobody plans a second delivery of them; it is marked with the bumper (`Task::bumpedBy`), and a
decision is asked for him at once (`requestDecision`): in the same update when he comes later in view order, at the
next when he has already decided in it. That decision ends the bumped task on every path, and the switch path ends
it as an interruption by his own higher rung would: what needs his hands is stowed or dropped
(`handleChainInterruption`), a suspended record is made, kept, or abandoned by the record rules, a carried packaged
item is set down, and the cargo is settled ([Cargo whose delivery ends](#cargo-whose-delivery-ends)). No rule keeps it:
not the rule that keeps a running chain no option names, not the armful guard (a bumped colonist carrying a two-hand
armful its root still wants, whom the guard would hold on his leg, carries it in instead, as one between two legs, or on his way to goods of work the player switched off, does
before an urgent or ordinary need, though not before a critical one. That needs no free hands:
the first carry-in in priority order that the selection's own check of a row admits (`checkRow`), and with none he
takes his pick as any interruption), and not an action that cannot be interrupted (he
was walking when bumped, so an action he is in began after, on a target no longer his, and it goes with the task).
`Task::bumpedBy` goes with the task, so every decision acts on it once. Until that decision his chain runs on: a walk
that reaches the target finds it taken and asks its query again or ends, as any chain does, and one that finds enough
left for him (a source bumped whole) is ended by the decision. An order he was carrying out ends, as one a higher rung takes
over does (an order is never resumed). Nothing else about him changes.

**Determinism.** A bump draws from no generator. Who bumps follows the decision order, and whom a source share is
taken from follows rank, which is total, so a headless run repeats exactly, and a world in which no chain runs on a
bumping rung draws and decides as it would with no rung marked.

**Cost.** The index keeps nothing for bumping. A reading on a rung that does not bump tests one flag per holder it
already visits, and an eater's reading of food also one bit of the ladder for each holder on a higher rung. A bumping
reading reads each lower-rung holder's live task once (one component lookup). Taking a step's claims tests one bit of
the ladder; a bumping chain walks the claimants under each of its Use and SourceQuantity claims on the target (one key
each), reads a source's count once, and sorts its bumpable holders (a handful), in storage reused across bumps. No
allocation when warm.

### Craft binding (planned)

Not built. The craft holds its station by the `craft_at_station` chain's Slot claim (above), which dies with the
task.

The design is in [Interruptable Crafts](./interruptable-crafts.md), which replaces the draft that
stood here (a `CraftBinding` beside the work queue, with job ids). In short: a craft's work is saved
on its job, the job names the crafter of its part-done unit, and the claim index answers that
crafter as the station's slot holder ahead of any Slot claim. The hold starts with the first work on
a unit, lasts for that unit only, survives the crafter's own needs, and is released by direct player
control, by work started at another station, and by the crafter ceasing to exist. Provisioning never
touches it.

Everything else about multi-colonist stations (station policy, the wider UI) stays in WOR-383.

---

## Stale memory

Memory can be wrong: the pile was hauled, the tree was felled, a storage container filled up. Claims are
validated against world truth when the task executes, and finding the thing gone or taken is
normal re-planning, not an error.

| Point | Checks | On mismatch |
|---|---|---|
| Selection | target in this colonist's memory (or colony storage), permission, claims in the index (self excluded) | option not offered, or offered as Reserved in the trace |
| Action start (arrival) | a cut's target is still in memory, still harvestable, still yields the goal's item, and the colonist holds the tool; a pile pickup's pile is in memory and carryable; a source or destination storage container, or a food storage container, exists and is not packaged | forget the memory entry where the thing is gone or no longer what it was, end the task, re-plan |
| Pickup or withdraw | live source quantity, and what fits | take what is there up to Q, rewrite inbound and in-flight to what was lifted, never take more than claimed; a pickup that lifts nothing ends the haul |
| Cut completion | the source still stands and is not regrowing | a gone or regrowing source pays nothing and a gone one is forgotten |
| Deposit | a station's next-job need, a blueprint's manifest, a storage container's accept rule, max, and room | deposit what fits and is needed, keep the rest, end the task; a destination that no longer exists keeps the goods |

A deposit does not check that the root goal still exists: for a storage container the configuration's accept rule
and max gate it, and for a station or site the need read from the world does. A colonist whose target
is evicted from memory while it travels keeps its claim (the claim is on the task, not in memory) and
re-sees the target on arrival, within sight range. All of these log at debug level; they are expected.

A colonist who believes he cannot reach his destination does not hold the work. When his route fails
(`NavState::CantFindWayTo`) he decides again once, at once (see [AI Behavior](../design/game-systems/colonists/ai-behavior.md#when-a-colonist-decides)), and that decision
records a verdict on the target in `SourceReachMemo`, under the connectivity epoch and his belief
version. A route that failed only because none can start where he stood when he asked leaves no verdict
([nav-mesh-variable-resolution.md](./nav-mesh-variable-resolution.md), section 4.6), and neither does the background
route that would prove a way to a packaged thing, its spot, or a storage container he once found none to
(`SourceReachMemo::waysToProve`). With a verdict, the
work is then not offered to him: its option reads NoSource, he takes something else, and the switch
retires his claims toward that root. Another colonist who can reach the destination is offered the
fetch or the cut. Holding in-flight for goods that cannot arrive would stall the root for everyone.

His goods stay with him by the rules that already govern uncommitted goods. A one-hand material stays in the
pack with no claim while a carry-in from possession could take it to some root, and is set down when none could. A tool
he carried for the root is set down, and food is his provisions
([Cargo whose delivery ends](#cargo-whose-delivery-ends)). A
two-hand armful is put down where he stands by the unwanted-armful rule (Carry-in from possession,
above), since a carry-in he cannot reach is no offer, and anyone can fetch the pile.

Between the failure and that decision his task still exists, failed, and holds only the claims on goods
it already carries. What it has not reached is dropped: source quantity, Use, and slot claims, and the
part of an in-flight not yet landed (a cut's expected yield). What it carries keeps its Inbound and
In-flight, up to its cargo by the one cargo rule (`cargoOnClaims`): a haul past its pickup, or a cut
carrying what earlier cuts of its gathering landed. The index files a failed task this way
(`ClaimIndex::addCurrent`, which the rebuild and every append share, so the validator's fresh rebuild
agrees), and `AIDecisionSystem::failRoute` re-files the task the moment a route answers "no known way" inside
an update. The window lasts one decision at most.

The verdict lasts only while the connectivity epoch and his belief version it was recorded under hold
(how long a verdict survives an epoch move is being reworked; see
[nav-mesh-variable-resolution.md](./nav-mesh-variable-resolution.md) entry 110). When the way opens (a
wall removed, a door built or learned of) the epoch or his belief version moves, the verdict is
forgotten, and he is offered the delivery again if the root still wants his goods. Every mover's verdicts
are brought up to date as each AI update begins, before anyone decides (`AIDecisionSystem::keepRouteVerdicts`),
whether or not their owner decides in it, since other colonists' decisions and `MarkSystem` read them too;
reading one looks it up and drops nothing. A decider's own are brought up to date once more as he decides,
since a route's answer in the same update may have left one that doesn't hold. If another
colonist delivered meanwhile, no carry-in to that root is offered and his goods are surplus there, so the
root is never over-supplied. A suspended record is not affected by any of this: its goods are possessed
and the record follows its own rules (Interruption, above).

---

## The claim index

`ClaimIndex` (`libs/sim/ecs/ClaimIndex.h`) is one flat entry array (each entry a claim and its holder:
colonist, instance id, claim sequence, tier, task type, and whether it is a suspended record) and an
open-addressed table from a claim key to the head of a chain of the entries under that key. Keys are
(Use, target), (SourceQuantity, target, item), (Slot, target), (InFlight, root, item), and for inbound
(destination, item), grouped per destination so the slot query walks one group per item. A second
chain links each instance's entries, so retiring an instance touches exactly its entries.

Queries, each excluding a colonist's own claims: units claimed from a source, the top-ranked
holder of a source, units claimed from a source by holders a filter admits with the top of them
(eaters at least as urgent), inbound units at a destination, slots inbound goods will take at a storage container,
in-flight toward a root, the top holder of a Use target (all holders, or those a filter admits), the
top holder of a slot, a walk of every claim, and a walk of a use's or a source's claimants with their holders,
which only a bumping selection asks (`forEachClaimant`). There is no per-colonist query. Each holder carries its
colonist, instance id, claim sequence, rung, task type, the needs it serves, whether it is a suspended record, and
whether its task has reached its target (`acting`).

### Rebuild per AI update

The index is built from every colonist's task and suspended records by whoever reads it first after an
`AIDecisionSystem::update` begins (`ensureClaimIndex`): a colonist deciding, or, when nobody decides, the
chain runner later in the frame through `claimIndex()`. So it is built at most once an update, and never
in one where nobody reads it (`/api/state?what=decisions` counts the builds). The update forgets the old
one before it trues up moved roots and spent goods, and reads none until that is done. A claim filed while
it isn't built is skipped, since the build reads the task. Within the update each selection appends its new claims, so a colonist deciding
later in the same update sees what an earlier one just took. Every rewrite inside the update goes
through the index, so the subset rule needs no exception for a live instance: the switch path retires
the abandoned task's instance (unless it just became the suspended record or handed its cargo on), a
new record replaces that instance's entries with its smaller ones, an adopted record is appended under
its own instance id after its old entries are retired (never counted twice), a kept meal re-sized at a
decision is appended again, a discarded record or `enterControl` retires its instance, and the off-mesh
recovery at the top of the update retires the task it clears. ActionSystem files its rewrites and clears
as it makes them (`appendClaims`), the records of work set down with them, since what a colonist turns from may be the sleep for
which they held nothing. The next build reads the tasks again. Any staleness only over-claims: another colonist may
skip a free item for one update, and nothing is double-booked.

Cost: dozens to low hundreds of colonists, each holding at most a handful of claims, is a few
hundred to a couple of thousand entries into flat, reused storage, against scoring that already
walks a few hundred goals per evaluating colonist. Incremental maintenance would need every clear
site, ActionSystem rewrite, and entity destruction to update the index, which is the release-call
surface this design removes.

### Readers and staleness

The AI reads the index during its update. The chain runner in `ActionSystem` reads the same one after it,
building it if nobody decided: a take sizing its goods' claims to what
the root still needs (`doStepDone`), a `go` whose target others' claims took mid-walk (`goTargetTaken`), a storage
container's units left for a take (`containerUnitsFor`), and the queries the runner asks. `ObtainableTools` reads it by claimed tool, for the decision, `MarkSystem`,
and the work table's hovers; what runs before the AI's next update sees what the last one left. The task panel does not read the index: it
names each row's worker from the colonists' current tasks. The goal systems do not read it either:
they read only remaining need.

### Determinism

Which of two colonists wins a contested target depends on ECS view order and each colonist's
re-evaluation timer. Both are deterministic for a given world, spawn order, and command sequence,
so a headless run repeats exactly. Tests assert that exactly one colonist wins, never which one.

### Reserved rows, and option dedup

The work entries emit one option per (goal, item, entry), their source queries visiting only the remembered
entries of the defs that give the goal's item (Memory's per-def lists). The sources are a cut toward an
item (`cut_for_goal`), the loose piles of an item (`haul_pile`), and the storage containers holding it
(`pull_from_container`: any for a craft or a build site, the lower-priority ones for a storage goal). A site's
marks are one option each, ranked by the whole trip to the thing and on to the site, and a mark whose thing the colonist
does not know, or has no tool to cut and could get none, offers no row. A work entry's source query ranks its candidates
(`QueryResult::ranked`), passes over those others' claims take, shows a remembered thing or storage container another
holds ahead of its pick as a Reserved row of its own, and the option shows its pick.

When the shown source fails a selection test that depends on it (regrowing, nowhere to stand, a
verdict, not connected), the next candidate the query ranks that is not refused takes its place and the option moves
to where that source ranks among the options not yet tested. The options are tried in the order one
option per source would be, so a fallback that drops below another goal's source lets that source go
first. A haul whose deposit leg has no known way fails for every source of its group alike and goes
NoSource with none of the others tried. With no source left the option shows the best-ranked source
it tried that was regrowing, as Regrowing, else its first source, as NoSource. Routing is unchanged: the chosen option asks one route
to its one target, and a route that finds no known way leaves a verdict the next decision passes over.

A source others' claims take whole is not offered; instead each group shows at most one Reserved row,
for the first such source in rank order, and only when it ranks ahead of every source offered. The row
names the holder. The trace no longer lists each passed-over source with its own status.

---

## Save and load

Claims are not saved separately. What is saved (when save lands) is the data they derive from: each
colonist's `Task` with its claim list, instance id, sequence number, tier, and suspended record; and
the claim sequence counter (kept on `GoalTaskRegistry`, the colony state a save will hold). Planned:
each crafting job's saved work and crafter ([Interruptable Crafts](./interruptable-crafts.md)). On load the index is rebuilt and the
validator runs once in development builds. There is nothing to purge, because there is no separate
store to disagree with.

---

## Player-facing output

The UI docs own the layout ([In-game screen](../design/ui/screens/in-game.md) tasks panel,
[Decision Trace](../design/game-systems/colonists/decision-trace.md)); this spec only supplies the
data.

Built:

Every row's colonist data comes from `ColonyGoalWork` (`systems/ColonyGoalWork.h`), built once per
panel refresh by one pass over every colonist's task and last decision trace, plus a rebuild of a
claim index the panel keeps; each row is then a few lookups. `GlobalTaskAdapter` gathers them and
`TaskRowText` turns them into the status and detail, a pure function of plain facts.

- Workers: the task panel's "Working" status names every colonist whose current task serves the row,
  in view order, one or two names joined with ", " and more as the first two then "+N" ("Alice, Bob
  +2"). A cut or a haul serves the goal it was picked through until its take has lifted the goods. From
  then on, as a carry-in does from its start, it serves the root the goods go to and the root's open Haul
  of that item, so a site's row and its Haul's both name whoever delivers. A build or craft serves the
  goal of its own type whose destination it works, and a work chain (a teardown, a placement) the goal it
  was offered for, so the Build umbrella names its builders, a Deconstruct row those tearing its structure
  down, a Craft row its crafter, and a clear row its clearers. A suspended record is not current work.
- Quantities: a cut or haul row toward one item adds what is on its way toward its root and what the
  root still needs beyond that. On the way is the claim index's in-flight for the root and item
  (`ClaimIndex::inFlight`, excluding no one), so it is what the AI counts as coming: a sleeping
  colonist's record and the uncarried part of a task whose route failed are not on the way. Needs is
  `remainingNeed` (on the basis its work counts against) less that: with 12 remaining and 4 in flight
  the row reads "needs 8, 4 on the way", a part left out at zero. A storage haul's need is the storage container's
  free room, not a shortfall (a storage container with no maximum would read "needs 1987"), so it shows only "4 on
  the way"; a stocking cut, a craft's children, and a site's children show both. A build umbrella, a
  clear, a craft, and a storage container taking several items or a category have no one item and show none.
- Known to: a row nobody works names the colonists whose last decision offered work toward it, "known
  to Alice, Bob", by the same two-then-"+N" rule. Offered means an option for the goal chosen,
  available, held by another colonist, or blocked only by the colonist's own carry. A cut or a haul is
  for the goal it was picked through; a build or craft is for the goal of its type whose destination it
  works, and a work chain's option (a teardown's, a placement's) for the goal it was offered for, the
  goal the Working status names it under.
- Teardown: a structure ordered torn down shows one "Deconstruct structure" row, its Deconstruct goal,
  from the next ConstructionSystem pass after the order (it creates and retires the goal) until the
  work is done; a Deconstruct goal whose blueprint is gone or has no work left is not listed, even
  while the goal still stands. It reads "Blocked" while something still stands on it (the cascade gate), "Deconstructing"
  with its workers and how much is torn down ("Alice (25%)"), or "Ready to deconstruct" with the
  percent. A site demolished before any build work was done is removed at once and never shows one.
- The panel lists only goals with something to do: a storage umbrella or stocking cut shows while some
  colonist was offered work toward it or is working it (`ColonyGoalWork::hasWork`), and a
  storage container short of a minimum, net of what is on its way, shows whether or not anybody was, with what waits
  (`refillWaits`, `WorkRowStats.h`). Each item short of its own minimum is judged by itself, and each category short of its
  as one, whichever of its items would fill it ("needs 8 Raw Materials"), for the reason of the one nearest to being
  brought, as the work table judges it (`WorkStalls`): the goods in stock and the source to cut that would make the shortage up, each container asked as if it
  were the only one, or "no known source" when no member knows of any. The umbrella speaks for goods in stock and for goods
  nobody knows of, the cut for what is short beyond the stock, so a cut the stock would do for is no row unless somebody
  who could have the tool was offered it. A cut nobody could have the tool for reads "Blocked: needs a tool", after "Working". An item somebody is
  offered or at work on (`ColonyGoalWork::hasWorkOn`) doesn't wait, nor does a category while somebody is on any item
  that would fill it. With work for the goal the row's status is that work's,
  and with none the first item's reason; every other waiting item is in the detail with its own. One with nowhere to stand
  has its umbrella's row alone, "Blocked: nowhere to stand". The waits are read once a pass, when there is a storage goal to
  list, and the stock only once a container is short. A
  full storage container short of nothing, a storage container with room for goods it has no minimum of that nobody was
  offered, and a stocking cut whose minimum is met all drop out while their goals stay. So does a craft's or a build site's
  cut nobody could have the tool for, while its open Haul of the same item has more of it known, loose or stored, or
  all that is still needed is on its way (`haulServesInstead`).
- "Waiting (all known sources claimed)": some colonist's last decision held a Reserved option for the
  goal, and none held a Selected, Available, NoRoom (a free source exists, his own load is in the
  way), or Regrowing (the wait is regrowth) one. It comes after "Blocked", "Waiting (no known source)",
  "Working", and a storage container's waits, and before "Available" and "Unassigned". The other statuses are "Blocked" (with
  landed/required materials for a craft), "Waiting (no known source)", "Needs materials", "Building",
  and "Ready to build" for a site, "Deconstructing" and "Ready to deconstruct" for a teardown, "Working", "Available" (detail "far"), and "Unassigned".
- Per-colonist task list: the dossier's Known work tab shows the panel's rows for the goals that
  colonist works or its last decision offered work toward, measured from the colonist, refreshed on the
  panel's interval (5 Hz) and redrawn when a row's status or detail changes.
- Decision trace: a Reserved option status naming the holder, "(reserved by Alice)", or for a Craft
  option "(station in use by Alice)", from the index's top-holder lookups.

Planned:

- A "station in use by Alice" reason on a craft row.

A colonist whose target a mood episode takes is shown nothing about it (the owner, 2026-12-11; [Bumping](#bumping)).

A count of available sources per root ("N available") was dropped: Memory stores no yields, and
counting sources would walk every colonist's memory on each refresh. A "destination full" reason is not
planned either; a full storage container leaves the panel, unless it is short of a minimum ("no room").

---

## Performance requirements

The figures below are targets. Two benchmarks in `libs/sim/ecs/systems/AIDecision.bench.cpp` time the
parts a decision owns: `BM_ClaimIndexRebuild` rebuilds the claim index for 200 colonists across 300
goals, each colonist holding a task with claims, and reports the rebuild's mean, p99, and maximum;
`BM_ChainGatheringDecision` times AI updates for colonists that all remember the same trees (100 to 5,000), offered
the shipped work entries, and reports the update's mean, p99, and maximum, the mean per colonist, and the queries and
memory walks a decision asks. No reading
from an idle machine is recorded yet. The tests named here count work, not time.

- AI update cost (`AIDecisionSystem::update`, mean and p99) shows no regression against `main`
  beyond run-to-run noise in the desert perf view, and in a two-colonist run of scenario 02. Measured
  by the perf capture against `main` on the same machine, on an idle machine.
- Target: index rebuild under 5% of `AIDecisionSystem::update` with 200 colonists and 300 goals, with
  no heap allocation in steady state, timed by `BM_ClaimIndexRebuild`. `ClaimIndex` keeps its entries, groups, and
  table across rebuilds, so a warm rebuild allocates only when it grows.
- No per-goal full-memory scans. Memory keeps each def's keys beside its capability index
  (`worldEntitiesOfDef`, one push per remember, one swap-remove per forget), so a goal visits only
  the entries of the defs that give its item: the item itself for a haul, the registry's
  `harvestablesYielding` defs for a harvest. The per-def gates (storage headroom, room to carry,
  the tool and the yield fit) are answered once per def before any entry is visited. Counted by
  `AIDecisionSystemTest.FindsANeedSourceInALargeMemory`, `ChainGatheringTest.WorkGatesComeBeforeTheSourcesAndNoSourceIsWalked`,
  `HarvestGoalSeesEveryDefThatYieldsItsItem`, and `HaulGoalsOfferEachPileOnce`, which count the work
  sources visited. Target, not measured: with 10,000 remembered entities that match no goal, decision
  time stays within noise of an empty memory.
- Remaining need is worked out once per (root, item, basis) per update, counted by
  `AIDecisionSystemTest.EachRemainingNeedIsWorkedOutOncePerUpdate`. A need source's reachability is
  a label compare per candidate (`NavigationSystem::connected`) and one nearest-of route request per
  round, with no search in the decision; the decision's cost is being reworked (see
  [nav-mesh-variable-resolution.md](./nav-mesh-variable-resolution.md) entry 110).
- Live pile quantity is one keyed lookup through `LoosePileIndex`, not a scan of piles.
- Pull gating between storage containers keeps the colony-wide rule without its old cost (a walk of every colonist's
  memory per storage container per goal per evaluating colonist, quadratic in colonists). `ColonyStorageKnowledge`
  is a memo: a storage container's answer is worked out the first time a pull check asks about it in a pass, one
  probe of each colonist's memory, and later checks in that pass read it; a storage container nobody asks about
  (holding none of the item, or not of a priority below the destination's rank) costs nothing. `AIDecisionSystem` keeps
  one for every colonist it decides in an update, and invalidates it at the start of each update
  rather than per goal-system poll, so the answer is never staler than the memories it reads. The
  storage container dialog's model keeps another for its problem icons, invalidated per refresh and
  shared by every rule it checks. Warm, neither memo allocates.
- A storage container's room for an item is measured only when it is used: after the amount the storage container still
  wants is known to be more than zero, and, for a pull, once a source storage container qualifies. What the storage container
  itself offers (an item's partial-stack headroom and stack size, looked up by id, and the storage container's free
  slots) does not depend on who asks and is read from the world once per (storage container, item) per AI update
  (`StorageContainerRoomCache`, stamped with the update, allocation-free when warm); each colonist takes its own
  claim exclusion out of the index on top.
- Trace size per colonist is bounded by roots times accepted items (one option per goal, item, and
  kind, and at most one Reserved row each), not by remembered sources.

---

## Known gaps

Behaviour the code has that no doc should promise otherwise, kept here until fixed:

- A crafter that leaves for a need before its Craft action starts loses the station, and nothing can
  interrupt a craft once it starts ([Interruptable Crafts](./interruptable-crafts.md), not built).
- A colonist whose every pack slot, belt slot, and hand holds a tool or a thing somebody owns, or whose own
  clothes weigh all he can carry with the belt full, can't make room to eat and picks the same source again.
- A chain's `put` that puts in fewer than it brought drops the step's claims on all of them, so a tool
  it left is noted nowhere and stays with the creature as its own. Every other end of a chain notes
  what it lifted ([Cargo whose delivery ends](#cargo-whose-delivery-ends)): the chain ending itself
  (`endChain`), one replacing it (`startChain`), and the decision clearing it. No shipped work entry has a
  chain carry a tool.
- A chain's take that lifts more of a tool than its root still needs claims only the need: what it
  lifted (`takenQuantity`) is above its claims, and the surplus is noted nowhere when the chain ends, so
  it stays with the creature as its own.
- Before its take, a chain's Inbound is sized from its plan, and a take step that claims only Use leaves
  no SourceQuantity to subtract from it. For a tool or food the creature already owns, `carriedForChain`
  then reads its own as the cargo: the take is skipped as already held and the put deposits its own. No
  shipped work entry reaches this for a tool.
- An interruption that needs free hands drops a two-hand armful whole (`Inventory::putDown` clears the
  mirrored stack), so a two-hand tool of the colonist's own in the same armful as one carried for a root
  goes to the ground with it. No two-hand tool ships.

---

## Testing

The multi-colonist regression pass is the unit and flow tests in `libs/sim`; the headless sim-cli
([Sim CLI](./sim-cli.md), WOR-603) that would run `.sim` scenarios is planned, not built (its
groundwork steps 1 to 5 are done; `apps/sim-cli` does not exist). Planned sim-cli scenarios for this
spec: two colonists and one tree; the last ingredient unit; three haulers, one free slot, three items;
a starving colonist taking the last berries from a hauler; a crafter who sleeps mid-craft and returns
to the station it holds. The last needs [Interruptable Crafts](./interruptable-crafts.md). Scenarios 01 to 04 and 11 under
`docs/testing/scenarios/` are the in-game pass.

Unit and flow tests by behavior live in `AIDecisionSystem.test.cpp`, `ActionSystem.test.cpp`,
`ChainClaims.test.cpp`, `ClaimIndex.test.cpp`, `GoalTaskRegistry.test.cpp`, `StoreOrDrop.test.cpp`, and
the goal-system suites. Check for an existing test of the same path before adding one. What they cover:

- A claimant keeps its target across re-evaluations (self-exclusion).
- Two colonists, one tree, one root: they never pick the same tree, and in-flight stops the second
  from cutting when the first's expected yield covers the need.
- Harvest completion converts the task to its deposit leg with in-flight capped at remaining need
  and inbound added; a second colonist does not re-cut during the carry.
- Two colonists, a recipe needing one more unit, one loose unit known to both: exactly one fetches.
- Three hauls of three items into a storage container with one free slot: only one is accepted.
- A large pile split across two colonists up to its quantity, never beyond it.
- Clearing a task, taking player control, and destroying a colonist each leave no claims for that
  colonist in the rebuilt index; nothing calls a release function.
- Stow on a need keeps the suspended record through `task.clear()`; carry-in adopts it; Wander
  discards it; a drop leaves no record and the pile is claimable by anyone; sleep releases it.
- Batching, the top-up rule, piles before cuts, the chosen delivery, and the failed-route rule.
- Hunger from the pack, bushes, piles, and storage containers; eater urgency; making room; stale food.
- Provisions and equipment: a colonist's own food and tools are delivered to no root, and a loose tool
  is hauled in by a colonist carrying none of his own, or one on his belt, in a hand, or in his pack.
- Cargo whose delivery ends: a tool delivery a need interrupts is resumed; one whose storage container
  wants no more or takes fewer than were brought, one cancelled, one direct control ends, one other work
  replaces, and one a chain ends holding leave the lifted tool on the ground and the colonist's own with
  him, and the pile is hauled again; food whose delivery is cancelled stays in the pack; an armful whose
  record ends is set down when nothing else takes it; cargo of two items is all settled. Stone its container
  no longer takes goes to another that does, and what that one has no room for is set down; so is what a bench
  had no use for, and what a marked cut gives with no taker, beside the thing cut. A resumed delivery its
  storage container wants less of sets the rest down; a tool an interruption drops from his hand is the cargo, and his own
  is not set down after it; a carry-in chain that ends holding a tool sets it down.
- A deposit that takes fewer than were brought, at a storage container or a crafting station, leaves the
  rest in the hands they are in, and no unit is lost.
- A tool carried for a root is never stowed on the belt by an interruption; making room to eat moves
  it to a free hand, and sets it down when none is; cargo that is no tool takes the belt slot.
- Storage remaining need is counted by item, and by category where it has a minimum or a max, and matches the storage
  container's room for the item.

- Bumping, in `LowMoodEpisodes.test.cpp` on test entries: an episode bumping a hungry colonist walking to its bush
  (his claim out of his task and the index at once, his task marked with the bumper, his next decision ending it and
  passing the bush over though it is food); one deciding later in the same update taking other work at once; an ordered colonist's order cancelled, not
  resumed; two
  episodes in one update bumping once, the second passing over the
  first's claim and a critical need's; a holder at work on the target not bumped, set there and having walked there;
  a use a holder at work keeps bumping nobody; a later leg's query taking a target as a selection does; a source
  share taken back from the lowest-ranked, latest holder alone, and a source of unknown count shared with no bump;
  a shortfall the bumpable shares cannot cover bumping nobody; a holder bumped from a store still holding some
  for him starting again at his decision; an action begun after the bump not keeping the task. In
  `ChainClaims.test.cpp`, a bumped cut carrying its two-hand armful in rather than holding its leg.

The tests for the crafter's hold are listed in
[Interruptable Crafts](./interruptable-crafts.md#testing).

The validator (`ClaimIndex::findViolation`) runs at the end of every AI update in which the index was built, in
development builds (`DEVELOPMENT_BUILD`), so every test that runs the AI runs it, and aborts on a
violation. It asserts: a fresh rebuild is a subset of the appended index, and every surplus entry
belongs to an instance id that no live task or suspended record holds (a task cleared this update);
entries compare by holder instance, kind, target, item, and slot with quantities summed, not by tier,
which `isSameTask` may change within the update; every Inbound has a matching In-flight of the same item
on the same task or record; no inactive task holds claims, and no claim lacks an instance id. It does
not check over-subscription (a hungry colonist's Use legitimately shares a bush with a work claim).
Planned with the crafter's hold: the assertions in [Interruptable Crafts](./interruptable-crafts.md#data).
In-flight is not checked against remaining need: the need can drop under goods already on their way by
means no claim controls (a player lowers a storage container's max, a dev give fills a site), and the deposit then
keeps the surplus, so the check would abort on legitimate play. Its working storage lives on the
scratch index, so a warm check allocates nothing.

---

## Migration

Done, each deleted in the same change that replaced it, per the no-legacy rule:

- `GoalStatus::InProgress` and `GoalStatus::Complete` (never assigned). `GoalStatus` is `Available`,
  `Blocked`, `NoSource`, and `NowhereToStand` (an item with no room to stand, rotatable-placed-items 12).
- `GoalOwner::None`, with the registry's owner-index guards for it.
- `reservationTimeout`: `TimingConfig::reservationTimeout`, `getReservationTimeout()`, its parse in
  `PriorityConfig.cpp`, the element in `priority-tuning.xml`.
- The in-flight approximations claims replace, all at once so nothing subtracts carried goods twice:
  `ConstructionSystem::carriedAmount` and `constructionHarvestDemand`; `CraftingGoalSystem`'s
  `colonyCarriesStock`; the craft-fetch gate on delivered plus carried in `evaluateHaulOptions`; the
  craft pickup sizing from delivered plus carried in `ActionSystem::startHaulAction`.
- `createHaulForCompletedHarvest`, the chain-id-tagged stocking carry-in Haul, `GoalTask::chainId`,
  `Task::chainId`, and the registry's chain id counter (the counter's slot became the claim sequence);
  construction's per-material inventory-source Haul goals; and the three inventory-source haul paths in
  `evaluateHaulOptions`, replaced by the in-place deposit leg and carry-in from possession.
- Goal counters (`targetAmount`/`deliveredAmount` on every goal, roots included), the storage
  slot-count use of `targetAmount` and its owner special case in `evaluateHaulOptions`, and
  `GoalTask::availableCapacity()`, replaced by remaining need at the root. `recordDelivery`'s
  Haul-only parent credit went with them.
- The per-call colony memory walk in the colony-storage check, replaced by the per-update
  `ColonyStorageKnowledge` (the colony-wide rule itself stays).
- The adapter's per-goal colonist scan, in favor of one read of the current tasks per refresh.
- The comments that said there was no reservation system (`enterControl`, the storage-pull gate), and
  the "world entity ID" comment on `harvestTargetKey`.

---

## Out of scope (seams only)

- Unifying the two crafting task paths (WOR-295). Claims attach to whatever task shape runs; the
  chain table changes rows, not kinds.
- Multi-colonist crafting UI and station policy beyond the claim and binding (WOR-383).
- Door slot queues. Pathfinding owns them.
- Ownership's own design, in [Ownership](../design/game-systems/colonists/ownership.md). Only the query order above is fixed here.

The need-option source selection bugs this spec once assumed fixed (WOR-605: the Hunger option picked
the nearest harvestable of any kind; WOR-607: an unreachable nearest source gave NoSource instead of
the next one) are fixed on main.

---

## Related documents

- [Task Registry](../design/game-systems/colonists/task-registry.md): goal-level tasks and the
  per-colonist view.
- [Task Generation Architecture](./task-generation-architecture.md): goal sources and polling.
- [Colonist Task Arbitration](./colonist-task-arbitration.md): tiers, which set claim rank.
- [Crafting & Material Provisioning](./crafting-provisioning-architecture.md): station store and
  metered deposits.
- [Multi-colonist Crafting](../design/multi-colonist-crafting.md): station ownership during a craft.
- [Interruptable Crafts](./interruptable-crafts.md): saved craft progress, the crafter's hold on the
  station, urgent needs, and the ladder that follows.
- [Building & Construction Architecture](./building-construction-architecture.md): blueprint
  manifests and builder slots.
- [Task Chains](../design/game-systems/colonists/task-chains.md): stow-or-drop on interruption.
- [Memory](../design/game-systems/colonists/memory.md): discovery gating and the capability index.
- [Decision Trace](../design/game-systems/colonists/decision-trace.md): the Reserved status.
- [Sim CLI](./sim-cli.md): the planned headless scenarios.
