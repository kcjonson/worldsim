# Colonist Task Arbitration

Status: Implemented (2026-06-29)
Created: 2026-06-29

Landed across 3 commits; 879 engine-tests green; combined four-scenario flow verified end-to-end. Discovery-gating stocking re-arm and packaged-furniture placement are tracked as follow-ups.

This spec **restores the documented decision hierarchy** — it is not a new architecture. The
categorical tier ordering was already designed in
[Colonist AI Behavior](../design/game-systems/colonists/ai-behavior.md) (a fixed tier order,
higher tiers preempt lower) and
[Priority Configuration System](../design/game-systems/colonists/priority-config.md) (wide
numeric bands: Critical 30000, PlayerDraft 20000, Needs 10000, Work 1000-5000, Idle 0 —
categorical by construction). The code drifted: those bands collapsed into single-digit gaps
(Build 41, Craft 40, Wander 10) where a ±50 distance bonus plus skill, chain, and in-progress
bonuses swamp the category gaps. The floor constants `kWorkOrderProvisionFloor` (20) and
`kStorageStockingFloor` (15) are band-aids pinning specific orderings the gaps can no longer
enforce. That drift is the arbitration bug. The **(tier, score)** key restores the documented
categorical intent as a type guarantee: tier compared first, inviolable; score orders within a
tier only.

The gameplay intent is already documented in
[Colonist AI Behavior](../design/game-systems/colonists/ai-behavior.md) and
[Decision Trace](../design/game-systems/colonists/decision-trace.md); this doc scopes the
engine changes and records the locked design decisions.

---

## Summary

Replace `DecisionTrace::calculatePriority()` (a single additive float) with a
lexicographic **(tier: int, score: float)** key. Tier is categorical and inviolable;
score orders options within the same tier only. A far high-tier task always beats a
near low-tier one. The floor constants `kWorkOrderProvisionFloor` and
`kStorageStockingFloor` are deleted; the `chainBonus` (+2000) becomes a tier
classification, not a score inflation; `inProgressBonus` becomes a within-tier
hysteresis margin.

This fixes: the harvest loop ("no harvestable entity found" stale-target cycle); "colonist
won't reliably finish the queued job"; the "colonist chops a tree 70 m away over an
adjacent one" efficiency issue; the multi-unit craft stall (a goal counter gone stale); and
the category-ordering fragility where adding a new task type can corrupt global ordering.

---

## Why

`calculatePriority()` returns one float:

```
base_tier + distanceBonus(-50..+50) + skillBonus(0..+100)
          + chainBonus(+2000) + inProgressBonus(+200) + taskAgeBonus(0..+100)
```

[Priority Configuration System](../design/game-systems/colonists/priority-config.md)
specified wide bands — 10000-unit gaps between categories — so the distance and skill terms
(small relative to 10000) could never cross a category boundary. The code shrank those gaps
to single digits (Build 41, Craft 40, Wander 10), inverting that guarantee. Now a large
distance or skill term swamps the gaps. The `kWorkOrderProvisionFloor` (20) and
`kStorageStockingFloor` (15) constants were added to pin specific orderings the gaps can't
enforce on their own. Adding a task type today requires reasoning about the entire float
range to avoid breaking existing ordering.

The reference genre uses categorical-first arbitration throughout: RimWorld's think-tree
walks a fixed priority tree and never scores across categories; Oxygen Not Included sorts
on a lexicographic (priority-class, sub-priority, distance) key; Going Medieval uses
discrete ordered levels. None uses a single additive float.

---

## Scope

**In this epic**

- The **(tier, score)** key: data model, comparison, sort, and selection in
  `AIDecisionSystem` + `DecisionTrace`.
- Mapping current task types onto the new tier ladder; deletion of the floor constants.
- Within-tier score: strong nearest-reachable preference, skill, task age, and stickiness
  hysteresis for the in-progress option.
- Job end-conditions and target re-resolution (fixes harvest loop + queued-craft
  abandonment + multi-unit craft stall) in `CraftingGoalSystem`, `ConstructionSystem`,
  `StorageGoalSystem`, and the harvest locate-by-entity path.
- Tiers as task-type data (tier is a property of a task definition, not an if-chain in C++).
- `TaskListView` inspector enhancement: surface tier, within-tier score, bonus breakdown,
  and `selectionSummary` per option; write `DecisionTrace::lastEvaluationTime`; loosen the
  `contentBuilt` cache so the view updates live.

