# Crafting & Material Provisioning — Technical Architecture

**Status:** Design (single-colonist provisioning implemented 2026-06-28, PR #240)
**Related:** [Task Generation Architecture](./task-generation-architecture.md),
[Building & Construction Architecture](./building-construction-architecture.md),
[Physical Stack Inventory](./physical-stack-inventory.md),
[Multi-colonist crafting (deferred spec)](../design/multi-colonist-crafting.md)

How a queued craft gets its materials and finishes. The organizing idea: **crafting works like
construction.** A crafting station provisions a bill of materials exactly the way a build site
provisions its structure manifest, so the deposit, metering, and no-leftover rules are one shared
mechanism, not a craft-specific fork.

---

## 1. Craft-as-construction: the station store

A crafting station holds its own materials. A `CraftingArea` spawns with an `Inventory` store
alongside its `WorkQueue`, the way a build site holds its delivered manifest; `PlacementSystem`
attaches the store. Colonists haul each recipe input INTO the station, and the Craft action
consumes the inputs FROM the station store. This replaced the older model where staged materials
stayed in the hauler's pack and the craft consumed them from the colonist's inventory.

- `applyPut`'s craft-station branch, taken when the put receiver is a station (`PutReceiver::deliverToCraftStation`), moves carried material from the colonist into the
  station store (the pack empties), mirroring the build-site branch, and credits the parent Craft
  goal by what physically landed.
- `applyCraft` and the craft's start (`craftReady`) consume and validate against the station store, not
  the colonist. The craft work entry's option gates on the station holding every input (`craftInputsHeld`).
- `CraftingGoalSystem` is store-aware: materials already in the store count as delivered (only the
  shortfall is provisioned), and an input a colonist already carries resolves to a Haul (deliver
  it) rather than a fresh Harvest.

There is exactly one provisioning path. The keep-in-pack deposit path and its idempotent-credit
bookkeeping were deleted (One Path Rule), as was a separate gather-to-provision path and the dead
harvest-to-haul dependency mechanism (`WaitingForItems` / `dependsOnGoalId` / `notifyGoalCompleted`). Food gathering (the eating behavior's `gather_food` chain) is a separate path.

## 2. The metered-deposit / no-leftover invariant

**A crafting station never holds more than the current recipe needs.** The colonist deposits only
what the recipe requires, exactly, never more; surplus stays on him. Deposits are **metered to the
recipe's remaining need** — the crafting analogue of construction's
`StructureBlueprint::remaining()`. A colonist carrying a pile of 7 with a recipe need of 2 deposits
2 into the station and keeps 5. The station store accumulates up to exactly the recipe's bill of
materials, then the craft consumes it.

This is ONE shared mechanism with construction. Both answer "how much more" through
`GoalTaskRegistry::remainingNeed`, which reads what has landed live: the station store against the
recipe's bill of materials, the blueprint's `delivered[]` (`StructureBlueprint::recordDelivery`)
against its manifest. The deposit leg meters to that answer, so the metered-deposit and no-leftover
logic is not duplicated.

Deposits leave no surplus, so nothing tidies one up. What a station holds can still stop being wanted: its job is
cancelled, its job lets go of a cloth there is no longer enough of (section 6), or something in it is given an owner.
At its next poll, or the update after a craft there ends, `CraftingGoalSystem` puts that out beside the station by the loose-drop path, where any work can take
it. A thing somebody is on his way to fetch out is left for him.

## 3. Pickup quantity differs by source (intended)

The amount a colonist takes depends on where the material comes from:

- **Harvest (cut/gather):** take the whole yield into inventory up to carry capacity; overflow
  drops as a pile. Take it all even if it exceeds the craft's need, so freshly cut resources aren't
  stranded at a far harvest spot; the surplus rides along and is kept.
- **Pickup from a ground pile or storage:** take EXACTLY the remaining need, leaving the rest in
  the pile (it's already at a known reachable spot). Pile of 7, need 2, take 2, leave 5.
- **Deposit into a station or build site:** metered to the recipe (section 2).

So: harvest = take all you can carry; pile/storage pickup = take only what's needed.

A colonist gathering for one root batches: after a cut lands it decides again at once, and takes the
source of the input that costs least to add, a pile or a further cut, before the carry-in, until his
trip is full, he carries what the root still needs, coming back for more later would cost less, or no
other ready, reachable, unreserved source is known. A top-up
cut is taken only while the room left fits the smaller of the source's largest yield and what the
root still wants ([Task Claims](./task-claims.md#batching)). A two-hand armful that no root wants and
no claim holds is put down where the colonist stands when he next wanders or starts work that doesn't move it, so
it can't block every pickup with a full carry.

A carry gate guards both harvest and craft-fetch: when a pickup of the item would lift nothing now
(`pickupUnitsThatFit` is 0: no carry weight, no stack or slot headroom, or hands busy with another
armful), the goal shows a `NoRoom` row instead of an option. Without it an over-weight or full
colonist picks the option, collects 0, re-evaluates, picks the same option, and loops: the "stuck
harvesting beside a tree" and "infinite hauling" symptoms. A build-site clear is exempt; it removes
its blocker and drops what doesn't fit.

## 4. The `giveItemToColonist` cascade

Crafted output but furniture and tools (and, by intent, every item handed to a colonist) routes through a canonical
`giveItemToColonist` in `libs/sim/ecs/InventoryMass.h`: empty hand, then belt slot, then
backpack, then ground drop, weight-respecting at every step. Overflow drops a loose pile at the
colonist. A crafted tool is nobody's: it goes in a storage container within reach that takes it, else on
the ground beside the station (`storeOrDrop`), for whoever's work needs one. This replaced a path that force-added output to the backpack, skipping hands and belt and
ignoring carry weight. The ground-drop leg lays the pile by the one loose-drop path,
`ecs::resourcePileDrops` (see the nav doc). Harvest-yield and pile-pickup add sites should be consolidated onto
this one cascade (open follow-up).

## 5. Provisioning model (goal-driven, availability-resolved)

Provisioning is the goal path's job; the global task list shows what's actually obtainable, not a
speculative chain. One function opens, updates, and closes the ways of getting goods to a destination that
needs them, `ColonySupply::keepGoals` (`libs/sim/ecs/systems/ColonySupply.h`): `CraftingGoalSystem` names
the current recipe's inputs, `ConstructionSystem` the materials a foundation, wall, opening, or extension
still lacks, and neither knows what a source is. How much is still wanted is the root goal's
`remainingNeed`. Each item resolves against colony knowledge (any colonist's memory), one child of the
root per way of getting it, re-resolved on every poll. A craft's end re-resolves its own station's at the
next update (`CraftingGoalSystem::craftEnded`), so what the order's next unit wants is on offer when the
crafter next decides and he isn't left without work until the poll:

- **known stock** to a **Haul**: a loose pile, or goods in a storage container the colony knows, whatever
  its minimum,
- **known harvestable source** to a **Harvest**,
- **both** to both, so a bush that is regrowing or reserved never hides a known pile of the item
  (fell overflow, goods dropped by an interruption). The colonist picks between them by what the whole
  trip costs him, the walk and the work, with a small lean toward goods already harvested
  ([What a source costs](./queries-and-chains.md#what-a-source-costs)),
- **neither** to a `NoSource` "waiting (none found)" need that re-resolves to Cut/Haul once a
  colonist discovers a source (`GoalStatus::NoSource`).

The last known stock leaves the colony's knowledge the moment a colonist lifts it, and his goods are no less on their
way. So a Haul stays open while someone fetches the item for that root, whatever else is known, and with no source known
it is `NoSource` only while the root needs more than is in flight toward it (`ClaimIndex::inFlight`, the figure the
Tasks list shows); with the whole need on its way it stays `Available`, and offers nothing, as there is nothing left to
bring.

A storage container's own stocking is not kept here. Its Haul is the root itself and takes whole categories, it
brings only from a lower priority, or any while it is short of its minimum, and its cuts count toward the minimum alone
(`NeedBasis::Harvest`), so `StorageGoalSystem` opens its own.

**What the player is told:** the crafting dialog and the station's panel answer from one reading of
the colony (`collectObtainableMaterials` in `CraftingAdapter`), taken again every refresh, so an
open dialog follows it. An input is obtainable when it is

- in stock: a loose pile a colony member remembers, or goods in a storage container the colony knows,
  whatever that storage container's minimum. This is the reading the Haul is opened from
  (`collectColonyStock`, `libs/sim/ecs/systems/ColonyStock.h`),
- carried by a colony member who would bring it (`cargoToward`): not their own food and tools, nor what
  is claimed for another station, a building site, or a storage container,
- all in the station's own store already, or
- the yield of a harvestable that one colony member remembers and could cut: he holds the tool, in a
  hand, on the belt, or in the pack, or he could go and get one, lying loose where he himself
  remembers it or in a storage container the colony knows, whatever minimum it keeps
  (`ObtainableTools`, `libs/sim/ecs/systems/ObtainableTools.h`). A tool somebody else holds is that
  colonist's and unblocks nothing, and neither does a harvestable a human outside the colony remembers.

What another station's store holds is that station's and counts nowhere else. Neither does anything in a
storage container nobody has seen.

The reading does not ask what changes from one decision to the next: whether the yield fits what the
colonist can carry, whether he can reach the thing, and whether it is regrowing or claimed; and of a tool,
whether another is on his way to it, whether he has a place to put it, how far off it is, and whether the
colonist who has it is asleep, at work with it, or carrying it in for a goal.

An input known only through harvestables whose tool none of the colonists who know them could have reads
as blocked with the tool's type: "6x Wood [no Axe]" in the dialog, and on the panel "Blocked: needs
a tool" with "Wood: Axe" under "Needs a tool". One with no known source reads
"[X]" and "Blocked: no materials found nearby". In the dialog's queue the job at the head stands
under the same "Blocked: ..." words with no progress bar, where a job that can be provisioned stands
under "In Progress:". The Harvest goal stays open while a source is known; a colonist without the
tool is not offered it.

The panel of a foundation, wall, or opening not yet built lists the materials its goals wait `NoSource` for under the
same "No known source for" (`SelectionAdapter.cpp`). It does not name a missing tool; the Tasks list's cut row does.

The storage dialog reads the same things for an item a rule names, with two differences: stored goods count
only in a storage container of lower priority, and cutting counts only while the container has a need to
cut for, by the function the goals' own need comes from (`ecs::storageNeed`), since nobody cuts for it
otherwise. It reads "Source known [OK]", "None to haul yet", "Needs a tool [no Axe]", "No known source
[X]", or, when the container takes no more, "No room for more"; the tool and the unknown source raise a toast
([storage-system.md](../design/features/storage-system.md)).

In the Tasks list the row of a cut, a craft's, a storage container's, or a construction site's, reads
"Blocked: needs a tool" with the tool's name, worked out as the list refreshes. It speaks of the cut
alone, where the dialogs also count loose piles and stock: with a loose log known and no axe, the row of a
cut that needs more than the log reads blocked while the dialogs read Wood as sourced, and a Haul brings the
log. The goal's status stays
`Available`: a colonist's own cut query asks what he holds or could get at that moment. The dialogs, the
list, and the goal systems all ask one function which cuts the colony could have the tools for,
`collectColonyHarvest` (`libs/sim/ecs/systems/ColonyHarvest.h`), and a mark's wait asks `ObtainableTools`
as it does.

A recipe's work time in the dialog is its craft action's duration (`jobWorkSeconds`) written as game
time, the way the thought log writes a duration: an action's seconds are game seconds, and work that
takes any time reads as a minute at least.

**The cut carries itself in:** a harvestable input's Harvest goal needs no carry-in goal; when a cut lands
the colonist decides again at once, and the gathering's next leg (a further cut, a pile, or the
`carry_in` work entry's carry-in) takes the goods on under the same claims (`nextGatheringLeg`), so the
yield never sits in the colonist's hands with no claim. Goods a colonist already carries, left over
from a cut or an interruption, are offered to any root that still wants them by one carry-in from
possession option. **Fetch from stock:** a haul can bring a remembered loose pile to the
station or the site (pickup, then delivery) instead of re-harvesting, sized to what the pile
still has once other colonists' claims on it are taken out. It brings stored goods the same way, from a
storage container of any priority (`pull_from_container`,
[The haul](./queries-and-chains.md#the-haul)).

What is already on its way toward a craft or a site is counted by in-flight claims at its root, not by looking
in colonists' packs ([Task Claims](./task-claims.md)).

### Reliability rules (AI arbitration)

Single-colonist crafting was made reliable by fixing the blockers that let a queued axe stall:

- **Another station's store is never stock on its way.** An earlier pack scan counted leftover
  material in a *different* station's store as "carried", so the input resolved to a fetch Haul that
  could never source it, stranding a second craft. That scan is gone: goods on their way are the
  in-flight claims at the root, held only by tasks that carry or will cut them.
- **Provisioning that serves an active work order outranks idle Wander.** A craft-provisioning
  Haul/Harvest priority collapsed below Wander once its source was far (distance penalty), so a
  colonist abandoned a half-provisioned craft and wandered. A `servesActiveWorkOrder` flag now
  classifies that provisioning at tier 4, above Wander's tier 7 whatever the distance.
- **Every child re-resolves, each way on its own.** A fetch Haul born `Available` from known
  stock that was then consumed/forgotten produced no AI option and stranded the craft, and a Harvest
  child once never turned back into a fetch, so an input whose bushes were all regrowing idled beside
  a known pile. Each poll keeps the Haul while stock is known, a fetch of it is under way, or
  nothing is known, and the Harvest exactly while a harvestable is known.
- **Haul phase is carry-state-first, not position-first.** `startHaulAction` chose Pickup vs
  Deposit by position (`atSource` / `atTarget`). When a loose pile sits within tolerance of the
  station, the colonist is `atSource` AND `atTarget` at once, skips Pickup, runs an empty Deposit,
  and the AI re-emits the fetch forever. Pick up until actually carrying; deposit only once
  carrying. Position still decides *where*.

## 6. Recipes with a choice of material

An input names a thing or an item group (`<input group="cloth" count="4"/>`). `RecipeRegistry` turns either into the list
of items that will do (`RecipeInput::items`), one for a thing and the group's carryable materials for a group, so a named
item is a group of one and nothing downstream asks which it was. A recipe has one group at most, since one material settles
the whole craft. A garment it makes takes that material.

A job (`CraftingJob`) has the one material it was ordered in (`onlyMaterial`), if any, and the one it has settled on
(`settledMaterial`). What it needs is `RecipeDef::itemsFor(material)`, and an input not settled needs nothing by name.

**Enough of one.** There is enough of a cloth for a station's next unit (`CraftMaterials::enough`) when the station lacks
none of it, a colonist can cut it, or the units the colony has cover what the station lacks and leave every other craft made
of it, and every building site that takes it, as much of what it still waits for as it could be brought anyway. The units are those in known piles and
storage containers, minimums included, and in the colonists' packs and hands, a pack laid by to sleep included, less what
others have claimed; those in a pack its owner has no way back to are out of reach. Only a colonist who can get to the
station brings any there (`AIDecisionSystem::listWhoCanSupply`), so only what one of those carries or can get to counts, the
station and the goods both within the work limit of 2 km. Somebody farther off counts while they are bringing it goods, or
have put that down to eat or sleep. The goods are shared out as a maximum flow (`CraftMaterials::leftFor`): another station
takes no more than there is within its own reach, and gives way where it can be brought other goods instead, so the answer
is the same whichever station is read first. Whether one can get to goods is asked as it is before a
tree is cut (`AIDecisionSystem::someoneCanFetch`): cloth across a river doesn't count, though nobody has tried for it, and
though somebody lives over there. Owned things and other stations' stores don't count.

**Settling.** At each poll an unsettled job lists every cloth there is enough of (`openMaterials`), and each is a source
like any other: the colonist picks between them by the whole cost of the trip. The first cloth somebody sets out for, or
puts in, settles the unit (`settleMaterial`). It is struck off the other stations' lists at that moment, so two crafters
can't both start on a cloth there is enough of once; the next poll lists it again if there is enough for both. With enough
of none, the job waits on one `NoSource` Haul naming them all, and no cloth is brought. Its other inputs still come.

**Running out.** Each poll asks again about a settled cloth. When there is no longer enough, the unit lets it go: its work
starts over, the station puts out what it holds, and it settles on another cloth or waits. When the rest is there and only
out of reach, it lets go only for a cloth that will do, and otherwise keeps what it has: a way found lacking is asked about
again as the ground changes, and the same cloth would go in and out each time. What it has no way to counts for the other
stations too, since a way that opens for one may open for them. Stations are read in turn, and what one
puts out is out of reach the same way for those read after it (`CraftMaterials::puttingOut`) until a colonist sees it
(`CraftingGoalSystem::unseenGoods`), so of two that each hold half a coat the first gives its half up and the second keeps
its own and finishes with both. No unit starts on goods nobody has seen, and nobody is sent for them. Each poll looks
whether they still lie there, and when they are gone, or a day has passed with nobody coming upon them, the second lets go
too.

What an order in a named cloth still lacks is promised to it, whenever it was placed, so a later order in Reed Cloth can take
the cloth a bench that has begun was counting on, and that bench then lets its own go.

**Interruptions.** The settled cloth and the work done are the job's, so a crafter who leaves to eat comes back to the same
cloth, whatever is nearer by then. Each unit of an order settles afresh.

**An order in one cloth** ("Shirt in Reed Cloth") needs it as a named input does: it waits for that cloth, keeps what it
has of it, and never takes another. An order in any cloth and one in Reed Cloth are two orders in the queue.

**What the player is told:** the dialog and the panel ask the same `CraftMaterials`. "4x Any Cloth [OK]" is enough of one,
"[too few]" is some and not enough of any, and the job reads "Blocked: not enough of one cloth", as its row in the Tasks
list does.

## 7. Open follow-ups

- **Consolidate all item-add sites onto `giveItemToColonist`** (harvest-yield and pickup still add
  directly).
- **Multi-colonist crafting** is a deferred spec ([multi-colonist-crafting.md](../design/multi-colonist-crafting.md)).
  The station-store model with metered deposits is the substrate it builds on; provisioning across
  colonists is coordinated by claims ([Task Claims](./task-claims.md)): several colonists may
  provision one order, each fetch and cut counted at the root, and a station selected for Craft is
  held by its crafter's slot claim only while that Craft task lives; a crafter who leaves to eat or
  sleep before the craft starts loses it (the hold that would keep it is specified in
  [Interruptable Crafts](./interruptable-crafts.md)).

## 8. Related Documents

- [Task Generation Architecture](./task-generation-architecture.md) — goal-driven task existence
  vs UI vs colonist-selection priority; provisioning lives on the goal path described there.
- [Building & Construction Architecture](./building-construction-architecture.md) — the
  `StructureBlueprint.delivered[]` / `recordDelivery` / `remaining()` model, read with the station
  store through `GoalTaskRegistry::remainingNeed`.
- [Task Claims](./task-claims.md): how colonists avoid working against each other: in-flight at the
  root, source and destination claims, the Reserved status.
- [Physical Stack Inventory](./physical-stack-inventory.md) — slot-based inventory, stack sizes,
  ground piles, and the build-site delivery model that the station store reuses.
- [Pathfinding & Navigation](./pathfinding-architecture.md) — where a dropped thing lands, the
  ground drop the cascade's drop leg uses.
- [Multi-colonist crafting](../design/multi-colonist-crafting.md) — the deferred coordination spec.