**Deferred**

- The forced-orders player-command mechanism (the `player_order` rung is reserved, the mechanism
  is a separate epic).
- The survival/danger rung (`survival` reserved, no threats in Phase 1 / Phase 2).
- Utility-curve scoring for within-tier factors.
- Any global scheduler or gang-work coordination.

---

## Design decisions (locked)

### 1. Priority key is (tier: int, score: float)

Compare tier first (lower number = higher priority). Score is secondary: it orders options
within the same tier only and can never lift a lower-tier option above a higher-tier one. An
option's tier is the position of its rung in the ladder of
[Queries and chains](./queries-and-chains.md#rungs), declared in
`assets/config/arbitration/priority-tuning.xml`; code and data name a rung, never a number.

### 2. Tier ladder

The rungs the decision ranks options on, in ladder order; the ladder's other rungs are for later
behavior and nothing ranks on them:

| Rung | Trigger | Status |
|------|---------|--------|
| `survival` | Active threat, flee | Reserved, not this epic |
| `critical_need` | Any need past its own critical threshold (its `<need>` entry under `assets/config/behaviors/`) | Implemented |
| `low_mood` | A low-mood episode's chain (a behavior's `<lowMood>` entry); the one rung marked `bumps` | Implemented |
| `player_order` | The order the player gave the colonist (an `<order>` entry), until its work is under way | Implemented |
| `urgent_need` | A need past its own urgent threshold: it interrupts work | Implemented |
| `own_unfinished_work` | A craft under way, and an order whose work is under way: no other work order takes him off it | Implemented (the craft at the switch gate) |
| `committed_work` | A queued craft/build and its provisioning chain | Implemented, sticky |
| `ordinary_need` | A need past the comfort threshold | Implemented |
| `opportunistic_work` | Haul loose items, stock storage, undirected harvest | Implemented |
| `idle` | Gather food for the larder, wander | Implemented |

An order starts ahead of an urgent need, however hungry the colonist is. Once an interruptable action of its chain
(a craft, a build, a teardown, a harvest) has begun, its work is under way and the order is offered on `own_unfinished_work`, so
a need turning urgent puts it down as it does any other long work (owner, 2026-12-13, WOR-1407: "what would a human
do?" A person told to do a job starts it, and takes a meal break partway through a long one). A need already urgent
when the work went under way waits for it until it is critical. A need that takes him off an order puts it down and
keeps it; he takes it up again once the need is seen to. A short order, one whose actions can't be put down (a relief,
a haul), runs to its end. The switch gate is the one place that ranks work under way on
`own_unfinished_work`, a craft at its station and an order's work alike
([Interruptable Crafts](./interruptable-crafts.md#the-ladder)).

A higher rung always wins; `survival`, at the top, always wins. The load fails, naming the rung,
when the ladder lacks `survival` or any rung the decision ranks on, or has those rungs out of order:
`critical_need` above `low_mood` above `player_order` above `urgent_need` above `own_unfinished_work` above `committed_work` above `ordinary_need` above `opportunistic_work` above `idle`.

### 3. Needs vs. work ordering (LOCKED)

`committed_work` (active work orders) sits **above** `ordinary_need` (actionable needs): a colonist
finishes a committed/queued work order before addressing a need that is only past its seek threshold. A need past
its urgent threshold (`urgent_need`) or its critical one (`critical_need`) preempts active work
([Interruptable Crafts](./interruptable-crafts.md#needs-in-three-levels), owner's decision 2026-12-13). When idle of assigned work, a hungry colonist eats
(`ordinary_need`) before opportunistic work (`opportunistic_work`) or wandering (`idle`).

Design basis: [Multi-colonist Crafting](../design/multi-colonist-crafting.md) §2b —
"Finishing is very high priority. Completing an in-progress craft outranks starting new work
by a wide margin, so if the assigned colonist leaves to sleep or eat, they come back and finish
it before taking on anything new. The station stays reserved for that colonist across the
interruption." `committed_work` stickiness is the mechanism that delivers the priority half of this.
An `ordinary_need` (eat, sleep) never preempts `committed_work`; a need that goes urgent or critical
does, and the colonist then returns to their active work order if it is still the best option. The work
is kept: a build's on its blueprint, a craft's on the station's job.
The station reservation half is not built: a crafter holds its station only through the Slot claim
the `craft_at_station` chain's `do` names (`claims="slot"`), taken at selection, which goes with the task when it
leaves for the need, so another
colonist may take the station meanwhile. The crafter's hold that would keep it is specified in
[Interruptable Crafts](./interruptable-crafts.md).

Ordinary needs are split in two (owner's ruling, 2026-11-13). A need past its urgent threshold
("very hungry") interrupts active work; a need only past its seek threshold ("slightly hungry")
waits for it, as locked above. [Interruptable Crafts](./interruptable-crafts.md#the-ladder) has
the ladder. The decision ranks options on the rungs in the table above.

This resolves the apparent tension with `ai-behavior.md`'s "Actionable Needs above Gather Food"
ordering: that document's "Gather Food / work" slot is what this spec calls
**opportunistic work** (`opportunistic_work`), which the ladder keeps below actionable needs.
Work that is committed (active order) gets its own rung, `committed_work`, above needs; the
`ai-behavior.md` design never had a committed-work tier, so this is an additive split, not a
contradiction.

### 4. Within-tier score

Factors, in rough weight order: nearest reachable source (strong preference — fixes the
known "chops a tree 70 m away over an adjacent one" issue); skill level; task age; and a
stickiness / hysteresis bias for the currently in-progress option. Exact weights are an
open question (see below).

Score factors apply only within one tier. An `opportunistic_work` option with a large skill bonus
cannot surpass any `ordinary_need` option.

The player's [work priorities](../design/game-systems/colonists/work-priorities.md) act at two places
(`libs/sim/ecs/WorkPriorities.h`):

- **Forbid** is a filter, not a score: work whose row is forbidden to the colonist is never offered, on any
  rung, and the check comes before its source query. A cut's row is by the plant, so its source query passes
  over the kinds that are off. Work he is doing when its row is forbidden stops at his next decision, a
  cut under way included, the craft or the build keeping its progress. Goods already on their way toward a root, and a packaged thing in
  his arms, are still delivered. An order the player gave him, and his needs, are no row and are untouched.
- **A priority** is the score term `workPriorityBonus`, 60 points a step from the middle, on whichever rung
  the work is on. The walk over marks stops at a ceiling on what a farther mark could score
  (`markScoreCeiling`), so every score term, this one too, is in both.

### 5. Floor constants deleted; chain becomes a tier lock

`kWorkOrderProvisionFloor`, `kStorageStockingFloor` — deleted. Their job was to prevent
distance penalties from pushing committed work below Wander; tiers make that unnecessary.

The `chainBonus` (+2000 score inflation, from
[Task Chains](../design/game-systems/colonists/task-chains.md)) becomes a **tier
classification**: a provisioning haul or harvest that is mid-chain is classified on
`committed_work` (active work order), not `opportunistic_work`. The score term disappears.

### 6. Stickiness / hysteresis

An in-progress job is interrupted only by a strictly higher tier (survival, critical needs,
forced orders). Same-tier swaps require the challenger's score to exceed the current
option's score by a hysteresis margin, preventing thrashing. When a colonist decides is a separate
matter: the 0.5 s re-eval cadence (`AIDecisionSystem::kReEvalInterval`, a constant in code, not config) and the events that decide at once
are described in [AI Behavior](../design/game-systems/colonists/ai-behavior.md#when-a-colonist-decides).
A need crossing into critical is one of those events; a need that stays critical, or a route that keeps
failing, re-decides on the interval, not every frame. This section changes only the preemption rule. The
`InProgress` bonus from priority-config.md is the within-tier hysteresis margin.

### 7. Tiers as task-type data

A task type's tier is a property of its definition or config, not an if-chain in C++. New
task types opt in to the right tier at definition time. Designers can retune tiers without
code changes. The ladder's order is config. Each offer sets its option's rung, by rung
name; a work entry names its own rung
([Behavior data migration](../development-log/plans/2026-12-14-behavior-data-migration.md)).

### 8. Pull model retained

Each colonist evaluates and picks locally; no global scheduler. This is how RimWorld,
Oxygen Not Included, and Going Medieval all scale across hundreds of agents.

---

## Model

### Decision key

```
priority_key = (tier: int, score: float)
```

Comparison: `(t1, s1) > (t2, s2)` iff `t1 < t2`, or `t1 == t2 && s1 > s2`.

### Tier classifications (current task types)

| Task type | Old base score | Rung | Notes |
|-----------|---------------|----------|-------|
| A need's chain (critical, needValue below its critical level) | 300+ | `critical_need` | Every need is met by a chain its `<satisfiedBy>` rows name |
| A need's chain (needValue below its seek level) | 100-150 | `ordinary_need` | for a need in the work table (Recreation), below the level the colonist's setting makes of it |
| Craft (queued work order, the `craft` work entry) | 40 | `committed_work` | |
| Build / Deconstruct (queued work order, the `build` and `deconstruct` work entries) | 41 | `committed_work` | |
| Site clear (a foundation's marks, the marked work entries) | none | `committed_work` | its row is the build's, by the root goal |
| Haul (its root goal a craft or a build) | 37 (floored at 20) | `committed_work` | the root's type classifies it, whatever rung its work entry names |
| Harvest (its root goal a craft or a build) | 36 (floored at 20) | `committed_work` | the root's type classifies it, whatever rung its work entry names |
| Haul (storage stocking) | 36 (floored at 15) | `opportunistic_work` | a refill goes up, below |
| Harvest (storage stocking) | 35 (floored at 15) | `opportunistic_work` | a refill goes up, below |
| Haul (opportunistic) | 37 | `opportunistic_work` | |
| Harvest (opportunistic) | 36 | `opportunistic_work` | |
| Placing a packaged thing (the `place_packaged` work entry) | 38 | `committed_work` | its entry says `goesFirst`: before the rest of the rung, except work the player ranks above it |
| An idle row's chain (gathering food) | 12 (flat) | `idle` | ranks by its place in the creature's idle rows ahead of the score |
| An idle row's chain (strolling, `human/idling`) | 10 (flat) | `idle` | the human includes it after `human/eating`, whose idle row gathers food, so it ranks below gathering food; its score is 0 |

### A refill goes up to committed work

Stocking that fills a storage container short of its minimum is on `opportunistic_work`, and goes up to
`committed_work` for a decision in which it wins over the best tilling, building, or marked work on offer
(`AIDecisionSystem::weighRefillsAgainstWork`, once the options are scored). It is weighed by its score with
`calculateRefillAgainstWork` in place of the below-minimum and cut-for-it terms; the score itself stays, so refills
rank among themselves as ever. It isn't on `committed_work` for good because it would then come before all other
stocking, however far off, and before ordinary needs with no other work to do. While work for a craft is on offer, or
a crate to install is in his hands, none goes up, nor one of an item he could fetch for a site; one he already holds goods for always does.
One his load leaves him no room for is weighed once its source is found, the walk in added to its trip, and goes up with
the carry-in that makes the room when it ranks above every refill he has room for and would be what he goes for next
(`workOnceDelivered`). None does while a thing to install or goods on him for a site wait. That carry-in stays up until the goods are in. `MinimumsBeingMet` on the container remembers each minimum from when a quarter of it is missing until it is
met, with the most that was missing. [Against other work](../design/game-systems/colonists/hauling-priority.md#against-other-work)
has what the player sees.

### Within-tier score composition

```
score = distanceFactor + skillBonus + hysteresisBonus + storagePriorityBias + belowMinimumBonus
        + boundGoodsBonus + sameGoodsBonus + waitingBonus + markBonus + workPriorityBonus
```

`distanceFactor` is a strong nearest-reachable-source term (exact formula: open question;
the old ±50 distanceBonus range is likely too narrow for a 0-250 within-tier score — see
open questions). `hysteresisBonus` replaces `inProgressBonus` and is only applied to the
option that matches the current in-progress task.

### Job lifecycle / end-conditions

Every job/goal has exactly three terminal states:

- **Done** — work completed successfully.
- **Abort / re-resolve** — target became invalid (entity gone, forgotten by memory, no longer
  reachable, or minimum already satisfied). Locate another valid target of the same goal; if
  found, resume. If none is reachable, retire the goal.
- **Retire** — no valid target exists; remove the goal from the registry. Never loop.

Specific fixes this covers:

- **Harvest loop** (`#20`): locate the harvestable by the goal's stored target entity ID, not
  by a 0.5 m proximity re-search. If the entity is gone or out-of-tolerance, abort and
  re-resolve (or retire). `StorageGoalSystem::reconcileStockingHarvests` must retire a
  stocking-harvest once the storage minimum is met or the source entity vanishes.
- **Queued craft abandonment**: `committed_work` stickiness keeps the colonist on the active work
  order; re-resolution surfaces the next provisioning step automatically when an ingredient
  source changes.
- **Multi-unit craft stall**: a counter of delivered goods on the Craft goal was never
  decremented after unit 1 consumed the station store, so the goal looked provisioned and a
  multi-unit craft hung after the first unit. Resolved by WOR-46 step 6: goals keep no counters,
  and a root's remaining need is read from the station store on every ask
  ([Task Claims](./task-claims.md#remaining-need)). Same never-stall family as the harvest loop.

Invariant: a goal **never loops** — it completes, re-resolves to another valid target, or retires.

---

## Reconciliation with prior design docs

Each entry states what this spec honors, what it supersedes, and why.

### [Colonist AI Behavior](../design/game-systems/colonists/ai-behavior.md)

Records the categorical tier hierarchy (Panic / Breakdown / Critical Needs / Player Control /
Actionable Needs / Gather Food / Wander) and the pull-model cadence.

**Honor:** the categorical-first intent is exactly what the (tier, score) key enforces.
**Extend:** the ai-behavior.md ladder had no committed-work tier; this spec adds the
`committed_work` rung (Active Work Orders) as a split of the old "work" bucket, placing committed
work above needs. ai-behavior.md names the same rungs.

### [Priority Configuration System](../design/game-systems/colonists/priority-config.md)

Records the numeric bands (Critical 30000, PlayerDraft 20000, Needs 10000, Work 1000-5000,
Idle 0), the bonus formulas, the `PriorityConfig` class, and `priority-tuning.xml`. The wide
bands were the categorical-first guarantee; the code's collapse to single-digit gaps is the bug.

**Supersede:** the band bases become a rung of the ladder; `chainBonus` becomes a tier
classification; `inProgressBonus` becomes the within-tier hysteresis margin.
**Honor:** `distanceBonus`, `skillBonus`, and `taskAgeBonus` carry over as within-tier score
factors; the 0.5 s re-evaluation interval is unchanged (`AIDecisionSystem::kReEvalInterval`); `reservationTimeout` is deleted ([Task Claims](./task-claims.md) uses no timeouts). The `PriorityConfig` class and
`priority-tuning.xml` need a targeted update post-acceptance to reflect the new factor roles.

### [Task Chains](../design/game-systems/colonists/task-chains.md)

Records `chainBonus +2000` as the mechanism for keeping provisioning chains together, plus the
stow-or-drop interruption behavior and the "critical needs interrupt chains" invariant.

**Supersede:** the `chainBonus` score inflation is replaced by `committed_work` classification
for any work whose root goal is a craft or a build. The +2000 term disappears.
**Honor:** the chain-continuation mechanism and stow-or-drop interruption behavior are
unchanged. The "critical needs interrupt chains" invariant maps directly to `critical_need`
preempting `committed_work`.

### [Work Priorities](../design/game-systems/colonists/work-priorities.md)

Records the work table: a tree of work rows as data, with Recreation among them, and a setting per
colonist per row, forbid or a priority of 1 to 9 (on or off in simple mode).

**Honor:** forbid removes the row's options at every work rung. A priority is a score term inside the
rung an option is already on and never moves it to another; with nothing set every row is on at the
middle value, so no order of categories ranks work. Each work option carries its row
([Queries and chains](./queries-and-chains.md#the-work-tables-rows)), and [Within-tier score](#4-within-tier-score) says
where each acts. Emergency and Medical rows may deserve higher rungs when their tasks land; that mapping is
deferred (see open questions).

### [Task Registry System](../design/game-systems/colonists/task-registry.md)

Records the goal-driven `GlobalTaskRegistry` (tasks generated from goals, not discovery),
discovery-gating (undiscovered entities generate no tasks), and claims on colonist tasks in place of
reservations.

**Honor:** unchanged. A goal's root and its type (`GoalType`) live on GoalTasks in the registry. Discovery
gating is unaffected. Reservations are specified separately as claims on colonist tasks ([Task Claims](./task-claims.md)).

### [Decision Trace System](../design/game-systems/colonists/decision-trace.md)

Records the `DecisionTrace` component and task-queue inspector UI (the inspector design).

**Honor:** unchanged contract.
**Extend:** add `tier` and `score` fields to `EvaluatedOption`; the inspector renders tier
label, within-tier score, and bonus breakdown per option; `selectionSummary` is rendered (it
is populated at `AIDecisionSystem.cpp:1558` but never displayed today); fix
`lastEvaluationTime` (declared, never written); loosen the `contentBuilt` cache so the panel
updates live within a selection, not only on colonist switch.

### [Crafting & Material Provisioning — Technical Architecture](./crafting-provisioning-architecture.md)

Records `servesActiveWorkOrder` as the classifier for provisioning tasks, and the priority
floor (`kWorkOrderProvisionFloor`) as the predecessor mechanism keeping provisioning above
Wander. Also records the craft-as-construction analogy and the metered-deposit / no-leftover
invariants.

**Supersede:** the priority floor is replaced by `committed_work` classification. The floor constant
is deleted.
**Honor:** the root goal's type (a craft or a build) is the classifier input, in place of the
`servesActiveWorkOrder` flag. The craft-as-construction
analogy, metered deposit, and no-leftover invariants are unchanged.

### [Task Generation Architecture](./task-generation-architecture.md)

Records that there are two distinct priority concepts: the colonist-agnostic UI display
priority (work-type tier + distance) and the per-colonist AI selection priority.

**Honor:** only the AI-selection path becomes (tier, score). The UI display path is unchanged
and maps cleanly onto the tier ladder without modification.

### [Multi-colonist Crafting](../design/multi-colonist-crafting.md)

Records workstation ownership (one colonist per active craft, station reserved across
interruptions) and the "finishing is very high priority" invariant.

**Honor:** `committed_work` stickiness is the mechanism that implements this. "Return to finish
after eat/sleep" is an urgent or critical need (`urgent_need`, `critical_need`) preempting `committed_work`, then the
colonist returning; an `ordinary_need` waits for the work order to be done.
This spec also answers the open question from multi-colonist-crafting.md, "what outranks
finish-priority?": every rung above `committed_work` in the ladder: `survival`, `critical_need`,
`low_mood`, `player_order`, `urgent_need`, and `own_unfinished_work`.

### [Colonist Needs System](../design/game-systems/colonists/needs.md)

Records critical threshold (~10% for needs like bladder emergency) and the seek thresholds
(50%, 30%, etc.) that trigger actionable-need tasks.

**Honor:** the thresholds map directly to `critical_need` (critical, ~10%) and `ordinary_need`
(actionable, below comfort threshold). These are the existing constants; "confirm thresholds"
is listed as an open question but the default is to keep them unless tuning reveals otherwise.

---

## Implementation plan

Grouped by area; each group has an acceptance note. Sequence is roughly top-down.
Not code — engine touch-points are named so the work is concrete.

### 1. (tier, score) key and comparison

- Add `tier: int` and `score: float` fields to `EvaluatedOption` (in
  `libs/sim/ecs/components/DecisionTrace.h`), replacing the single `calculatePriority()`
  float return with a comparable key type.
- Replace the `std::sort` comparator in `AIDecisionSystem::buildDecisionTrace` with the
  lexicographic (tier asc, score desc, tiebreakId asc) comparison.
- Replace the `calculatePriority()` call at the selection step with the new key comparison.
- Delete `kWorkOrderProvisionFloor`, `kStorageStockingFloor`, `kWanderPriority`, and
  `kGatherFoodPriority` constants once the tier ladder makes them redundant.

Acceptance: category ordering is guaranteed by construction; a far `committed_work` option
beats any `ordinary_need` option regardless of distance or skill.

### 2. Map current task types onto tiers

- For each task type, assign a `tier` value at evaluation time in
  `AIDecisionSystem::buildDecisionTrace` (and the individual evaluator methods that build
  `EvaluatedOption`s). The tier comes from the task type's definition / config, not from an
  if-chain — evaluators read it from there.
- Remove the `chainBonus` (+2000) score term. Instead, any Haul or Harvest option with
  `servesActiveWorkOrder == true` is assigned `committed_work`.
- The `servesActiveWorkOrder` and `servesStorageStocking` flags remain as classification
  inputs; they no longer affect a floor.

Acceptance: colonist finishes a queued Build before eating when a non-critical need fires;
opportunistic haul cannot preempt an active work order.

### 3. Within-tier score: nearest-reachable + stickiness

- Replace the flat `distanceBonus` (-50..+50) with a strong nearest-reachable-source term
  that gives a decisive preference for the closest valid target within a tier. Exact formula
  is a tuning question (see Open questions), but it must be monotonically decreasing with
  distance and dominate skill/age within the tier.
- Rename `inProgressBonus` to hysteresis margin: applied only to the option matching the
  current in-progress task, and only when comparing within the same tier. Must be large
  enough to prevent thrashing on small score differences but smaller than the distance term
  for a clearly closer alternative.
- `skillBonus` and `taskAgeBonus` carry over with the same semantics.

Acceptance: a colonist consistently picks the nearest tree/source within a tier; does not
switch tasks on every re-eval tick (hysteresis); switching to a clearly better same-tier
target still happens within one or two re-eval cycles.

### 4. Job end-conditions and re-resolution

- In `CraftingGoalSystem`, `ConstructionSystem`, and `StorageGoalSystem`: implement the
  Done / Abort-and-re-resolve / Retire lifecycle. On target invalidation, attempt to locate
  another valid target of the same goal before retiring.
- In the Harvest evaluator in `AIDecisionSystem`: locate the target by entity ID
  (`harvestTargetKey`), not by proximity. If the entity is absent from memory or the
  world, mark the option as `NoSource` rather than re-queuing to a random nearby entity.
- In `StorageGoalSystem::reconcileStockingHarvests`: retire a stocking-harvest goal when
  the storage minimum is already met or the source entity is gone.
- In `CraftingGoalSystem`: an input's remaining need is read from the live station store
  (`GoalTaskRegistry::remainingNeed`), so a consumed first unit is never still counted.
- Confirm Abort triggers on: entity gone (destroyed or unloaded), entity forgotten by the
  colonist's memory system, target no longer reachable (returns `NoSource` from the
  reachability check), or minimum already satisfied (storage goal).

Acceptance: no "no harvestable entity found" loop; a stale harvest goal retires cleanly; a
colonist re-resolves to the next valid ingredient source when one ingredient pile is claimed
by another colonist; a satisfied storage minimum stops generating harvest goals; a multi-unit
craft completes all units without hanging after unit 1.

### 5. Tiers as task-type data

- A work entry names its rung in XML, and a need's chain takes the need's rung (critical or
  ordinary). Evaluators read the rung from the entry rather than hardcoding it in C++.
- A work entry naming no rung of the ladder fails the load.

Acceptance: adding a kind of work requires only its entry to get correct ordering;
no C++ if-chain changes needed.

### 6. TaskListView inspector enhancement

- **Write `DecisionTrace::lastEvaluationTime`**: the field is declared in `DecisionTrace.h`
  but never assigned. `AIDecisionSystem` should write the current game time to it after each
  `buildDecisionTrace` call.
- **Loosen the `contentBuilt` cache** in `TaskListView::update`
  (`apps/world-sim/scenes/game/ui/views/TaskListView.cpp`): currently returns early
  whenever `lastColonistId == colonistId`. Change to also re-render when
  `lastEvaluationTime` has advanced since the last render. This makes the inspector update
  live within a selection, not only on colonist switch.
- **Enhance the per-option render** in `TaskListView::rebuildContent`: alongside
  `option.reason`, also surface the tier (as a category label), the within-tier score, and
  the bonus breakdown (distance/skill/age/hysteresis — already fields on `EvaluatedOption`
  after step 1). Show `OptionStatus` as the existing badge (Selected / Available / Blocked /
  Idle).
- **Render `selectionSummary`**: currently populated at `AIDecisionSystem.cpp:1558` but
  never rendered. Add a summary line at the top of the trace panel using the existing
  `StatusTextLine` component.

Acceptance: a player can open the task list for any colonist and see: each option's tier
label, its within-tier score, the bonus breakdown, and the status badge; the panel updates
live (each re-eval tick) without requiring a colonist switch; the winner's `selectionSummary`
is visible.

---

## Acceptance criteria (epic-level)

- Category ordering is guaranteed: a far `committed_work` option beats any `ordinary_need`
  option, with no floor constants needed.
- The regression scenarios in [docs/testing/](../testing/) pass reliably:
  - A colonist with a queued craft finishes it before eating when only a non-critical need
    fires.
  - A colonist with no queued work and a hungry need eats before opportunistic haul or wander.
  - A critical need (needValue < 10%) preempts active work.
  - A colonist consistently harvests the nearest tree, not a distant one.
  - A stale or unreachable harvest goal retires without looping.
  - A colonist sees a queued craft through its full provisioning chain.
  - A multi-unit craft completes all units without stalling after unit 1.
- The `TaskListView` inspector shows each option's tier, within-tier score, bonus breakdown,
  and status badge; updates live; shows the winner's `selectionSummary`.
- Engine tests green; new tests cover: lexicographic tier ordering, job end-conditions
  (retire on invalid target, re-resolve on valid alternative), within-tier nearest
  preference, and multi-unit craft completion.

---

## Open questions / tuning

- **Within-tier distance formula.** The old ±50 `distanceBonus` range is likely too narrow
  against a 0-250 within-tier score: a max skill or age bonus could swamp distance entirely.
  Proposed default: scale the distance term up so that "clearly closer" dominates skill and
  age — e.g. a linear term yielding 0-150 across the expected working range. Exact function
  (linear, inverse, sqrt) and range to settle during tuning.
- **Hysteresis margin value.** How large is the in-progress stickiness term relative to the
  rescaled distance term? Too small = thrashing; too large = colonist ignores a much closer
  target.
- **Critical vs. actionable need thresholds.** The boundary between `critical_need` (critical,
  ~10%) and `ordinary_need` (actionable, below comfort threshold) uses the existing constants from
  [Colonist Needs System](../design/game-systems/colonists/needs.md). Default: keep current
  values unless tuning reveals otherwise.
- **Opportunistic harvest vs. stocking sub-rank.** Both are on `opportunistic_work`. Should
  stocking (`servesStorageStocking`) rank above undirected opportunistic harvest? The flag could
  drive a sub-rank within the rung without adding a rung. Proposed default: one rung with no
  sub-rank; add one if playtest shows a need.
- **`PlacePackaged` tier.** Settled: `committed_work`, ahead of the rung's other work (`goesFirst`), and one
  carrying the thing goes on to its spot before any other work of the rung, whatever the player's numbers.
- **Emergency / Medical category tier mapping.** [Work Priorities](../design/game-systems/colonists/work-priorities.md)
  lists Emergency and Medical as the first rows of its table. When these land as concrete task
  types they likely deserve a rung above `opportunistic_work`; mapping is deferred until those task types
  are implemented.
- **Inspector layout.** How much horizontal space does tier + score + breakdown need? Does
  the breakdown collapse behind a hover/expand or always show? Panel width budget unknown.

---

## Dependencies & related docs

- [Colonist AI Behavior](../design/game-systems/colonists/ai-behavior.md) — the design-side
  tier intent, by the same rung names, with `committed_work` (Active Work Orders) as an
  explicit rung.
- [Priority Configuration System](../design/game-systems/colonists/priority-config.md) —
  the predecessor numeric-band system. Needs a targeted update post-acceptance: band bases
  replaced by the ladder's rungs, bonus roles updated. `reservationTimeout` is deleted (see [Task Claims](./task-claims.md)).
- [Decision Trace System](../design/game-systems/colonists/decision-trace.md) — the design
  contract for the per-colonist trace component and the task list display.
- [Work Priorities](../design/game-systems/colonists/work-priorities.md) — the existing
  within-tier work selection detail; remains relevant for the `opportunistic_work` score composition.
- [Task Chains](../design/game-systems/colonists/task-chains.md) — multi-step task
  continuation; the chain-becomes-tier-lock decision here supersedes the chainBonus approach.
- [Task Registry System](../design/game-systems/colonists/task-registry.md) — goal-driven
  task generation; claims are in [Task Claims](./task-claims.md); unchanged by this spec.
- [Crafting & Material Provisioning — Technical Architecture](./crafting-provisioning-architecture.md)
  — the servesActiveWorkOrder classifier and the predecessor floor mechanism.
- [Task Generation Architecture](./task-generation-architecture.md) — the two priority
  concepts (UI display vs. AI selection); only the AI-selection path changes here.
- [Multi-colonist Crafting](../design/multi-colonist-crafting.md) — workstation ownership
  and the "finish is very high priority" design basis for `committed_work` stickiness.
- [Colonist Needs System](../design/game-systems/colonists/needs.md) — need thresholds that
  determine `critical_need` vs. `ordinary_need` classification.
- [docs/testing/](../testing/) — the regression guard; the combined flow tests are the
  primary acceptance signal for this epic.
- Competitive reference (concepts, not URLs): RimWorld think-tree / WorkGiver priority walk;
  Oxygen Not Included lexicographic (priority-class, sub-priority, distance) key; Going
  Medieval discrete ordered levels. All use categorical-first arbitration; none uses a
  single additive float.
