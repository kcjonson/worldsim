# COMPLETE - 2026-12-14

# Behavior data migration

## Goal

Move everything a colonist does on purpose from hand-written C++ to behaviors, needs, actions, queries,
chains, and work entries in XML, run on the kept engine, as [Queries and chains](../../technical/queries-and-chains.md)
specifies. Move one path at a time, each path's existing tests kept as the contract, and delete the
old code for a path in the same change that moves it.

## What exists now

All of it is on `main` and on this branch.

- Needs: `NeedsComponent`, one slot per need of the creature's list. Ticket 24 deleted `kActionableNeeds`
  (Hunger was its last need, after tickets 19, 20, 21, and 22 took Hygiene, Thirst, Bladder, Digestion, and Energy
  out), with the load's both-owners check, `NeedLevels`' refusal of a human lacking one of them, and `actsOn`'s
  hand-written half: no hand-written code meets a need. Its second change deleted `TaskType::FulfillNeed`, the
  `Task::need*` fields, `EvaluatedOption`'s stored-food fields, `NeedsComponent::hunger`, and the `fulfill_need` name
  `current_task` took; a claim holder's needs are its chain's alone. Ticket 44 deleted `NeedType`: tied need options
  rank, and a chain several needs name is shown, in the order of the creature's own need list
  (`EvaluatedOption::needSlot`). Since ticket 27 Hunger's one `<satisfiedBy>` row is
  `human/eat_a_meal` (`human/fetch_food` its `have`'s fetch), and gathering food is the eating behavior's `<idle>` row
  (`human/gather_food`). Since ticket 16 each need is a
  `<need>` entry of a behavior the human includes, with its levels and its drain; since ticket 17 Recreation's
  has a `<satisfiedBy>` (`human/enjoy_nature`), since ticket 19 Hygiene's (`human/wash_at_water`), since
  ticket 20 Thirst's (`common/drink_at_water`), since ticket 21 Bladder's and Digestion's (`human/relieve_bladder`
  and `human/relieve_bowels`, and `human/relieve_both` under each while the other seeks too), and since ticket 22
  Energy's (`human/sleep`, a bed before the ground); each mood cost is a
  `<moodCost>` row of the human's `<creature>` block. Since ticket 18 `NeedLevels` reads the human's needs
  into the creature's own list, in its order, up to 16, and `NeedsComponent` holds one slot per need: mood,
  thoughts, conditions, the needs tab, the info panel, the dev `need` verb, and the developer client's
  dropdown go over the list, a mod's need included; an action may restore any loaded need; masks are a bit
  per slot; and a need chain's nearest-of round widens by the query of the `go` it first reaches.
  `kNeedLabels` and `needLabel` are gone. Before ticket 16 the decay rates were literals in
  `libs/sim/ecs/components/Needs.cpp` and the thresholds and costs were in
  `assets/world/creatures/Human/needs.xml` (PR 506, WOR-1055, replaced `mood.xml`'s averaged
  `<NeedWeights>` with summed costs there).
- The human: the asset folder `assets/world/creatures/Human/` (`Human.xml` with the `Human`,
  `Human_up` and the other facing definitions, `biped.motion.xml`, the SVGs), and its config beside them,
  found by root element (`mood.xml`, `memory.xml`, `traits.xml`, `attributes.xml`). Code names
  the definition `"Human"` in `ColonyMembership.h` (`kHumanDefinition`, the spawned `Appearance` and the
  `colonist` kind), in `GameConfig.cpp`, and in the facing variants.
- Options: `AIDecisionSystem.cpp` (ticket 24 deleted the Hunger option, its food search, and the gather-food option,
  the last of the needs loop; ticket 21 deleted `findToiletLocation`, whose grid and weights are the
  `human/place_to_relieve` query's), `holdWithNoOption`, `handleChainInterruption`,
  `acceptClaims`, `putDownUnwantedArmful`, `setDownCarriedPackage`. Every option is a chain's since ticket 41 moved the
  craft to the `craft` work entry (`assets/config/work/crafting.xml`) and deleted the craft option with `SharedWork`,
  `firstAction`, `taskFirstActionNeedsHands`, `startCraftAction`, `TaskType::Craft`, `ActionType::Craft`, the craft
  fields, `recordCraftSlotClaim`, and the factory layer of `resolveActionEntries`. Tickets 39 and 40 moved the gathering (the cut, the pile haul, and
  the carry-in) and the pull between storage containers to the work entries in `assets/config/work/gathering.xml` and
  `pulling.xml`, and deleted the hand-written builders, their start routines, the harvest and haul task types and
  fields, and their factories; the `harvest` and `haul` task groups name the chains. Ticket 38 moved clearing a build site to the `clear_site` work entry
  (`assets/config/work/clearing.xml`), whose source query `blocker` (`<from goal="blockers"/>`, ranked by the whole trip
  with `destination_distance`) picks what stands on a clear goal's footprint, gated on the tool its cut needs; it deleted
  the clear branch of `evaluateHarvestOptions`, `WorkKind::Clear`, `WorkSources::clearableHarvestables`, the clear in
  `startHarvestAction` with `CollectionEffect::clearsSource`, and the Clear checks of `nextGatheringLeg`,
  `recordChainClaims`, and `adoptsSuspended`; the `work` task group's `clear_site` names the chain. Ticket 35 moved raising a structure to the `build` work entry
  (`assets/config/work/building.xml`), whose source query `builder_spot` (`<from goal="spots"/>`) picks the place a
  builder works from: a foundation's builder spot, held as its numbered slot; a wall's allowed side; or the
  structure's nearest walkable point. It deleted `evaluateBuildOptions`, `startBuildAction`, `SharedWork::buildSites`
  with its stand points (now `queries::BuilderStands`), `TaskType::Build` with `Task::builderSlot` and
  `Task::buildBlueprintEntityId`, `ActionType::Build`, and the `Build` factory with its factory row; the `work` task
  group's `build` names the chain. Ticket 34 moved taking down a structure to the `deconstruct` work
  entry (`assets/config/work/deconstructing.xml`), whose option `offerWork` makes from `ConstructionSystem`'s
  Deconstruct goals; it deleted `evaluateDeconstructOptions`, `SharedWork::teardownSites`, the Deconstruct half of
  `startBuildAction`, `TaskType::Deconstruct`, `ActionType::Deconstruct`, and the `Deconstruct` factory with its factory
  row; the `work` task group's `deconstruct` names the chain. Ticket 33 moved placing a packaged thing to the `place_packaged`
  work entry (`assets/config/work/placing.xml`, the first `<work>` entry shipped), whose option `offerWork` makes from
  `BuildGoalSystem`'s placement goals, now kept up every frame; it deleted `evaluatePlacePackagedOptions`,
  `startPlacePackagedAction`, `TaskType::PlacePackaged` with its `place*` fields and `chainStep` use, the
  `PickupPackaged` and `PlacePackaged` factories and action types, `SharedWork::packages`, and
  `setDownUnplacedFurniture`, whose place the set-down hands rule `setDownCarriedPackage` takes, run at any selection; the `work`
  task group's `place_packaged` names the chain. Ticket 30 deleted the wander option, `generateWanderTarget`, and
  `TaskType::Wander` (with its `current_task` name `wander`): wandering is `common/wandering`'s idle row, which the
  human includes last, so it ranks below gathering food. An idle row whose chain walks first to a place its query draws
  around the creature (`firstGoDrawsAPlace`) is the engine's wander: it is not offered while a nav system has no mesh,
  scores 0, is no option when no drawn point fits, decides every frame while it walks, keeps its point (asking nav
  nothing) unless its route failed or waits on ground still to be meshed, leaves no verdict on a failed point, and its
  walk ends where the movement does. With no option at all the colonist holds with no task, its reason "Waiting for the
  area to settle", and decides at the interval. `putDownUnwantedArmful` is the idle hands rule, run at any
  idle outcome (an idle row's chain or the hold).
- Actions: `components/Action.h` (`Action::fromEntry`, the `ActionRowTarget` variant held in `Action::rowTarget`, one
  struct per kind of thing a row acts on), `systems/ActionSystem.cpp` and
  `systems/action/{NeedActions,HarvestActions,HaulActions,CraftActions,BuildActions}.cpp` (`headTo`, the row
  primitives `applyTake`, `applyPut`, `applyCraft`, `applyInstall`, and the work's, the craft's readiness, `craftReady`
  and `craftInputsHeld`); since ticket 41
  every action runs as a chain's `do`. Every action but Sleep and `human/enjoy_nature` is non-interruptable; Sleep pays at its end,
  and `human/enjoy_nature` pays along. Since ticket 19 `human/wash`, since ticket 20 `common/drink`, and since
  ticket 21 `human/urinate`, `human/defecate`, and `human/relieve_both` (each labelled Toilet), and since ticket 22
  `human/sleep` (labelled Sleep; from the choice of its chain until it ends `Task::boundForSleep` is set, which
  `ClaimIndex::addSuspended` reads), and since ticket 24 `human/eat` (labelled Eat) and the `take` group (`harvest`,
  `pickup` labelled Pickup, `withdraw`), runs only as a chain's
  `do`, with no
  factory or factory row of its own, and an action a chain performs has a `label` (a load
  error without one), which the task list's action line shows. Since ticket 44 an action has no type: it runs
  while it holds its entry's values, and the dev readback names it by its entry's id.
- Food services: since ticket 23, `FoodServices.{h,cpp}` holds `mealUnits` (the meal amount),
  `sourceAvailability` (what a pile or storage container has left for one taker, and the free-before-held line), and
  `makeRoomToEat` (a free function taking the world, the pack, the task, and the drop callback). Since ticket 24 it
  holds `mealShortfall` too (what a meal for the needs a chain serves is sized to), the query evaluator calls
  `mealUnits` and `sourceAvailability`, the chain runner's meal takes `makeRoomToEat`, and the decision resizes a
  meal its running chain walks to at each decision (`AIDecisionSystem::resizeMeal`). `NearestOfRound` and the
  hand-written search's helpers in `components/MemoryQueries.h` are gone; it holds `kNearestOfCount` alone.
- Work services: since ticket 36, `WorkServices.{h,cpp}` holds the `for_goal` amount (`netOfOwnCargo`, what a root
  wants of him net of his own cargo, and `forGoalAmount` over `ForGoalBounds`, the smallest of the need, the source's
  share or most per cut, the destination's room, and what one take lifts), the `carried` amount (`carriedToward`, his
  cargo toward a root, and `carriedAmount`, what a carry-in delivers), the gathering rank (`gathersFor`,
  `deliveringTo`, and `gatheringRank` over `GatheringLeg` and `GatheringStanding`), and the destination reach test
  (`destinationReachable`). The work entries' options (`offerWork`, `sizeWorkOption`, the destination gate in
  `resolveChainTarget`) and the chain runner's carried count (`ActionSystem::carriedForChain`) call them. A storage
  container's room net of others' inbound is `StorageContainerRoomCache::roomNetOfInbound`. The work entries with
  `gathers` rank by `gatheringRank` (`rankGatheringLegs`), hand their cargo from chain to chain under one instance
  (`nextGatheringLeg`, `ChainStart::handed`, `gatheringCargo`), decide again when a leg lands, and carry the gathering's
  gates; `deliveringTo` and `deliveryDestination` read chain tasks.
- Claims: `systems/ChainClaims.{h,cpp}`, `ClaimIndex.{h,cpp}`, `Task.h` (claims, `SuspendedWork`, `deliveryChosen`);
  every claim is named on a chain's step since ticket 41, the craft's station slot on its `do`.
- Goals: `GoalTaskRegistry.{h,cpp}` (`GoalTask::type` is a `GoalType`), `StorageGoalSystem`,
  `CraftingGoalSystem`, `BuildGoalSystem`, `ConstructionSystem`, `ColonyGoalWork.cpp` for the panel.
- Thought sources: `ThoughtTypes::resolveEntries` resolves each action source to its action entry
  (`assets::EntryHandle<assets::ActionEntry>`), which `ThoughtSourceSystem` matches the actions heard against. The
  thought data names actions by entry id since ticket 11 and needs by need id (`need="hunger"`) since ticket 16.
- Colony membership: since ticket 32, `ColonyMembership.{h,cpp}` holds the `ColonyMember` tag, granted when the
  colony spawns a human (`joinColony`) and removed by a `<leave_colony/>` step or the dev `leave-colony` verb
  (`leaveColony`). Colony work (the hand-written builders, the craft options, and the `<work>` entries), player
  sight, the colonist list, selection, the details dialog, and drawing unseen movers read it; needs, mood, thoughts,
  traits, claims, and the human's own memory and vision do not. The kind `colonist` (`ecs::kColonistKind`), in a
  condition or a query's `<from kind>`, is answered by the engine: a recently seen human who is a member. A human
  who leaves drops the colony work he is doing at his next decision, and the goals count members' memories only.
- Orders: since ticket 31, `assets/config/orders/orders.xml` ships `relieve_here` (on the ground, running
  `relieve_at_target`, which performs `human/urinate`). An order given (`AIDecisionSystem::issueOrder`, the dev
  `order` verb) is the `PlayerOrder` component on the colonist, offered on the `player_order` rung
  (`DecisionRungs::playerOrder`) at each decision as a chain option of kind `ChainEntryKind::Order`, and dropped when
  its chain ends, is refused, or cannot be done (before it starts, only when nothing above its rung is
  selectable), when another option takes him from it, when he takes direct control or leaves the colony, and when
  the library is rewired. A second order replaces the first, and a running order's chain whose order he no longer
  holds is taken off. An order keeps his suspended work as a need does; an order's chain whose first `go` asks a
  query is a load error.
- Config: `assets/config/work/categories.xml`, the seven work categories as `<category>` entries (ids,
  labels, order, `canDisable`; ticket 37 deleted `legacy/work-types.xml`, `WorkTypeRegistry`, and
  `<WorkCategoryOrder>`, with the work types, which nothing read, and `Skills::canPerformWorkType`), and
  `assets/config/arbitration/priority-tuning.xml` (the `<ladder>`, read by `PriorityConfig::decisionRungs`
  and the work entries' `rung`; `<TaskTiers>` deleted by ticket 10). Ticket 9 deleted `task-chains.xml` and `TaskChainRegistry`.
- No closed list names what a creature does: ticket 44 deleted `TaskType`, `ActionType`, and `NeedType`. The
  condition vocabulary's `<TaskGroup name="work">` lists chain ids.
- Tests: `ChainClaims.test.cpp` (about 100 flow tests of claims, gathering, hunger, hands),
  `AIDecisionSystem.test.cpp`, `ActionSystem.test.cpp`, `BuildAction.test.cpp`, `ClaimIndex.test.cpp`,
  `GoalTaskRegistry.test.cpp`, `StoreOrDrop.test.cpp`, the goal-system suites, and the benches in
  `AIDecision.bench.cpp`. A test names the chain a task runs (`isRunning`), not a task type. The work decision benches set every need to 100, so they cover no needs path.
- Scenarios: 22 covers sleep, 23 relieving (and the bio pile), and 24 the pull between storage containers. Scenario 19
  breaks the need entries in `assets/config/behaviors/` and the human's `<creature>` block; scenario 21
  expects Recreation under Needs with the six acted on and Temperature alone dimmed under Comfort;
  scenario 28 covers enjoying nature.

## Rules for the move

### Values carried over

Every shipped entry reproduces the hand-written behavior and its values, as the spec's shipped tables
give them: eating one unit a decision until hunger is above seek (since ticket 27 a meal eats to 95), carried food eaten at once, the
strict free-before-held food rule, relief at 2, 4, and 5 s with the toilet finder's grid and weights
and its ground fallback, Wash and Eat needing free hands, Sleep paying at its end with any bed taken
before the ground, Craft fixed-duration and Craft, Build, and Deconstruct non-interruptable, no urgent
rung and a decision at once only on critical, and wander pinned below gathering. Relief decides on
arrival whether it covers both needs, as the code does, through the engine's re-check where a need
chain's walk ends. Two things differ from the start, and both are in the spec's
[Changes to behavior](../../technical/queries-and-chains.md#changes-to-behavior): a need not below seek on arrival is
not met, where the code always meets the need it set out for; and enjoying nature, which is new,
owner-requested as WOR-1054.

Every other section of Changes to behavior is its own ticket after its path has moved. It lands only
with the owner's sign-off and lists the test expectations it changes.

### Seams

During the move both paths run, on disjoint ground that phase 7 deletes:

- Needs: a need is owned by the data path if and only if it has a `<satisfiedBy>`. `kActionableNeeds`
  was the old loop's list. Each need's move added the row and removed the need from the list in one
  change, and the loader failed if a need was in both, until ticket 24 moved the last need and deleted both.
- Idle: the human's `<idle>` rows against the old wander and gather-food builders, until ticket 24 moved gathering
  food and ticket 30 wandering; every idle option is an `<idle>` row since.
- Work: per goal type and source, by which `evaluate*Options` call remains against which `<work>`
  entries exist. Since ticket 33 the placement goal is the `place_packaged` entry's alone, since ticket 34 the
  Deconstruct goal the `deconstruct` entry's, since ticket 35 the Build goal the `build` entry's, since ticket 38
  the Clear goal the `clear_site` entry's, and since tickets 39 and 40 the Harvest and Haul goals the gathering's and
  the pull's entries', and since ticket 41 the Craft goal the `craft` entry's: no hand-written work is left.
- Starts: `ActionSystem::update` sends a task whose chain runs to the chain runner, whose do steps start
  through one start path; a task with no chain (a player's move order) only clears on arrival. Since ticket 44 a
  task has no type: it is active while its chain is (`ChainProgress::active`), and an option is always a chain's.
- No closed list names the needs. A need option is shown by its slot in the deciding creature's need list, and two
  tied need options rank in that list's order, the creature's own. A test reaches a need by its id
  (`NeedsComponent::get("hunger")`, `slotOf`, `bitOf`), and compares an option's slot with the shipped human's
  (`ecs::testing::shippedNeedSlot`).
- The needs: a need id is a need only when a behavior or a creature brings it, and the human's eight
  come from the behaviors it includes. `NeedLevels` reads the human's needs into the creature's list in
  its order, and the load fails on
  more than 16 needs and on a `<drains>` with `<rate>` rows, which nothing evaluated then. WOR-1297
  evaluates them in the decay (energy held asleep), and the refusal went with it. The load's refusal of a human without a need of
  `kActionableNeeds` went with `kActionableNeeds` in ticket 24. An action's `<restore>` and `<consume>`
  rows name any need the library loaded, by its interned id.
- Action values: every action entry is resolved at load (`ecs::ActionEntries`, `resolveActionEntries`), and
  every action applies its entry's resolved rows through the one primitive per effect kind. No factory is
  left: a chain's `do` starts the action from its entry and supplies only the targets and context the rows act on.
- No cargo handoff spans two runners: gather food moved with Eat, and the pull moved in the same change as the
  gathering's carry-in (tickets 39 and 40), so every cargo handoff is a chain's (`nextGatheringLeg`), and the craft
  carries none.

### Porting tests

- Assertions on observable results stay textually unchanged: need values, inventory, claim lists,
  positions, event counts, action names, durations.
- `task.type == TaskType::X` becomes a helper per path (`isRunning(task, "human/wash_at_water")`), with
  the mapping in the PR. Narrowing to the exact chain is allowed; weakening (to `isActive()`, say) is
  not.
- Setup goes through real selection, or through one `startChainAt(colonist, chain, step, target)`
  helper. No test writes chain-state fields directly. A test that builds an `Action` by factory builds
  it from the shipped entry instead and asserts the same values.
- `scripts/test-assertions.mjs` compares the EXPECT and ASSERT count of every test between base and
  head and fails on any drop. It runs on every path PR. A renamed, split, folded or merged test still
  fails it; the PR lists each old key against its new keys with the counts from the script's `NEW`
  and `RISE` lines.
- A port that needs an expectation changed stops the path and goes to the owner.

## Phases

Ordered by risk, least first: the engine is proven on new, solo behavior before anything stable moves,
needs move before work, and the claims-heavy work moves last. Every phase's exit includes the full
suite (all nine test executables) and the assertion-count script.

### Phase 0: preparation

On the old code, with no behavior change except the owner-approved mood rule: the spec fixes in the
other documents, the scenarios and the relief-spot test that guard paths with none, the benches the
needs path lacks, the assertion guard, summed mood costs, `GoalType`, and the human's asset folder and
config moved to their homes.

Scenarios: the three new ones (sleep, relieving, the pull between storage containers), verified on `main`; 12, 18, 19, 21
after the folder moves.

### Phase 1: the engine

The loaders for the behavior library, the shared folders, and the creature block, with their load
errors on the loading scene; the named ladder; action entries as the one source of action values,
with thought sources matched by entry id; facts and queries with the definition cache and the
per-definition spatial index; the primitive effects; the chain runner on `Task`; chains in the
decision.

Proves the 22 runner requirements on synthetic chains in `Chains.test.cpp`, and query evaluation at
10,000 remembered items.

Scenarios: 18, and 19 with new steps for the new folders' errors.

### Phase 2: needs as data

The human's needs load from behaviors with their levels and drains (no change of shape); then enjoy
nature (WOR-1054, paused until this phase), the engine's first need end to end and the first
`<satisfiedBy>`; then `NeedsComponent` as the creature's own list, and every system that iterates
needs over it.

Scenarios: 12, 18, 19 updated, 21 updated (Recreation no longer dimmed), and a new enjoy-nature
scenario.

### Phase 3: the existing needs, one at a time

Wash, Drink, relieving, Sleep, then Eat with gather food. Each moves its chain, queries, action, and
`<satisfiedBy>`, and deletes its cases from the needs loop, `needToCapability`,
`firstAction`, `startNeedAction`, and the factories, in one change. The food services are
first extracted from the old hunger code as a refactor, so the Eat change is smaller. After their paths
have moved, the need-side behavior changes follow, each signed off by the owner: the urgent-need rung,
the sleep curve, eating to full at a place to eat, food preference, and the sampled relief spots.

Scenarios: 21 (Wash, Drink), the sleep and relieving scenarios, 12 (Eat and gathering food).

### Phase 4: idle and orders

Wander and the idle put-down; orders with a dev verb; colony membership. Direct control stays engine.

Scenarios: 13, with a wander step.

### Phase 5: colony work, one path at a time

Place packaged, deconstruct, build, the site clear, the gathering (cut, pile haul, carry-in together),
the pull between storage containers, then the craft, then interruptable crafts as a behavior change signed off by the
owner. The work services are first extracted from the old builders as a refactor.

Scenarios: 02 step 10 and 03 (place packaged), 03 step 10 (deconstruct), 03, 04, 15 (build), 02
(gathering), the pull scenario, 01 (craft).

### Phase 6: low-mood behaviors

WOR-951 (behavior definitions as data) under WOR-919 (Colonist mood: low-mood behaviors, refusal, and
colony failure): behaviors with `<lowMood>` entries, the `low_mood` rung, weighted targets, `count_of`
and `per`, `mood_source`, and the log-only chains.

Scenarios: 18.

### Phase 7: retire what is left

Delete the closed lists and bring the docs to the code.

Scenarios: 01, 02, 03, 04, 12, 13, 15, 18, 19, 21, enjoy nature, sleep, relieving, and the pull.

## Tickets

46 tickets, numbered 1 to 45 with 15a beside 15. "Suite" means all nine test executables and the
assertion-count script pass. A ticket marked "behavior change" lands only with the owner's sign-off.

### Phase 0

1. Fixes in the other documents.
   - Built: `interruptable-crafts.md`'s ladder with the `low_mood` rung and the bumping rule by rung
     name; `INDEX.md`'s ladder text; `ai-behavior.md`'s rung table and its "only critical needs
     preempt" sentence; `mood.md` (needs from the creature's behaviors and tasks from chain ids,
     low-mood behaviors as `<lowMood>` entries in behaviors, the do-step rule for modders, leaving the
     colony as `<leave_colony/>`, the "Leaving the colony" list without bold lead-ins, colonists as
     humans with membership); `thoughts.md` (the bubble peak at 3.5, the colony-wide amount decaying
     by half-life); `needs.md` (the mood cost given by the creature that has mood, in the human's
     definition, in place of "Each need's cost is on its own entry" and the old `mood.xml` path;
     Recreation drains steadily and only enjoying nature restores it; the Temperature status line
     out); `player-control.md` (no direct control or orders during an episode).
   - Deleted: none.
   - Must pass: review.
   - Depends on: none.
2. Scenarios for sleep, relieving self, and the pull between storage containers; a relief-spot rule test.
   - Built: three scenarios verified on `main`; a `findToiletLocation` test pinning 1.5 m off water,
     the proximity sums toward waste and away from food, a latrine before the ground, and the ground
     fallback.
   - Deleted: none.
   - Must pass: the scenarios, sim-tests.
   - Depends on: none.
3. Need, idle, and vision benches.
   - Built: `BM_NeedDecision` (hungry and thirsty colonists, 9,500 edible and 500 water memories, the
     memory's 10,000 cap, 1 and 8 colonists), `BM_IdleDecision` (wandering colonists deciding every
     frame), a vision remember and forget bench, a visit count in `FindsANeedSourceInALargeMemory`.
   - Deleted: none.
   - Must pass: the benches; baselines recorded only with both machine checks `idle`.
   - Depends on: none.
4. Test assertion guard.
   - Built: `scripts/test-assertions.mjs`.
   - Deleted: none.
   - Must pass: the script reports no drop on a no-op change and catches a deleted assertion.
   - Depends on: none.
5. Mood as summed need costs (WOR-1055, PR 506).
   - Built: the sum rule per `needs.md`, each cost on the human's need entry in `needs.xml`, with
     Temperature's cost 60.
   - Deleted: the averaging, `<NeedWeights>`.
   - Must pass: `MoodSystem` tests with their owner-approved expectation changes, scenario 18.
   - Depends on: none.
6. `GoalType` on goals.
   - Built: `GoalTask::type` becomes `GoalType`, mechanically, with `clear` its own type.
   - Deleted: `TaskType` on goals.
   - Must pass: suite.
   - Depends on: none. Not in parallel with ticket 10 (both touch `AIDecisionSystem.cpp`).
7. The human's asset folder.
   - Built: `assets/world/colonists/Colonist/` moved to `assets/world/creatures/Human/` with
     `Human.xml` and the definitions renamed `Human`, `Human_up`, and the rest; `GameScene.cpp`'s
     `Appearance`, `kinds.xml`'s mover, and every other use renamed.
   - Deleted: the old folder; the staged copy beside the exe pruned.
   - Must pass: suite, scenarios 12, 13, 18.
   - Depends on: none.
8. The human's config into its folder.
   - Built: `mood.xml`, `memory.xml`, `traits.xml`, `attributes.xml`, and `needs.xml` (with its costs)
     read from `assets/world/creatures/Human/` by root element; `WorkConfig.cpp`, `ColonistRules`, the
     loaders' comments, and scenario 19's paths pointed there.
   - Deleted: `assets/config/colonists/`.
   - Must pass: suite, scenarios 18, 19.
   - Depends on: 5, 7.

### Phase 1

9. Entry loaders.
   - Built: the `assets/config/behaviors/` loader (one behavior a file, ids from paths unique per entry
     type, short ids inside a folder, the shadowing warning, duplicate full ids an error, so a mod
     adds and never replaces); the
     `actions`, `work`, `orders`, `facts`, and `arbitration` loaders; the creature loader as the spec's
     Loading a creature states; the reserved `script` attribute; errors naming file, entry, element,
     and attribute on the loading scene. In the same change `priority-tuning.xml` moves to
     `arbitration/`, and `action-types.xml` and `work-types.xml` move to `assets/config/legacy/` with
     their registries pointed there, so no owned folder holds a root it does not own.
   - Deleted: `task-chains.xml`, `TaskChainRegistry`, their `ConfigValidator` checks.
   - Must pass: assets-tests loader errors, scenario 19 with new steps.
   - Depends on: 1, 8.
10. Named ladder.
    - Built: `<ladder>`; `classifyTier` maps to rungs by name (the existing five only).
    - Deleted: `<TaskTiers>`, `kTier*`, `readBaseTiers`.
    - Must pass: suite unchanged.
    - Depends on: 6, 9.
11. Action entries are the one source of action values.
    - Built: every shipped action as an entry with the factories' values; the factories read
      duration, interruptability, hands, and amounts from the entries; thought sources matched by
      action entry id, with `events.xml` and `work.xml` renamed to the entry ids (`human/eat`,
      `human/sleep`, `craft`, `build`).
    - Deleted: `legacy/action-types.xml`, `ActionTypeRegistry`.
    - Must pass: suite unchanged, scenarios 18 and 21.
    - Depends on: 9. Parallel with 10.
12. Facts and queries.
    - Built: the fact registry with scopes, ranges, and tuning from `facts/`; the definition cache; the
      per-definition spatial index in `Memory`; the nearest-first walk with horizons; rows including
      `prefer`; `fallback` rows; `pick`; `place="around"` and `place="grid"` (deleted by 29); the claims
      pass-over; Reserved rows; the wait when everything is passed over.
    - Deleted: none.
    - Must pass: new `Queries.test.cpp` (10,000 memories, no allocation warm, determinism), the vision
      bench within noise.
    - Depends on: 9. Parallel with 10 and 11.
13. Primitive effects.
    - Built: one primitive per effect kind, taking the resolved row and the action's context, which
      every action applies in the order written; every action entry resolved at load, with the engine's
      rules as load errors; `pays` and `curve`; the open-ended forms (`<work>`, `<restore upTo>`, and
      `<consume upTo>` in rounds); the `<craft>` service at start and completion; the construction
      guards in the `<work>` primitive.
    - Deleted: the old `apply*Effect` functions; `NeedEffect`, `ConsumptionEffect`,
      `ProgressEffect::deconstruct`, `Action::spawnBioPile`, and the factories' copies of entry values
      (`restores`, `consumes`, `spawns`).
    - Must pass: effect unit tests, suite unchanged.
    - Depends on: 11.
14. Chain runner.
    - Built: `TaskType::Chain`; chain fields on `Task` with their `clear()` rules; the one `do` start
      path, which supplies the step's target, item, and amount to the action's effect context and target
      data, and the durations from durability and from the job; `go` through `headTo`; step end events;
      `have`; `run`, `think`, `need`, `drop`, and `leave_colony` steps. `Action::fromEntry` takes an
      action type while any factory remains.
    - Deleted: none.
    - Must pass: `Chains.test.cpp`, the 22 runner requirements on synthetic chains, except what the runner
      does not meet on its own: requirement 3, requirement 4's yield to the same rung, requirement 8's
      verdict, requirement 14's total order, requirement 15, and requirement 18, whose named tests ticket 15
      owns.
    - `leave_colony` is refused at load: it ends colony membership, which ticket 32 builds at runtime.
    - Depends on: 12, 13.
15. Chains in the decision.
    - Built: chain options; identity in `isOptionCurrentTask`; claims on steps sized at selection; one
      option for a chain several needs name, ranked by the needs it serves; the hands key; trace rows
      naming entries; every `TaskType::Chain` consumer listed under Seams.
    - Also: `QueryEvaluator::forget` called when a creature is destroyed; one decision's route answers
      shared by every query that asks; the claim holder given the need id and rung the eater rule needs,
      in place of the `TaskType::FulfillNeed` task type and the idle rung the evaluator's `takes()` reads
      (until then a chain's claims take a thing from another creature only on the idle rung).
    - With the runner: call `ActionSystem::startChain` and handle its false return for a chain that
      finished at once; append the task to the claim index after selection and wire `ChainWiring::appendClaims`
      to `AIDecisionSystem::appendClaims`; replace the interim `chainHolds` rule with identity plus
      hysteresis (requirement 3, and requirement 4's yield to the same rung); wire `setChains` in GameScene
      with a kept EntryLibrary, a kept ChainEntries, and one QueryEvaluator shared with the decision; give
      the runner the colony's storage container list and `QueryRequest::goal`; fill `ChainGoal::goalId`,
      `ChainGoal::cargo`, and `ChainGoal::expectedYield` from the option (ticket 39 supplies the handed
      cargo value); pass the decision's resolved target to a `go` inside an unmet `have`'s fetch; re-query a
      target claimed against or given a route verdict mid-walk, and a storage container, entity, or creature target gone
      mid-walk.
    - Owns the named tests of requirement 3 (hysteresis on a chain), requirement 8 (`verdictKeyOf`'s chain
      branch, which needs a mesh), requirement 14 (total order), requirement 15 (bounded lookups), and
      requirement 18.
    - Left out, ticket 39's: `ChainGoal::cargo` stays 0 (no cargo is handed to a chain), and `nextGatheringLeg`,
      `rootStillWants`, and the suspended record's adoption read no chain option.
    - Deleted: none.
    - Must pass: `Chains.test.cpp` decision cases, the validator on, `BM_WorkDecision` and
      `BM_ClaimIndexRebuild` within noise; `BM_ChainWorkDecision` added beside them.
    - Depends on: 10, 14.
15a. Conditions on rows.
    - Built: the `when` on `<satisfiedBy>`, `<idle>`, and query rows compiled at load against the condition
      vocabulary and evaluated for the deciding creature, so a row whose condition is false or Unknown offers no
      option and a query row whose condition is false or Unknown does not apply; the load warning for two
      `<satisfiedBy>` rows of one need or two `<idle>` rows of one behavior whose conditions are exact negations of
      each other; a trace row for a need below seek none of whose rows applies.
    - Deleted: the load warning for a row with a condition, and the query's answer that its condition is not
      evaluated.
    - Must pass: new tests (a `<satisfiedBy>` row offered only while its condition holds, an `<idle>` row likewise,
      a query row applied only while its condition holds), suite unchanged.
    - Depends on: 15.

### Phase 2

16. Need entries load.
    - Built: the human behaviors' `<need>` entries without `<satisfiedBy>`; the human's includes;
      levels and drains read from entries; the costs from `needs.xml` as `<moodCost>` rows; the fixed
      array kept; `assets/config/thoughts/needs.xml` renamed to need ids (`hunger`).
    - Also: `human/enjoying_nature` and `human/temperature` ship holding only their need (Recreation's
      drain, Temperature's `<setBy>`), since every need comes from a behavior; `NeedLevels` moves from
      the colonist rules to the config load beside the action entries, resolved from the library.
    - Deleted: `needs.xml`, `NeedLevels`' match of config names against `kNeedLabels`, the decay
      literals, `EntrySources::trackedNeeds`, `ecs::trackedNeedIds`, `assets::NeedsConfig` and the
      `<Needs>` root of a creature folder.
    - Must pass: suite unchanged, scenario 19 rewritten.
    - Depends on: 9.
17. Enjoy nature (WOR-1054, owner-requested new behavior).
    - Built: `human/enjoying_nature`'s chain, query, and action, and the `<satisfiedBy>` on the Recreation
      need its file already holds, whose need option the decision offers through ticket 15's chain options;
      the both-owners load check; the needs tab grouping by `<satisfiedBy>`. Without that check, a need both a
      hand-written option and a `<satisfiedBy>` row serve can show a FulfillNeed option beside a "no way to meet
      it" trace row; the check removes that.
    - Values: the owner's starting values, 5 Recreation a game hour for at most two game hours, as a
      fixed 120 s action paying 10 along (the spec's open-ended 2 a minute up to 90 is replaced); the
      spec's `pleasant_spot` query (8 points within 30 m, weighted toward near); no thought on finishing,
      since the spec names none.
    - The needs tab reads `AIDecisionSystem::actsOn`, the hand-written list or a `<satisfiedBy>` row of the
      colonist's creature, in place of `kActionableNeeds`.
    - Deleted: the needs tab's own `actedOn` over `kActionableNeeds`.
    - Must pass: new tests (`EnjoyNatureTest.ABoredColonistWalksOutAndGainsRecreationAsHeGoes`,
      `EnjoyNatureTest.HungerPullsHimAwayAndHeKeepsWhatHeGained`,
      `ChainsTest.TheLoadRefusesANeedTheHandWrittenNeedsCodeAlsoMeets`), scenario 21 updated, scenario 28
      (enjoy nature).
    - Also: a running chain's option keeps its place target at every decision, without asking the place
      query again (`EnjoyNatureTest.TheRunningOptionKeepsTheSpotHeIsOn`,
      `EnjoyNatureTest.OrdinaryHungerTakesHimOnlyOnceRecreationIsAboveSeek`,
      `FickleNatureTest.AQueryThatWouldAnswerNothingMidWalkDoesNotDropTheWalk`), and
      `AIDecisionSystemTest.ActsOnTheNeedsTheHandWrittenCodeOrASatisfiedByRowMeets`.
    - Left out: "outdoors". The design's "anywhere outdoors" is not in the spec's query; it needs a fact
      that tells a place inside a room from one outside, which none of the facts is. A colonist in a walled
      room may pick a spot inside it.
    - Depends on: 15, 16.
18. Needs as the creature's list.
    - Built: `NeedsComponent` as a list of capacity 16 with ids; mood, thoughts, conditions, the UI,
      the dev handler, and the developer-client dropdown over the creature's needs; masks per slot;
      `roundWidening` per query; `NeedType` kept as the old loop's handle.
    - Also: the creature's list is `NeedLevels`' `NeedList`, shared by every colonist's component for its
      ids' names and labels; each `NeedType` resolves at load to its slot, and a human without one of
      `kActionableNeeds` is a load error (scenario 19 step 39 reworded); more than 16 needs is a load error.
      At run time a need is an interned id or a slot: the need term, the thought sources, the chain rows, the
      `<need>` step, and the action rows go through `NeedSlots`, which matches a library's need ids to a
      creature's list by name once per list. `<restore>` and `<consume>` take any loaded need. The
      claim index reads a need task's bit from its holder's needs. The old loop's own nearest-of rounds stay
      keyed by its need choice slot; a need chain's by the query of the `go` it first reaches.
    - Deleted: `kNeedLabels`, `needLabel`, `needBit`, the fixed arrays (the component's, `NeedLevels`',
      `Mood::needContributions`' and the thought sources' by `NeedType`), the `<need>` step's resolved
      `NeedType`, the action rows' `NeedType` and their "is no need the sim tracks" refusal, and `NeedLevels`'
      two load errors for a need outside the fixed list.
    - Must pass: `NeedLevels.AModFolderAddsANeedToHumans` (a mod's behavior folder and a creature file add
      a need to humans with a chain whose action restores it: it loads after the shipped eight, NeedsDecaySystem
      drains it, MoodSystem costs it, and the conditions read it), `NeedLevels.ACreatureHoldsAtMostSixteenNeeds`,
      `NeedLevels.ACreatureOfSixteenNeedsUsesEverySlot`, `NeedLevels.ACreatureWithoutTemperatureLoads`,
      `ChainMeshTest.ANeedChainsRoundWidensByItsFirstGosQueryAndARoutedRoundStartsItOver`,
      `ChainMeshRunTest.ANeedChainOpeningWithRunWidensByTheRunChainsGoQuery`,
      `ActionEffectsTest.ACreatureWithoutARowsNeedIsNeitherRestoredNorRunTowardIt`, suite unchanged; scenario 18's
      mod's-need section.
    - Depends on: 16, 17 (both touch the needs loop).

### Phase 3

19. Wash.
    - Built: `human/washing`'s chain and action, its `<satisfiedBy>`.
    - Deleted: the Hygiene cases, `Action::Wash`.
    - A chain's action names its entry id in the log and the dev API (`Started human/wash action`), so
      scenario 21's log steps (12 and 13) change; this ticket edits `docs/testing/scenarios/21-colonists-wash.md` to
      match.
    - Also: `ActionType::Wash`, `FactoryAction::Wash` with its factory row in `ActionEntries`,
      `ActionEntries::wash`, and `NeedsComponent::hygiene` go with the factory. The examples that named
      hygiene as a need the old loop meets move to another it still meets: scenario 19 steps 38 and 39 and
      the load tests to thirst or digestion, the factory-shape cases and `config-loading.md`'s example to
      `common/drink`.
    - Also, for parity with the hand-written path: a need chain's query asks first the source a running need
      task heads for, and the hand-written needs read a need chain's step target as theirs
      (`ThirstOnTheWayToWashDrinksAfterAtTheSameShore`); a hand-written option ranks before a tied chain
      option whatever the ids (`ThirstWinsAShoreTieWithTheWashingChainFirstInTheLibrary`); a met need a chain
      meets has a satisfied trace row; a need chain's option reads as a hand-written need's; the details tabs
      name a need chain's need; and an `<action>` has a `label`, which the task list shows and every action a
      chain runs has.
    - Must pass: `GrubbyColonistWithNoKnownWaterDoesNothingAboutIt`,
      `GrubbyColonistWalksToKnownWaterAndWashes`, `ThirstyAndGrubbyColonistDrinksThenWashes`,
      `EquallyLowThirstAndHygieneAtOneShoreTieBreakToThirst`,
      `CriticalHygieneOnTheWayToDrinkWashesFirstAtTheSameShore`; scenario 21.
    - Depends on: 18.
20. Drink.
    - Built: `common/drinking_at_water`, with the Bladder effect.
    - Deleted: the Thirst cases, `Action::Drink`.
    - The log and dev API name the entry id, so scenario 23 step 14 changes; this ticket edits
      `docs/testing/scenarios/23-colonists-relieve-themselves.md` to match.
    - `common/drink` gets `label="Drink"`, so the task list's action line reads as it does today.
    - Also: `ActionType::Drink`, `FactoryAction::Drink` with its factory row in `ActionEntries`,
      `ActionEntries::drink`, and `NeedsComponent::thirst` go with the factory. The examples that named
      thirst as a need the old loop meets move to energy (scenario 19 steps 38 and 39, the load tests), the
      factory-shape cases and `config-loading.md`'s example to `human/urinate`. Scenario 21 step 20 and
      scenario 22 step 13 name `common/drink` too.
    - Also, for parity with the hand-written path: tied need options rank in NeedType order, a chain's need
      among them, so Thirst wins a tie with Hygiene and ties with the remaining hand-written needs as on
      main whatever the chains' places in the library (`ThirstWinsAShoreTieWithTheWashingChainFirstInTheLibrary`).
    - Must pass: `ThreeThirstyColonistsAllDrinkAtOneShorePoint`, `StartsDrinkActionOnArrival`,
      `DrinkFillsBladder`, `HungerClaimsTheBushItWalksToAndThirstClaimsNothing`.
    - Depends on: 19.
21. Relieving.
    - Built: `human/relieving` with the relief query (latrines, the grid, the fallback, `is_place`, the
      proximity sums; 29 replaced the grid with drawn points and the sums with the nearest one's nearness),
      its rows using `seeking(need)` (which exists, with the arrival re-check that settles bladder, bowels,
      or both where the walk ends), and the three actions through the spawn primitive.
    - Deleted: the Bladder and Digestion cases, `Action::Toilet` and its three entries' factory rows in
      `ActionEntries` (`FactoryAction::Urinate`, `Defecate`, `RelieveBoth`), `findToiletLocation`.
    - Must pass: the `ToiletActionCreation_*` tests ported to the entries, `StartsToiletActionOnArrival`,
      `ToiletFullyRelievesBladder`, `PoopingSpawnsBioPile`, `PeeingDoesNotSpawnBioPile`,
      `BladderNeedUsesGroundFallback`, `UnreachableBedAndToiletFallBackToGround`, the relief-spot
      test, the relieving scenario. Relief decides on arrival as the hand-written code does. The one
      deliberate difference, the spec's Relief decided on arrival: a need not below seek on arrival is not
      relieved. A test that restores the need he came for before he arrives changes its expectation, and
      is listed in the PR; the other on-arrival tests keep theirs.
    - For the arrival re-check to carry relief: the three chains' first `go` asks one shared query (the
      place he walked to is kept for another chain only when its `go` asks the query that drew it), the
      first target is of the same kind across the three, and `relieve_both` has a row under Bladder and
      one under Digestion, each with `when="seeking(<the other>)"`. On arrival: set out for one and the
      other crossed seek, both in one stop; set out for both and one was restored, the one still needed
      only; set out for one and it was restored, nothing, and if the other crossed seek on that same walk,
      the trip ends and the next decision sets out for it.
    - The log names the entry id (`Started human/urinate action (2.0s duration)`), so scenario 23 steps 4,
      6, 12, and 17 change; this ticket edits `docs/testing/scenarios/23-colonists-relieve-themselves.md`
      to match.
    - `human/urinate`, `human/defecate`, and `human/relieve_both` each get `label="Toilet"`, so the task
      list's action line reads as it does today.
    - Also: `NeedsComponent::bladder` and `digestion`, `SourceReachMemo::lastToiletSpot`, and
      `findKnownWithCapability` go with the finder; no factory spawns, so the factory shapes' spawn rules go too. The
      factory-shape cases and `config-loading.md`'s example move to `human/eat` and `human/sleep`, and the tests that
      used a Toilet as their hand-written action to Eat. A need chain's option whose first target is a place reads
      `(using ground)` where he stands, as the hand-written relief did.
    - Accepted by the owner: on `main` a route verdict on the finder's best spot relieved him where he stood; the query
      passes that spot over and takes the next one (`SpotWhoseRouteFailedIsPassedOverForTheNextSpot`).
    - A chain several needs name wins only a tie of score with its siblings at a decision, and ranks first by rule where
      a walk ends, so `relieve_both` neither jumps a nearer meal or a sleep on its rung nor replaces a running relief
      mid-walk; it is shown by need order (Bladder before Digestion), as `main`'s tied options were.
    - Depends on: 2, 15a, 20.
22. Sleep (pays at its end).
    - Built: `human/sleeping` with the bed-before-ground prefer row, `sleep_quality`, the `asleep`
      property, `ClaimIndex` reading it.
    - Deleted: the Energy cases, `Action::Sleep` and the sleep factory row in `ActionEntries`,
      `ClaimIndex`'s Energy check.
    - Must pass: `StartsSleepActionOnArrival`, `SleepRestorationAffectedByQuality`,
      `WokenSleeperCarriesOutTheNewTask`, `EnergyNeedUsesGroundFallback`,
      `AWokenSleeperWhoseGoodsWereFetchedByAnotherDropsHisRecord`, the sleep scenario.
    - The claim index keeps reading only the Task: ActionSystem sets a Task flag while an `asleep` action
      runs and clears it with the action, and `ClaimIndex::addSuspended` reads that flag in place of the
      Energy check.
    - The log names the entry id, so scenario 22 steps 5, 7, and 13 change; this ticket edits
      `docs/testing/scenarios/22-colonists-sleep.md` to match.
    - `human/sleep` gets `label="Sleep"`, so the task list's action line reads as it does today.
    - Also: `ActionType::Sleep`, `FactoryAction::Sleep` with its factory row, `ActionEntries::sleep`, the factory shapes'
      sleep-quality restore form and asleep rule, `NeedsComponent::energy`, and `needToCapability` go with the factory;
      `ActionValues::asleep` carries the entry's property to the chain runner. The examples that named energy as a need
      the old loop meets move to hunger (`MovementTargetDeactivatedForArrivedTask`, `ChainsTest.R04` and `R08`, the
      two-owners and missing-need load tests), and the factory-shape cases to `human/eat`.
    - The flag is `Task::boundForSleep`, set when a chain whose first reached `do` is an `asleep` action starts, so the
      record holds nothing from the decision on, the walk to a bed included, as the hand-written Energy task did.
    - Accepted by the owner: asleep on the ground, a colonist who learns of a bed stays asleep (main woke him to walk
      to it).
    - On arrival at a bed with Energy no longer below seek he does not sleep (the arrival re-check), where the
      hand-written code always slept; a ground sleep has no walk and no re-check.
    - Depends on: 21.
23. Food services extracted (refactor, WOR-1081, PR 569).
    - Built: the meal amount, the free-before-held line, the nearest-of request among survivors, and
      `makeRoomToEat` as services the old hunger code calls.
    - Deleted: the inline copies of those services in the hunger code.
    - Must pass: suite unchanged, `BM_NeedDecision` within noise.
    - Depends on: 18. Parallel with 19 to 22 while it stays out of their switch cases.
24. Eat and gather food (WOR-1082, PR 588 and PR 592).
    - Built: the `take` group, `human/eating` (`eat_from_pack`, `fetch_food`, `food_to_eat`,
      `gather_food` as an idle row), the condition term `carried_food`, the meal resized at each
      decision. The consumed unit and its nutrition come from the `<consume>` row and the effect
      context, as the primitive sets them. The meal travels in `ChainStart` (the target's source-quantity
      claim), is resized at each decision that keeps the task, and its source claim follows. `human/eat`
      gets `label="Eat"`, so the task list's action line reads as it does today.
    - Deleted, in two changes. The first: the needs loop, `needToCapability`, `firstAction` for needs,
      `startNeedAction`, `kActionableNeeds` and the load's refusal of a human lacking one of them, `Action::Eat`
      and the eat factory row, the gather option and its sentinel in `classifyTier`, the both-owners load check
      in `resolveChainEntries` and the hand-written half of `AIDecisionSystem::actsOn` (with `kActionableNeeds`
      gone, `actsOn` is the `<satisfiedBy>` rows alone). The Seams line "the loader fails if a need is in both"
      goes with them. The second: `Task::need*`, `TaskType::FulfillNeed` with every case on it and its
      `current_task` name, the stored-food fields of `EvaluatedOption`, `NeedsComponent::hunger`, and the claim
      index's need-task bit. `NeedType` stays, as the tie order of need options (`EvaluatedOption::needType`):
      ordering by the creature's list instead would change how two needs a mod adds tie, so ticket 44 owns that
      rule, with the owner's sign-off, and the deletion.
    - Must pass: every hunger test in `ChainClaims.test.cpp`, `FoodSkipsEveryUnreachableNearerSource`,
      `AGonePileIsForgottenAndOtherFoodFound`, `EatWhoseFoodVanishedFinishesNothing`,
      `EatStartsOnArrivalAndFinishesOnceFed`, `HungerHarvestsTheSourceTheDecisionNamed`,
      `AMealGrowsWhenHungerTurnsCriticalOnTheWay`, the food-storage-container and food-wait tests,
      `FindsANeedSourceInALargeMemory`, `GatheringFoodNeedsRoomForTheYield`,
      `AColonistGatheringKeepsItsBushWithAStoredStorageContainerNearer`, `TurningHungryOnTheWayToGatherEatsTheNearerFood`,
      `GatherFoodRanksAboveWanderInIdleTier`; scenario 12; the need bench.
    - Settles: a gatherer whose idle row's `when="carried_food < 1"` turns false on the way is a running chain
      no option names (queries-and-chains.md, Decision rules); the decision lets it finish or yield to an idle
      option, and a test says which. Settled: it yields to an idle option (a wander), as main's gather task did
      (`ChainClaimsTest.AGathererWhoseRowNoLongerAppliesYieldsToAWander`).
    - Also: `eat_from_pack` is offered only while the pack holds food, by the engine's rule that an action which
      consumes is offered only while a unit is held (no `when` on its row, so the two rows are no exact negation);
      `carried_food` counts the pack's edible units, what `<consume>` takes from, as main's gather offer read the
      pack. An idle row may give its option's text for each status (`label`, `noRoom`, `reserved`, `regrowing`,
      `noSource`) and the colonist card's text while its chain runs (`card`), so the gather-food row reads as
      main's and the card reads "Gathering food"; a need option says where its food comes from
      (`EvaluatedOption::fromWhere`, by the acting step's effect and target). An idle row whose first query draws
      nothing from the generator is resolved at once, so its row shows its status. `Task::needSourceHeadingFor`
      returns the step target, kind and item with it, so a refused storage container is not kept. The two arrival
      re-check gaps do not arise in the eating chains: `fetch_food`'s take is its last step, and the eat is a
      separate chain the next decision offers.
    - Depends on: 15a, 22, 23.
25. Urgent-need rung (behavior change).
    - Built: the `urgent_need` rung and the decision at once on urgent.
    - Deleted: none.
    - Must pass: new tests; the changed expectations of `TierDominanceWorkOrderBeatsNearerNeed` and its
      family and of the decide-at-once tests, listed in the PR.
    - Depends on: 24.
26. Sleep paying as it goes (behavior change).
    - Built: landed in WOR-1297 (8-hour sleep) as `pays="along"` on `human/sleep` with the default curve
      1, an even payout, on the engine ticket 13 built for paying along; the owner dropped the curve
      ("Sleep should not pay when it finishes, that's not how humans work"). The sleep factors in
      `sleep_quality`.
    - Deleted: none.
    - Must pass: a new test; `WokenSleeperCarriesOutTheNewTask`'s changed need values.
    - Depends on: 22.
27. Eating to full, at a place to eat (behavior change).
    - Built: open-ended `human/eat` to 95 on the round engine ticket 13 built (a unit each 120 game seconds),
      `eat_a_meal`, `place_to_eat`, and the kinds `dining_table` and `chair` (WOR-1085). The `meal` amount is
      sized to the bound of the need chain's eating, a load error with none (`assets::mealFill`), so one fetch
      fills to 95. Settled: a meal of several units is one finished event, about its best unit, so one Ate a good
      meal thought when any unit was at or above the bar (the owner); `count` beside a `from="nutrition"`
      restore stays 1 and the resolver goes on refusing more, a bigger meal being more rounds (the builder).
    - Deleted: `eat_from_pack` and `fetch_food` as Hunger's rows; the engine's consumes-before-walking
      offer gate (`NeedChain::consumesFirst`), which only `eat_from_pack` used. Set-aside goods of a low-mood
      episode are kept out of the `have` instead.
    - Must pass: new tests; `EatStartsOnArrivalAndFinishesOnceFed`'s changed expectations; scenario 12
      updated.
    - Depends on: 24.
28. Food preference (behavior change, WOR-1086).
    - Built: the food query's preference weights and `against_diet`, weighed and never excluded on, so
      a starving vegetarian who knows only meat eats it. Only `quality` is answered; the other food facts
      read 0 until their systems exist, so on quality alone Good stew is worth 10 m more walk than Normal
      berries. A weighed fact nothing answers adds nothing to a search's bound. A need's nearest-of
      route request races only the sources as good as the pick apart from distance.
    - Deleted: none.
    - Must pass: `BetterFoodIsWorthAboutTenMetresMoreWalk` (the stew example on quality, the facts
      `liking` and `maker_opinion` having no system to set them); `TheNearestReachableFoodWinsWhateverItsKind`,
      whose foods are all berries, unchanged; `TheRouteRacesOnlySourcesAsGoodAsThePick` (the race on a nav mesh).
    - Depends on: 24.
29. Relief spots sampled (behavior change).
    - Built: landed in WOR-1087 as `place="around"` sampling (16 points within 20 m) and nearest-proximity
      `waste_nearby` and `food_nearby` (0 to 1) in `human/place_to_relieve`, the weights kept at 10 and -20.
    - Deleted: `place="grid"`, which nothing else used.
    - Must pass: the relief-spot test's changed expectations.
    - Depends on: 21.

### Phase 4

30. Wander and the idle put-down (WOR-1088, PR 594).
    - Built: `common/wandering` (the ring, the disc fit, every-frame decisions while walking, the hold
      with no option, no wander without a mesh, idle rows ranked in order); `putDownUnwantedArmful` as
      the idle hands rule. `BM_IdleDecision` runs headless on the no-nav-system exception (a wander offered
      with no nav system at all); if the wandering chain drops that exception, this ticket first moves the bench onto
      a meshed world on the old code and re-records its baseline, then compares.
    - Deleted: the wander option, `generateWanderTarget`, `TaskType::Wander`.
    - Must pass: `StoppedWanderRepicksFreshTarget`, `WanderingColonistDoesNotRepickAFailedRoute`,
      `WanderSequenceFollowsSeed`, `WanderPointsFitHisDisc`, `WanderTargetWithinRadius`,
      `WanderYieldsImmediatelyToActionableNeed`, `IdleHoldTakesLiveWanderOnceMeshLands`,
      `AnArmfulNobodyWantsIsPutDown`, `AnArmfulNobodyWantsIsPutDownToGatherFood`; scenario 13;
      `BM_IdleDecision`.
    - Depends on: 24.
    - Settled: the wander keeps the no-nav-system exception (a row walking to a drawn place is withheld only where a nav
      system has no mesh), so `BM_IdleDecision` stays headless and only its wandering check reads the chain. The query
      draws up to six points (`count="6"`, main's one try and five more) and, a weighted pick of alike candidates,
      takes the first that fits: the same generator, the same draw order and count per try, and points equal to main's
      to float rounding (`QueriesTest.AWeightedDrawOfAlikePointsTakesTheFirstThatFitsAndDrawsNoMore`). Draws happen only
      when the selection reaches the wander, so with several colonists the generator's shared sequence differs from
      main's. The draw's disc fit is main's (joined to him, `discFitsAt`). A wander whose route failed or waits on ground
      still to be meshed takes a fresh point, as main's did; a walking wander's kept point is not reach-tested again, so
      its every-frame decision asks nav nothing. The row's `label` ("All needs satisfied") and `card` ("Wandering") give
      main's text. The hold with no option is no task (main parked a Wander task with movement off), its reason
      "Waiting for the area to settle" as main's; the card reads "Waiting" (main "Wandering"), and a colonist with no
      task and no reason "Idle". On the walk the details dialog reads the decision's text, "All needs satisfied", as
      every chain serving no need does since ticket 24, where main read "Going to target".
31. Orders (WOR-1089, PR 582).
    - Built: `<order>` entries and a dev verb that issues one. There is no "move here" order; moving
      a colonist is direct control, which stays as it is. Shipped: `relieve_here` in
      `assets/config/orders/orders.xml`. `player_order` is a rung the decision ranks on.
    - Deleted: none.
    - Must pass: new tests for an order's chain and rung.
    - Depends on: 15, 21 (`relieve_here` performs `human/urinate`).
32. Colony membership (WOR-1090).
    - Built: membership as engine state, granted when the colony spawns a human and removed by
      `<leave_colony/>`: this ticket lifts its load refusal in `ChainEntries.cpp` and runs it; the condition kind `colonist` as a human who is a member; colony work, the
      colonist UI, and sight counted for members. A human who is not a member keeps its mood,
      thoughts, and traits; only what the player sees follows membership.
    - Also: the dev `leave-colony` verb, which runs the step's path; `what=colonists` lists every human with
      `member`. The step ends membership and nothing more: the walk to the edge and the unload are WOR-1057's.
    - Deleted: `kinds.xml`'s mover mapping for `colonist`.
    - Must pass: suite, scenario 18, `AIDecisionSystemTest.AHumanWhoIsNotAMemberIsOfferedNoColonyWork`,
      `ChainWorkTest.AHumanWhoIsNotAMemberIsOfferedNoWorkEntry`.
    - Depends on: 7, 15.

### Phase 5

33. Place packaged (WOR-1091, PR 597).
    - Built: the work entry, `install`, the set-down hands rule, `have` met by a packaged thing at its
      target.
    - Deleted: `evaluatePlacePackagedOptions`, `startPlacePackagedAction`, `setDownUnplacedFurniture`,
      PlacePackaged's `chainStep`, the `place*` fields.
    - Must pass: `PlacingAPackagedItemUsesItUntilPickedUp`,
      `FurnitureWhosePlacementIsCancelledIsSetDownPackaged`, `FurnitureSetDownOnASiteGoesToGroundOffIt`,
      `ReselectingAPlacementWhileCarryingGoesStraightToTheSpot`,
      `CarryingOnePackagedItemDoesNotMakeAnotherOneDelivering`, `PlacePackagedWithoutPickupKeepsHeldTool`,
      `PickupPackagedOfAStorageContainerAlreadyCarriedTakesNothing`, the `PlacePackaged*` and `PickupPackaged*` tests;
      scenarios 02 step 10 and 03.
    - Depends on: 30.
    - Settled: `assets/config/work/placing.xml` ships `place_packaged` (the work entry and its chain) and `lift_packaged`,
      in the `hauling` category. A work entry may give its option's text (`label`, `carrying`) and its card's (`card`),
      as an idle row may, so the option reads "Placing Storage Box" and "Delivering Storage Box" and the card "Placing",
      as before. `BuildGoalSystem` runs every frame, so a placement is offered at the decision that first sees its spot,
      as the hand-written option read the packaged things directly; the option takes the spot and turn from the thing at
      each decision, offers nothing for a thing another colonist carries, does not age (`ages="false"`), and shows Reserved
      while another holds the thing's use, which the lift and the install both name, so a thing already at its spot is
      installed by one colonist (`ChainClaimsTest.CarryingOnePackagedItemDoesNotMakeAnotherOneDelivering`,
      `ACrateAtItsSpotIsInstalledByOneColonist`). The install puts the thing down at the spot and turn its option took
      (`PlacePackagedInstallsAtTargetAndUnpackages`). Work on a packaged thing whose spot the player took away is not held
      against lower rungs, so a cancelled one is set down at the next
      decision (`FurnitureWhosePlacementIsCancelledIsSetDownPackaged`), where the haul's removed goal holds
      (`AWorkChainWhoseGoalIsNoLongerAvailableKeepsItsTaskAgainstLowerRungs`). The factories `PickupPackaged` and
      `PlacePackaged` went with their action types; the entries keep their values. Where colonists differ: a thing given
      another spot, before or after it is lifted, goes to the new spot, the action line reads "Pick up" and "Place", the details
      dialog reads the decision's text, and ties between placements go by goal; the spec's addendum lists them.
34. Deconstruct (WOR-1092, PR 598).
    - Built: `<work>` going down, with the guards.
    - Deleted: `evaluateDeconstructOptions`, Deconstruct in `startBuildAction`.
    - Must pass: the deconstruct tests in `BuildAction.test.cpp`, scenario 03 step 10.
    - Depends on: 33.
    - Settled: `assets/config/work/deconstructing.xml` ships `deconstruct` (the work entry and its chain: go to the
      destination, `deconstruct`, no claim), in the `construction` category on `committed_work`, `ages="false"`, its
      option reading "Deconstructing structure" and its card "Deconstructing", as before. Three engine pieces the
      hand-written option had and the work path lacked: a work option scores with the colonist's level in the skill of the
      first action its chain performs (Construction here); a structure a chain walks to is worked from the nearest walkable
      point to its place (`nearestPathablePoint`), its distance its own place's, and is no source with none; and a `<work>`
      is offered only where its guards let it start (`ActionSystem::workMayStart`), one its guards refuse at its start
      ending the chain with no refusal (`DoStart::Ended`), so a colonist reaching a structure another finished decides
      again at once, as the hand-written start cleared his task. These key on the acting action and on the target (a
      structure), not on the goal type. The colonist card's meter reads the action's own `<work>` target and direction
      (was the task's blueprint and type). Where colonists differ: the details dialog reads the decision's text, and a
      teardown tied with a hand-written option on every term ranks after it; the spec's addendum lists them. Nothing
      guards a teardown beyond main's guards: the cascade gate (openings off a wall, walls off a foundation, an extension
      first) on the goal, work left to undo, and the blueprint still there; nobody standing on it or anything stored on it
      stops it, there or before. A demolish order is never taken back in the game. `Task::buildBlueprintEntityId` stayed,
      Build's, until ticket 35 deleted it.
35. Build (WOR-1093, PR 599).
    - Built: the builder-spot query, slot claims, stand points, the demolish stop.
    - Deleted: `evaluateBuildOptions`, `startBuildAction`, `builderSlot`, `buildBlueprintEntityId`.
    - Must pass: `EachBuilderOfAFoundationHoldsItsOwnSpot`, `ABuilderDecidingAgainKeepsItsSpot`,
      `ANeedReplacingABuildFreesItsSpotForAnother`, `AWallsBuildTakesNoSpotAndNoClaim`,
      `AStoredSpotTheGoalNoLongerHasIsAFreshPick`, `ABuilderIsNotOfferedASiteOrderedDemolished`,
      `AnIdleColonistIsOfferedOnlyTheSiteNotOrderedDemolished`, every test in `BuildAction.test.cpp`,
      `ASwitchToBuildFreesTheHands`; scenarios 03, 04, 15; the bench.
    - Depends on: 34.
    - Settled: `assets/config/work/building.xml` ships `build` (the work entry and its chain `build`: go to the source,
      `build` on the destination with `claims="slot"`) and the `builder_spot` query (`<from goal="spots"/>`, nearest
      first), in the `construction` category on `committed_work`, `ages="false"`, its option reading "Building structure"
      and its card "Building", as before. The builder-spot query is the query engine's `<from goal="spots"/>` source: a
      foundation's spots, each a numbered slot, passed over when another holds it, then when the mesh gives no stand
      point that serves it (`construction::standServesBuilderSpot`, the test a running build is held to by
      `ActionSystem::builderSpotLeft`), then on a route verdict or not joined at that stand point; a wall's
      allowed sides at their stand points; else the structure's nearest walkable point (`queries::BuilderStands` keeps
      the stand points per goal, place, and radius for an update, as `SharedWork` did). The spot he holds is asked first
      (`QueryRequest::keepSpot`), and the spots read Reserved only while others hold every one, naming the first
      spot's holder. The slot claim is the chain runner's (`takeStepClaims`, numbered by the source), read by the source
      query because any step's `slot` is the source's (`claimsOn`). Three engine pieces the hand-written option had and
      the work path lacked: a `<work>` on a structure is at the structure's own distance (`ChainOffer::workedAt`); a
      destination no step walks to is not reach-tested (`WorkChains::walksToDestination`); and a work chain whose
      `<work>` its guards refuse is not held against lower rungs (`AIDecisionSystem::workRefused`), so a builder walking
      to a site ordered demolished lets it go at his next decision, the demolish stop with the offer gate and
      `DoStart::Ended` from ticket 34; so does one whose spot a cut took or moved off where he would stand
      (`ActionSystem::builderSpotLeft`), and a spot moved half a metre or more is another walk. The wall closing check finds a wall's builders by `ActionSystem::raisedBy` (a work
      chain whose `<work>` counts up, on its acting target). Where colonists differ: the details dialog reads the
      decision's text, a build tied with a hand-written option on every term ranks after it, the in-progress margin
      goes to his own spot's option alone, and the log and dev tools name the action `build`; the spec's addendum lists
      them.
36. Work services extracted (refactor, WOR-1094, PR 596).
    - Built: the `for_goal` and `carried` amounts, the gathering rank, and the destination reach test,
      as services the old builders call.
    - Deleted: the inline copies of those services in the builders.
    - Must pass: suite unchanged, the bench.
    - Depends on: 30. Parallel with 33 to 35, in different regions of one file.
    - Settled: the builders' differences are kept as the services' inputs. A storage container's pile haul and pull
      bound the need by its room (`destination`) without netting his cargo out of the room; a stocking cut nets it
      out of the room (`netOfOwnCargo`) and gates on it instead of bounding the cut. A craft fetch and a build site's
      pile have no destination bound. A carry-in bounds by a storage container's room alone. Since ticket 39's first
      stage the work entries size (`offerWork`, `sizeWorkOption`) and reach-test (`destinationReachable`) through the
      same services; what still differs is ticket 39's Remaining differences.
37. Work categories (WOR-1095, PR 573).
    - Built: `<category>` entries.
    - Deleted: `legacy/work-types.xml`, `WorkTypeRegistry`, `<WorkCategoryOrder>`.
    - Must pass: assets-tests.
    - Depends on: 9.
38. Site clear (WOR-1096, PR 601).
    - Built: `clear_site`.
    - Deleted: the clear branch in the harvest builder.
    - Must pass: `ABuildSiteClearIsNeverTheNextLegOfAGathering`, the `ClearHarvestTest` and
      `FootprintClearingTest` tests, scenario 03.
    - Depends on: 35, 36.
    - Settled: `assets/config/work/clearing.xml` ships `clear_site` (the work entry and its chain: go to the source, `clear`
      with `claims="use"`) and the `blocker` query, in the `construction` category on `committed_work`, rising with its
      goal's age, its option reading "Clearing {} from build site" with `{}` the blocker it picked and its card
      "Harvesting", as before; the `clear` action (`assets/config/actions/carrying.xml`, `<take clears="true">`) reads
      "Harvest" on the action line and takes its time from the blocker's durability at Harvesting, as the factory did.
      Engine pieces the hand-written clear had and the work path lacked: `<from goal="blockers"/>`, what stands on the
      footprint (`FootprintBounds::blockedBy`: inside it, or one the last scan found reaching over its edge), read from the
      memory cells under the footprint's box and each reacher's, a regrowing one not passed over; the fact
      `destination_distance`, so the blockers rank by the whole trip to the blocker and on to the goal's interior point, and
      a work option whose source query weighs it and whose chain walks first to that source is as far as that trip
      (`cutTrip`); a work entry's `skill`, so the clear scores with Farming, as the harvest builder did, while its cut is
      timed at Harvesting;
      the tool the cut needs as the query request's definition gate; no option and no row for a work entry whose take cuts
      its source when its query knows of none he could cut; a Reserved row of its own for a remembered thing another holds
      ahead of the pick; `{}` naming the picked source; `AIDecisionSystem::blockerGone`, so a clearer walking to a tree
      the outline was cut back from, or whose site is cancelled or ordered demolished, lets it go at his next decision, as
      he did (a walk to a tree he learns is gone ends at once, the runner's rule for a forgotten thing); `AIDecisionSystem::cutsYield`, so the two-hand guard holds a delivery of Wood against
      a clear of trees as against a cut for Wood; and a take toward a goal that wants no item never finds its yield already
      held, so a clearer with full arms still cuts. A clear is never a
      gathering's next leg because `nextGatheringLeg` and `adoptsSuspended` read no chain option, which ticket 39 changes
      with the entries' `gathers`. Where colonists differ: the details dialog reads the decision's text, a clear tied with a
      hand-written option on every term ranks after it, the log and dev tools name the action `clear`, the blocker he walks
      to is kept while it survives (main gave it the in-progress margin), and a start refused at the tree (the tree gone,
      the axe lost) decides again at the interval; the spec's addendum lists them. The yield's drop just outside the
      footprint stays in the take's start (`ActionSystem::buildTake`), keyed on the `clears` row and the clear goal's
      footprint.
39. The gathering: cut, pile haul, and carry-in. Shipped (2026-12-04, PR 608, with ticket 40).
    - Built: the entries with `gathers`, the cargo handoff between tasks (a start form carrying the handed
      claims and the instance identity), the decision at once after a landed cut or a gathering pickup
      (`requestDecision`); the work gates (the tool to cut, room to carry the yield, a storage container's
      room) as the query request's definition gate.
    - Deleted: `evaluateHarvestOptions`, the pile part of `evaluateHaulOptions`,
      `evaluateCarryInOptions`, `carryHarvestIn`, `startHarvestAction`, the pile part
      of `startHaulAction`, the harvest fields.
    - Must pass: every gathering, haul, carry-in, provisions, suspended-record, and failed-route test
      in `ChainClaims.test.cpp`, the haul and harvest tests in `ActionSystem.test.cpp`,
      `HaulWhoseDepositIsNotConnectedIsNotPicked`, `OverweightColonistOffersNoHarvest`,
      `InterruptedTwoHandArmfulDropsOnceWithWholeQuantity`, `WorkGatesComeBeforeTheSources`,
      `HaulGoalsOfferEachPileOnce`, `HarvestGoalSeesEveryDefThatYieldsItsItem`; scenario 02; the bench.
    - Depends on: 38.
    - Staged: (1) the work entries onto the work services, no shipped entry moved; (2) the gathering's engine pieces
      (`gathers`, the chain cargo handoff and `requestDecision`, the work gates, the gathering rank), proven on test
      entries; (2b) in three parts, proven on test entries too: A, the pull's engine pieces, one definition of a leg, and
      the remaining differences a player could see; B, the decision's candidate memo with its bench cases; C, the option
      text and its variants by root kind with the NoRoom rows, and the sized Reserved row of a pile; (3) `cut_for_goal`,
      `haul_pile`, and `carry_in` shipped together, the hand-written cut, pile haul, and carry-in deleted. Stage 3 lands with ticket 40, in one change: a hand-written pull's deposit leg is
      kept only because the hand-written carry-in's option matches it. The withdraw ends in `headToDeposit`, the same
      Haul task heading for the destination, and its next decision keeps it only when the option selected is a Haul at
      that destination (`isSameTask`; the in-progress margin by item and destination), which the carry-in is, the pull's
      own option pointing at its source. With the carry-in a chain, no Haul option names the destination, so his first
      decision on the way switches the pull to the chain `carry_in` and the pull's cargo passes from the hand-written task
      to a chain. A need on the way does the same through the suspended record (`handleChainInterruption`,
      `suspendableWork`, then `adoptsSuspended` at the carry-in). Both are a cargo handoff across the two runners, which
      Seams forbids.
    - Settled (stage 1, WOR-1097): a work entry's need is the root's available need net of his goods toward it
      (`netOfOwnCargo` over `carriedToward`), and work that fetches or cuts is not offered once his goods cover it, the
      way the work services size the builders' options, and `offerWork`'s carried branch and the runner's carried count
      are `carriedToward`. A pickup toward a storage root is bounded by the storage container's room net of others'
      inbound (the pile haul's `destination` bound), and the take asks for and claims the planned amount rather than the
      share its query gave; nothing is fetched or cut for a storage container with no room, before any source is asked.
      A carry-in's `carried` is `carriedAmount`, capped at that room toward a storage root. The destination is
      reach-tested unless it is at the very point of the first target (`destinationReachable`). The room is
      `StorageContainerRoomCache::roomNetOfInbound`, moved out of the builders' `RootSupply`. No shipped entry asks the
      amounts (each offers for an item-less goal); the one destination case that differs, a packaged thing within half a
      metre of its spot, is not reached, since such a thing already counts as had.
    - Settled (stage 2, WOR-1097): the engine pieces, keyed on `gathers` and the chain's shape, proven on the test
      library's gathering entries (`Chains.test.cpp`, `ChainGatheringTest`); no shipped entry has `gathers`, names an
      inbound claim, or works for a storage root, so nothing shipped moved.
      - The leg (`GatheringLeg`) is the entry's shape: `source="carried"` the carry-in, a take of its source that works
        on harvestables a cut, any other take of its source a pile pickup. `rankGatheringLegs` ranks them by
        `gatheringRank` after every work option is made, so a chain pile (connected to him, `ChainOffer::pileConnected`)
        and a hand-written one both demote a fresh chain cut (`m_offeredPiles`). `deliveringTo` and
        `deliveryDestination` read a chain task; `Task::deliveryChosen` is set on a work chain kept on its delivery
        (`onWorkDelivery`: a carry-in, or past its take; a gathering chain's only, until stage 2b part A) or selected as
        a gathering's carry-in.
      - The handoff: `nextGatheringLeg` hands a gathering chain's cargo (`handOverCargo`) to a gathering chain's cut, its
        carry-in, or its pile while he gathers; `ChainStart::handed` carries the instance id and claim sequence, and the
        option's `ChainGoal::cargo` (`gatheringCargo`, set when the option is made so a `have` counts only goods beyond
        it) sizes the claims: a cut claims the cargo inbound and the cargo with its expected yield in flight, a pickup
        the cargo with what it lifts. A gathering cut or carry-in takes on a chain's suspended record of the same goods
        (`adoptsSuspended(record, goal, destination)`). The runner asks for a decision (`requestDecision`) when a
        gathering's take lifts its goods by a cut, or onto cargo it already carried.
      - No cargo crosses the runners: a hand-written task hands only to a hand-written option, a gathering chain only to
        a gathering chain's option (`nextGatheringLeg`), and a suspended record says which runner carried it
        (`SuspendedWork::chainCargo`), each runner adopting only its own.
      - The gates, all before the source query or as its definition gate: a gathering's take with no carry room is a
        NoRoom row with no source; a gathering cut toward a storage root nets his goods out of its room and is not
        offered at 0; each source definition is gated when the smaller of the planned amount and its most per cut does
        not fit his carry while he gathers, or the smaller of what the storage container's rules still ask and its most
        per cut does not fit the container's room (`ChainOffer::cutRoom`), and a cut
        whose every known source is so gated is a NoRoom row (`roomGated`); a pile while he gathers is no option when his
        carry cannot take all it gives him toward the root.
      - Work whose chain names an inbound claim (`WorkChains::bringsGoods`) is offered for a goal waiting on its
        materials (Blocked) as for an available one, so a carry-in reaches a Blocked craft or build root and a
        `goal="build"` entry fetches a build site's due materials, as the hand-written builders do; work that brings
        nothing waits for the goal to be available.
      - A work option toward a storage root (`ChainOffer::stocks`) takes the storage-priority bias by its destination
        and item; the two-hand guard's `rootStillWants` and the idle hands rule read chain carry-ins (`carriesIn`).
      - A storage root's category: an entry for a storage goal is offered per item the goal accepts
        (`acceptedDefNameIds`) and never for its category's other carryables, which the hand-written builder takes
        from the colonist's memory; a storage container with several category rules took its last rule's category
        alone, the builder's and the entries' alike; WOR-1282 gave a storage goal every category its rules take
        (queries-and-chains.md, A work entry).
      - The claims, as the hand-written legs size them, for a gathering's chain: a fresh cut handed nothing claims the
        goods he holds toward the root (his own food and tools aside) as its cargo, capped at what the root wants
        (`recordChainClaims`' Harvest rule); a landed cut commits the smaller of what it carries (handed and taken, no
        more than he holds), what it accepted in flight at its start, and what the root still needs with nothing of his
        counted, and ends at 0 (`carryHarvestIn`); a pickup commits what it holds of the goods, no more than its claims
        named, with no need read again (`claimsToDeliveryLeg`); a take that lifts nothing onto cargo asks for a decision
        too. A leg handed or adopting cargo that does not run ends under that cargo's instance, so its end retires the
        cargo's claims from the index (`ActionSystem::endChain`, `ClaimIndex::append`), and the goods stay noted as
        abandoned, so he keeps them and the next carry-in delivers them. The expected yield of a gathering's cut is capped at his carry room, and its storage gate asks what the
        storage container's named minimum still asks (`stockingMinimumLeft`, which the builder's `stockingAsk` calls
        too), not the planned amount.
      - Legs that are none: the loader refuses `gathers` on an entry whose take clears its source (a site clear brings
        nothing toward a need), and a take whose source query reads storage containers (`<from container>`, a pull) is
        no leg whatever its entry says. As an option a pull takes no gathering rank, is handed no cargo, and holds no cut
        back. Its cargo, once withdrawn, is a delivery's like any work chain's past its take (stage 2b part A): kept by a
        decision it is chosen, and until then a gathering's leg toward the same root takes it on.
    - Settled (stage 2b part A, WOR-1097): the pull's engine pieces, one definition of a leg, and the differences a
      player could see, proven on the test library's entries (`Chains.test.cpp`: `ChainPullTest`, `ChainEitherSourceTest`,
      `ChainHandOverTest`, and `ChainGatheringTest`); no shipped entry reads storage containers, brings goods, or has
      `gathers`, so nothing shipped moved.
      - One leg: the runner's gathering rules (`ActionSystem::gathers`) ask the decision's leg
        (`AIDecisionSystem::runsGathering`, keyed on `WorkChains::gatheringLeg`), not `gathers`; a source query that
        reads storage containers beside piles makes no leg, and a pile it picks is an ordinary take where it lands.
      - The hand-over that does not run: the handed instance is retired by the leg's own end (`ActionSystem::endChain`
        files the emptied task under it, `ClaimIndex::append`), shown through a real decision
        (`AHandedLegADecisionStartsThatFinishesAtOnceLeavesNoClaimOfItsInstance`); the retire line in `startChainOption`
        could not be reached and went.
      - A take that lifts nothing onto cargo asks for a decision, as the hand-written haul does after a pickup with
        `carriedBefore` (`ActionSystem::completeAction`); it cannot repeat every decision, since the source it lifted
        nothing from is gated (no carry room: no pile option), exhausted (no stock: passed over), or forgotten (gone:
        the pickup forgets it, `HarvestActions`), and a take that finds its goods already held lifts them
        (`DoStart::AlreadyHeld` is never a lift of nothing) (`APickupThatLiftsNothingIsNotRepeatedAndItsCargoIsCarriedIn`).
      - The handed start that fails before its task is touched (a creature lacking what a chain runs on, an unwired
        runner) retires the handed cargo too (`ActionSystem::retireHanded`).
      - The pull: a work entry's queries, and a work chain's own queries in the runner, read each storage container
        above the minimum its own rules keep (`AIDecisionSystem::storageContainersAboveMinimum`, as
        `SharedWork::pullSources`' drainable), others' source claims counted against it (`WorkCandidates::pullLeft`);
        `below_destination` keeps the strict-lower gate; the plan is `forGoalAmount` of the destination's want, its
        room, the source's share, and the carry, as `emitPulls` sizes it; it claims SourceQuantity on the source storage
        container by entity and Inbound and InFlight toward the destination (`recordChainClaims`' Haul rule); its
        withdraw commits what it lifted, no more than its claims named, the need not read again (`claimsToDeliveryLeg`
        after the withdraw in `completeAction`), gathering or not; a source held ahead of the pick is a Reserved row
        naming its holder; the withdraw and deposit are one chain, two-hand goods riding in the hands and held against a
        fresh pull on his rung by the two-hand guard; the suspended record of a pull a need interrupts is taken on by
        the carry-in. Its sources rank by the whole trip when its query weighs `destination_distance` as the test
        entry's does (main's `fetchTrip`). A goal naming an item twice is offered it once, and work that fetches goods
        only for an item that can be carried (`emitPulls`' and the pile builders' repeated-id skip and Carryable gate).
      - A pull's cargo: once withdrawn it is a delivery (`AIDecisionSystem::onWorkDelivery`). A decision that keeps it
        chooses it (`deliveryChosen`, as main sets it on a haul at `chainStep == 1`), and until then a gathering's
        leg toward the same root takes its cargo on under its instance (`handsCargoOn`, as main's `nextGatheringLeg`
        hands a haul's cargo to a pile or cut with no gathering condition). A chain's chosen delivery ranks no
        hand-written carry-in (the carry-in builder reads `haulDestinationId` alone, its rule before stage 2).
      - A walking pull whose source has nothing above its minimum ends at once, whoever holds the source
        (`ActionSystem::goTargetTaken`); main's pull option vanishes at `pullLeft` 0 and its next decision switches
        him.
      - The pile walk: while he gathers, a pile too big for his carry is passed over for the next pile in rank order that
        fits (`WorkCandidates::admit`), and with none that fits there is no option (`ChainOffer::noPileFits`); a pile
        holds a fresh cut back when any pile the leg would take, in rank order, is connected to him, its start refused
        or not (`pushPileHauls`' walk to `offeredPiles`); a pickup with no room is settled before any source is asked, a
        NoRoom row when he knows a pile of the item (the item carryable and something of it remembered as carryable,
        `WorkSources::knownCarryable`), else a NoSource row (`addWorkOptions`; the build-site and craft fetches).
      - Goals: work that brings goods is offered for a root waiting on its materials, never a child goal waiting
        (`evaluateHarvestOptions` skips a Blocked goal, the craft fetch a goal not Available); nothing is offered for a
        goal whose root's status is NowhereToStand (`addWorkOptions` reads the root's status; the builders ask
        `GoalTaskRegistry::nowhereToStand`, which reads the goal's and its root's, and a goal system that makes a root
        NowhereToStand makes its children so).
      - The twins proven in stage 2b, chain test against the hand-written test it covers, and what each covered less:
        - `ChainPullTest.APullWithdrawsFromALowerStorageContainerThenDepositsAsOneChain` twins
          `PullFromLowerPriorityStorageContainer` and `StorageContainerToStorageContainerPullClaimsTheSourceStorageContainer`.
        - `APartialWithdrawTakesItsPlanAndLeavesTheRest` twins `WithdrawPullsFromSourceContainerThenDepositsIntoDestinationContainer`
          (five of eight, three left, pack and hands, the goal kept).
        - `ATwoHandPullRidesInTheHandsAndHoldsAgainstAFreshPull` and `AFullTwoHandPullStandingOnItsSourceShowsNoRoomAndKeepsTheDelivery`
          twin `WithdrawTwoHandWoodRidesInHandsThenDepositsIntoDestinationContainer` and
          `TwoHandPullHoldsAgainstFreshSamePriorityPullMidCarry` (the full armful of 14 on the source, its NoRoom row).
        - `ATwoHandPullHoldsAgainstAWanderWhenItsSourceIsDrainedMidCarry` twins
          `TwoHandPullHoldsAgainstWanderWhenSourceDrainedMidCarry`; lacks the surplus beyond the destination's maximum
          (the chain's plan never withdraws more than the destination takes).
        - `ATwoHandPullYieldsToACriticalNeedMidCarry` twins `TwoHandPullYieldsToCriticalNeedMidCarry`.
        - `NoPullBetweenSamePriorityStorageContainersOrFromAHigherOne` twins `NoPullBetweenSamePriorityStorageContainers`
          and `NoPullFromHigherPriorityStorageContainer`.
        - `TheDestinationOfHigherPriorityWinsAPullFromOneSource` twins `PullConflictHigherDestinationWins` and
          `PullCriticalDestinationOutscoresLowWithinOpportunisticWork`; its test entry is on committed_work, not
          opportunistic_work.
        - `APullLeavesTheSourceItsOwnMinimumAndWhatOthersClaim` twins `PullDoesNotDrainSourceBelowItsMin`;
          `APullDoesNotOverfillTheDestination` twins `PullDoesNotOverfillDestinationMax`;
          `APullNeedsTheColonyToKnowTheSource` twins `PullRequiresColonyToKnowSourceStorageContainer`.
        - `AGatheringsGoodsKeptAcrossANeedAreTakenOnByTheCarryIn` twins
          `NeedKeepsAStowedHaulAsItsSuspendedRecordAndCarryInAdoptsIt`; `AChainsSuspendedRecordFollowsTheGoodsAndItsRoot`
          twins `ASuspendedRecordFollowsTheGoodsAndItsRoot` (goods gone and root gone; not a root wanting none).
        - `AGatheringCutSeesEveryDefinitionThatYieldsItsItem` twins `HarvestGoalSeesEveryDefThatYieldsItsItem` (one
          option, a harvestable of another yield never its source); lacks the group keys and the visit count, which the
          trace does not expose.
        - `AGoalsPilesOfAnItemAreOneOption` twins `HaulGoalsOfferEachPileOnce` (one option, an item named twice, a pile
          of another item not its source); lacks category goals (a storage goal's category is not reproduced) and the
          visit count.
        - `AGatheringTakeWithNoRoomToCarryShowsNoRoomBeforeAnySource` twins `OverweightColonistOffersNoHarvest`.
        - On real ground (`ChainEntryMeshTest`, `Chains.test.cpp`: a NavigationSystem over open land, a route made to
          fail by a ring of built walls only the walker knows, which splits no component, so the option is offered and its
          route asked): `ACutWhoseRouteFailsHoldsNothingAndItsSourceGoesToAnother` twins
          `AFailedRouteHoldsNothingItHasNotReached` (a routed cut, then its failed state set by hand as the original sets
          it, another colonist deciding while it stands); `ACutWhoseRouteSucceedsAfterFailingTakesItsClaimsBack` twins
          `AFailedRouteThatSucceedsTakesItsClaimsBack` (the route succeeds once he sees the walls go);
          `APickupWalledOffFromItsStorageContainerLetsTheDeliveryGoAndTakesItUpOnceTheWayOpens` twins
          `AWalledOffHaulerLetsTheDeliveryGoAndTakesItUpOnceTheWayOpens`; `ARouteFailureMidGatheringCarriesInWhatHeHasAndFreesTheTree`
          twins `ARouteFailureMidGatheringDeliversWhatHeHas` (a storage root: on a build root the hand-written carry-in
          wins the tie, Remaining differences); `APileWhoseSiteIsNotConnectedIsNotPicked` twins
          `HaulWhoseDepositIsNotConnectedIsNotPicked`; `AConnectedPileBeyondAnUnconnectedOneHoldsTheCutBackAndNoneConnectedDoesNot`
          twins `AConnectedPileRankedLaterStillHoldsTheCutBack` (the unconnected pile nearer; the query passes it over,
          so the chain trace names only the connected pile it takes). Its connected half cannot fail while the
          hand-written pile builder also demotes the cut; (3) re-checks it with the builders gone.
          `ADestinationAStepFromTheFirstTargetIsReachTestedAndOneAtItIsNot` pins `destinationReachable` through
          `resolveChainTarget` (a hand-recorded verdict on the destination);
          `AWalkingPullWhoseSourceBecomesUnreachableEndsAndHoldsNothing` pins the pull whose source goes out of reach: its
          route fails through the same `requestRoute` and `failRoute` as main's pull, whose selection reads the verdict.
        - With no mesh: `AGatheringPickupWhoseRouteFailsPastItsTakeKeepsItsCargoClaimed` twins
          `AFailedRoutePastThePickupKeepsItsCargoClaimed` for a gathering pickup's claim shape (the failed state set by
          hand: on real routes a work chain's failed route leaves a verdict under its step target's key, `verdictKeyOf`,
          and the decision it has at once drops the chain, so no update ends with it standing);
          `HisOwnFoodAndToolAreNeitherCarriedInNorClaimedAsCargo` twins `AColonistsOwnFoodIsNeverDelivered` and
          `ACutCarriesInOnlyWhatItLanded`, read from the claim index, with goods that are neither food nor a tool as the
          control; `WorkGatesComeBeforeTheSourcesAndNoSourceIsWalked` twins `WorkGatesComeBeforeTheSources` (no memory
          walk across the three gates, the tool gate alone for a colonist with room to carry; the NoRoom rows stay
          `AGatheringTakeWithNoRoomToCarryShowsNoRoomBeforeAnySource`'s);
          `AnySelectionButANeedOrTheCarryInDiscardsAChainsRecord` twins `AnySelectionButANeedOrTheCarryInDiscardsTheRecord`.
        - `InterruptedTwoHandArmfulDropsOnceWithWholeQuantity` needs no chain twin: the drop is
          `handleChainInterruption`, one function for both runners, which the hand-written test pins.
        - Fixed by the twins (2026-12-04): a gathering's pickup with no room to carry asked its source query (a walk of
          memory and a kept record) before turning its row NoRoom; it is now settled before any source is asked, on the
          condition the Goals line above states.
      - The claim rule stage 3's entries need: `cut_for_goal`, `haul_pile`, the build-site pile entry, and `carry_in`
        have `gathers` and take the gathering's rules; `pull_from_container` has none and takes the withdraw's rule
        above. A non-gathering take of a pile keeps stage 1's rule (capped at the root's need plus its handed cargo),
        which no entry to ship uses.
    - Remaining differences from the hand-written gathering and pull it replaced (main at 2b9cd7a1), as shipped:
      - Rows: a Reserved row carries its option's size, where the builders sized a pile's at `forGoalAmount(need, carry)`
        and a pull's at `cargoUnitsPerTrip`; a pile held ranked behind a pile too big for a top-up shows no Reserved row,
        where the builders showed the first held in rank order; a pull's NoRoom row stands whenever its plan sizes to 0,
        where the builders' stood only for no carry room; a Regrowing row names its tree by definition only.
      - Accepted (2026-12-04): a landed cut reads "Delivering <item>" by the item's label, where main named its
        definition ("Delivering PlantFiber"); the action line reads each action entry's label ("Pick up" for the
        pickup), where main read the action type ("Pickup"); the details dialog reads the decision's text for a chain,
        where main's tasks read "Going to <definition>", "Going to resource", "Hauling <item>", and "Harvesting"; a
        Reserved row names its holder, which main's rows did not.
      - The score line beside each row (distance, skill, age) is the chain's.
      - A pile top-up is sized against the root's need net of his cargo; main's against that need capped at a storage
        container's room (`DestWant`). Input: need 10, storage room 2, carry 3, a pile of 5: main took it, the entry
        passes it over.
      - Accepted: a withdraw that lifts less than planned commits what it lifted; main committed what he held of the
        item, goods he held before counted, up to the plan.
      - Accepted: a walking pull whose source has nothing above its minimum ends at once; main's ended at its next
        decision.
      - `storageContainersAboveMinimum` feeds every work query that reads storage containers, a `colony_stock` fact
        included; main read whole stock for no work but the pull.
      - The pull's query passes over a storage container with a route verdict at option time; main tested reach at
        selection.
      - `pull_from_container` is offered for any haul goal of a storage root, not only the storage goal system's own.
      - Accepted (cost only): the entries read a storage container's room before any source is known; main read it once,
        after a source was.
      - Accepted (2026-12-04): when a route fails, a chain lets go of its target in the same update, where main's task
        waited for its next decision.
      - The action log names the action entry ("Started withdraw action"), where main named the action type
        ("Withdraw"); scenario 24 step 4 reads the entry.
      - A hauler whose pile another empties ends his haul when his chain sees the pile gone, where main walked to the
        empty pile and ended there.
      - The leaving rule of `BuildActions` asks whether a work chain with a resolved destination delivers goods or
        places a packaged thing, where main asked the haul and harvest task types.
      - Main's decision counters for its builders' memory walks and colony storage work-outs (`workSourceVisits`,
        `colonyStorageWorkedOut`) went with them; the query's own visit counts stand in their place.
    - (2b) parts B and C, before (3):
      - B, done (2026-12-04): the per-decision candidate memo (`QueryEvaluator`, keyed by remembered definition for one
        creature, position, and memory version, cleared as each decision starts), with `BM_ChainGatheringDecision` in
        the work decision bench: BM_WorkDecision's world with a gathering cut per Harvest goal, a pile pickup for the
        build site and the storage container, and the carry-in. Per colonist decision the memo takes the gathering's
        tree walks from 2 to 1 (5 queries a decision) and BM_ChainWorkDecision's from 3 to 1 (4 queries: its three
        harvest goals and the need query, over one tree definition). Timings are in PR 604's `Perf:` line. Storage
        container rows are no memory walk and are outside it.
      - C, done (2026-12-04): the work entry's texts (queries-and-chains.md, A work entry): `{source}` and `{item}`, the
        no-room and regrowing texts, `<text root>` rows by root kind, and `delivering` with `deliveringCard` for a landed
        cut; a no-room row names no source and stands without a Reserved row, and a pile held ahead stays as its
        Reserved row when no pile fits a top-up; a work chain's cut works for its root in the task panel once its goods
        are lifted. With its fix round: work drawing from a source leaves no row with nothing known (a pickup and a pull
        as a cut), a storage container's category rule is worked for each item of it, work for any root serves a build
        site, a crafting station, or a storage container alone, and texts are checked for their placeholders at load.
        Proven against the builders' rows on the test library's text entries (`Chains.test.cpp`, `ChainTextTest`,
        `ChainTextFallbackTest`; `ColonyGoalWork.test.cpp`). The pull's `cargoUnitsPerTrip` 0 case is none: it is at least 1. The
        entries (3) ships carry these texts:
        `cut_for_goal` label "Cutting {source} for {item}", noRoom "Cutting for {item} (no room to carry it)",
        noRoomForCut "Cutting for {item} (too little room left for another cut)", noContainerRoomForCut "Cutting for
        {item} (too little room in the storage container for another cut)", regrowing "Cutting {source} for {item}
        (regrowing)", card "Harvesting", delivering "Delivering {item}", deliveringCard "Hauling"; `haul_pile` with
        `<text root="craft">` "Fetching {item} for crafting" / "Fetching for crafting ({item}: no room to carry it)" and
        `<text root="storage">` "Hauling {item} to storage" / "Hauling to storage ({item}: no room to carry it)", card
        "Hauling"; the build-site pile entry label "Fetching {item} for a build site", noRoom "Fetching {item} for a
        build site (no room to carry it)", card "Hauling"; `carry_in` with `<text root>` rows "Delivering {item} to
        build site", "Delivering {item} to crafting station", "Stocking {item} into storage", card "Hauling";
        `pull_from_container` label "Pulling {item} from lower-priority storage", noRoom "Pulling from lower-priority
        storage ({item}: no room to carry it)", card "Hauling".
      - A rule with no test: a refused pick (a chain start refused at a pile, `chainRefused`) giving way to the next
        ranked pile and still counting for `pileConnected` when connected is built, and unreachable with valid data. A
        refusal comes only from `startChain` failing (a creature lacking its components, an unwired library,
        `takeKnownClaims` or `claimForGo` failing on a full claim list or an Inbound claim with no root goal, item, or
        destination entity, a `go` with no target, nesting too deep), and each of these fails every pile of a goal alike.
      - Shipped (stage 3, 2026-12-04, with ticket 40): `assets/config/work/gathering.xml` holds `cut_for_goal`
        (`skill="Farming"`, chain `cut_and_carry_in`), `haul_pile`, `haul_pile_to_site` (the build-site pile entry,
        `goal="build"`, label "Fetching {item} for a build site"), and `carry_in`, all four with `gathers`, on
        `opportunistic_work`, with the texts part C lists; `pull_from_container` is in `pulling.xml`. The pile, cut, and
        pull queries weigh `destination_distance` beside `distance`, so sources rank by the whole trip. The task groups
        `harvest` (`cut_and_carry_in`) and `haul` (`haul_from_pile`, `haul_from_container`, `carry_in`) are declared in
        the conditions vocabulary, so `current_task(harvest)` and `current_task(haul)` read the chains.
      - Deleted (stage 3, 2026-12-04): the hand-written cut, pile haul, carry-in, and pull: `WorkSources`, the builders
        and `WorkCandidates`, `WorkKind`, `WorkGroup`, `RankedSource`, `RootSupply`, `PickupRoom`, `PileReach`,
        `SharedWork`'s pull sources, `startHarvestAction`, `startHaulAction`, `headToDeposit`, `carryHarvestIn`,
        `startAction`, the harvest and haul task fields, `chainStep`, `haulFromInventory`, `SuspendedWork::chainCargo`,
        `takeOverCargo`, `harvestToDeliveryLeg`, `claimsToDeliveryLeg`, `TaskType::Harvest` and `Haul`, `ActionType`'s
        and `FactoryAction`'s pickup, withdraw, harvest, and deposit, `DecisionTrace`'s haul and harvest fields and
        `servesActiveWorkOrder`/`servesStorageStocking`, and `BM_WorkDecision`.
      - Stays for the craft (ticket 41): `TaskType::Craft`, `startCraftAction`, the craft option, `recordCraftSlotClaim`'s
        slot claim, the craft factory entry, and the craft's skill bonus, read as `SkillBonus::of(skills, "Crafting")`.
      - Fixed in stage 3 (2026-12-04), found in the game: a carry-in toward a craft root was never offered, since a
        craft goal names no accepted items; the carry-in is offered for each item he carries, whatever the goal names
        (`collectWorkItems`). And a `have` of his own food or tools was met by his provisions or equipment, so a haul
        from a pile of axes delivered his own axe and left the loose one, and goods of another work's suspended record
        met a pile or pull's fetch too, so he delivered them without fetching the remainder main fetched; a `have` is
        met only by goods beyond what he held when the work was offered (`ChainGoal::heldAtOffer`, `haveMet`), and a take at
        the source finds already held only goods beyond them too (`buildTake`), where it took his goods as the withdraw. The
        two-hand guard counts a fetch or carry-in chain before its take, as main's counted a Haul task. A tool a deposit
        leaves on him is cargo whose delivery ends and is set down, as main's was. A work chain whose root goal is gone
        holds no task against a lower rung, so the cut for a cancelled site is let go and its armful put down. A cut's
        tree he heads for holds unless another beats it by more than the in-progress margin (the query's
        `keepMarginMeters`, the margin's worth in metres of the distance factor), as main ranked each tree with the
        margin on the one he was on; a pickup's pile and a withdraw's storage container are picked afresh at each
        decision, as main's haul gave every source the margin alike; a blocker and a builder spot are still kept while
        they serve.
      - Tests (2026-12-04): every test that read the deleted code is ported onto the shipped entries, the expectations
        unchanged; none is wrapped. Deleted: the hand-written tests that a chain twin above covers, as PR 608 maps them,
        and `AStorageContainerWithNoSourceIsNeverMeasured`, whose room read is the accepted cost above.
40. Pull between storage containers. Shipped (2026-12-04, PR 608, with ticket 39).
    - Built: `pull_from_container`, `below_destination`.
    - Deleted: the rest of the haul builder and start; `headToDeposit`, `chainStep`, and the haul fields, which the pull
      uses (its withdraw heads for its deposit through them).
    - Must pass: the `Pull*` and `TwoHandPull*` tests, `StorageContainerToStorageContainerPullClaimsTheSourceStorageContainer`,
      `WithdrawPullsFromSourceContainerThenDepositsIntoDestinationContainer`,
      `WithdrawTwoHandWoodRidesInHandsThenDepositsIntoDestinationContainer`, `NoPullBetweenSamePriorityStorageContainers`,
      `NoPullFromHigherPriorityStorageContainer`; the pull scenario.
    - Depends on: 39's first two stages; lands with its third (ticket 39, Staged).
    - Its engine pieces are built and proven on a test entry in ticket 39's stage 2b part A (ticket 39, Settled): the
      source read above its own minimum, the claims, the withdraw's commit, the Reserved row, the two-hand carry, and
      the carry-in taking its record on. What is left is the entry itself with its option text, and the deletion.
    - Shipped (2026-12-04, with ticket 39's stage 3): `pull_from_container` in `assets/config/work/pulling.xml`, chain
      `haul_from_container` (`have item="goal" fetch="withdraw_for_goal"`, then the deposit), its query
      `container_to_pull_from` (`below_destination` below 1, weighing `distance` and `destination_distance`), on
      `opportunistic_work` with the texts ticket 39's part C lists; the hand-written pull, `headToDeposit`, `chainStep`,
      and the haul fields deleted. Its tests are in ticket 39's stage 3 list.
41. Craft.
    - Built: the craft work entry, the fixed-duration `craft` action with the `<craft>` effect, the
      slot claim.
    - Deleted: the craft options, `startCraftAction`, the craft fields, `recordCraftSlotClaim`. The `<craft>` row's
      target struct stays (`CraftAtStation`), as the design note below says.
    - Must pass: `AStationsSlotIsHeldByTheCrafterThatSelectedIt`,
      `MultiUnitCraftWithFetchedAndHarvestedInputsCompletes`, `CraftFetchCountsTowardTheCraftRoot`,
      `TheLastUnitOfAnIngredientIsFetchedOnce`, `CraftDepositMetersToRecipeNeedAndKeepsSurplus`, the
      `Craft*` tests, `CraftingGoalSystem.test.cpp`; scenario 01.
    - Depends on: 40.
    - Design (2026-12-04): one change, the engine pieces under 300 lines beside the deletion.
      - The entry, in `assets/config/work/crafting.xml`, as the spec's [The craft and its carry-ins](../../technical/queries-and-chains.md#the-craft-and-its-carry-ins)
        gives it, with the craft's texts:
        ```xml
        <work id="craft" goal="craft" category="crafting" rung="committed_work" skill="Crafting" ages="false"
              label="Crafting {}" awaiting="Crafting {} (awaiting materials)" unexplored="Crafting {} (use area unexplored)"
              card="Crafting">
          <chain id="craft_at_station"/>
        </work>
        <chain id="craft_at_station">
          <go to="destination"/>
          <do action="craft" claims="slot"/>
        </chain>
        ```
      - The action: `craft` in `assets/config/actions/making.xml` is shipped (`workFrom="job"`, `hands="free"`,
        `interruptable="false"`, `<craft/>`), and the chain runner's `do` already starts it (`buildCraft`) and keeps the
        job's progress for the dialog.
      - What the engine lacks, keyed on the `<craft>` row and the step's claims, not the goal type:
        - A work entry whose acting action crafts is offered for its goal waiting on its materials as for an available
          one, and its row reads the station as it stands at the decision, as the craft option read it: a station that
          is no working station or has no job of a known recipe is no row; one whose use area has no room on seen ground
          a NoSource row reading `unexplored`; one whose store lacks an input of the job (the inputs summed) a NoSource
          row reading `awaiting`; otherwise the option, offered through the chain. The goal is read for its existence and
          its root's NowhereToStand alone.
        - `awaiting` and `unexplored` on a work entry, placeholders checked at load as its other texts.
        - `{}` of a craft goal names the station's current job by its recipe's label.
        - The destination a work chain's step holds a slot on is Reserved while another holds that slot, naming the
          holder, as a named target's use is (`claimsOnDestination`); a station's one slot reads "station in use by"
          before the holder, every other Reserved row "reserved by".
        - A craft whose station no longer holds the job's inputs at its start ends with no refusal (`DoStart::Ended`), so
          he decides again at once, as the craft start cleared his task.
        - The two rules the craft factory's shape held become engine rules of any action with a `<craft>` row: its time is
          the job's (`workFrom="job"`), and it has one `<craft>`, with the factory's error texts.
      - Deleted with it: the craft option and `SharedWork`, `startCraftAction`, `Action::Craft`, `TaskType::Craft` and
        `ActionType::Craft` with their names, the craft fields of `Task` and `EvaluatedOption`, `recordCraftSlotClaim`, the
        craft cases of the UI adapters, `ColonyGoalWork`, `ColonistTerms`, and `DecisionTrace`, and the code only a
        hand-written option reached: `firstAction`, `taskFirstActionNeedsHands`, the non-chain halves of `needsFreeHands`,
        `isSameTask`, `isOptionCurrentTask`, `classifyTier`, and `selectTaskFromTrace` (the hold stays), the tie rule
        putting a hand-written option before a chain option, the hand-written branch of `ActionSystem::update` (a player's
        move order still clears on arrival), and the factory layer of `resolveActionEntries` (`FactoryAction`, its
        shapes), whose last factory the craft was. `CraftingEffect` stays: it is the `<craft>` row's target data, as
        `CollectionEffect` is the `<take>`'s; ticket 44 names each for the kind of thing it holds (`CraftAtStation`,
        `TakeSource`).
      - Left for ticket 44: `TaskType` is `None` and `Chain`, `ActionType` `None` and `Chain`, and `EvaluatedOption::taskType`
        with `classifyTier`'s two cases, the claim holder's task type, and `Action::fromEntry`'s type parameter.
        `kTaskTypeNames` and `current_task`'s task type names went with the craft, none being left.
      - Every player-facing string of main's craft, and where it is read from:

        | Where | Main's text | From |
        |---|---|---|
        | Trace row, Tasks panel row, task line | Crafting {recipe} | `label` |
        | Trace row, station waiting for inputs | Crafting {recipe} (awaiting materials) | `awaiting` |
        | Trace row, use area unexplored | Crafting {recipe} (use area unexplored) | `unexplored` |
        | Trace row, slot held | Crafting {recipe} (station in use by {holder}) | `label` and the slot's holder phrase |
        | Colonist card | Crafting | `card` |
        | Action line | Craft | the `craft` entry's `label` |
        | Details dialog at the station | Crafting {recipe} | the decision's text |
        | Thoughts | Started a craft, Finished a first craft | the `craft` entry's id |

      - Tests: each hand-written test's world is kept and its handles move to the chain (`isRunning(task,
        "craft_at_station")`, the chain's option in the trace); tests that ran a take or a deposit on a Craft task run it on
        a chain at its `do`; the factory-built craft actions are built from the shipped entry as the chain's `do` builds
        them. The map is in the change's description.
      - Expected differences: a newly queued bill or newly installed station is worked from the crafting goal system's
        next poll (at most 60 frames), where main read the stations at every decision (a bill finished or a station crated
        is read at once, as before); the details dialog on the way reads the decision's text, where main read "Going to
        crafting station"; the log and dev tools name the action `craft` and the chain; a craft tied with another option
        on every term ranks by goal, not station; the in-progress margin keeps to the station when its next job changes
        recipe on the way; a station with no known way reads NoSource at every row, where main tested only down to the
        selection; a recipe naming one item on two lines waits for their sum, where main offered it on each line alone and
        could not start it.
      - Tests (2026-12-05): ported with their expectations, two excepted for want of any task type name: `current_task`
        and a task group named like an existing name are checked against `craft_at_station` (a chain), where they named
        the `craft` task type. Setup added where the hand-written option needed none: a craft goal where a test world had
        no crafting goal system, the shipped chains wired for colonists given no creature, and a queued job where a craft
        test named its recipe on the task. A take or a deposit once run on a Craft task runs on a chain at its `do`. New:
        `ACraftReadsItsStationAsItStandsAtEachDecision`. No assertion drops.
42. Interruptable crafts (behavior change, the AI and action half of WOR-822, Interruptable crafts:
    saved progress, what interrupts, and the crafter's hold on the station).
    - Built: craft progress on the job as `<work>`, which needs the work primitive's target generalized
      from a structure blueprint to a job, a fixed-rate work form with no skill, and no structure
      callbacks for a job; interruptable craft, build, and deconstruct; the crafter's hold and the
      `own_unfinished_work` rung. WOR-822 on the board is re-scoped to what is
      not AI: the job's storage, the hold's UI, the bench's look.
    - Deleted: the fixed-duration `craft` duration.
    - Must pass: the WOR-822 tests; the changed expectations of the craft and build interruption tests,
      listed in the PR; scenario 01.
    - Depends on: 41.

### Phase 6

43. Low-mood behaviors.
    - Built: `<lowMood>` entries, the `low_mood` rung, the target query's weighted draw, the effect
      chain, the roll, the log-only chains, `count_of`, `per`, `mood_source`, the facts as terms on `target`,
      `human_mood`, `observed`, `any_need_urgent`, `<ends hours>`, `<ends when>`, and the start limit (stages 1, 2a,
      and 2b); each behavior's cooldown, `<ends hours>` counted from the act, the baseline affinity read from
      attributes and traits, and an episode taking a colonist from direct control (stage 2c); bumping by rung, the
      `low_mood` rung marked (its own ticket, after stage 2c); the shipped behaviors and what the player sees wait for
      stage 3.
    - Deleted: the colony-wide `<Cooldown>` of `<Episodes>`, the `<affinity when add>` condition rows and the
      creation-time affinity start (stage 2c).
    - Must pass: the WOR-951 tests, scenario 18.
    - Depends on: 12, 15, 32. It can land beside phase 5: a low-mood behavior interrupts any task
      through the same switch gate.
    - Design (2026-12-05): new behavior a player sees, not a parity move, so every stage that ships a behavior lands
      with the owner's sign-off. The design is [Mood](../../design/game-systems/colonists/mood.md) (Behaviors, Data) and
      [Queries and chains](../../technical/queries-and-chains.md#low-mood-behaviors); the open questions below are the points they
      leave open.
      - What exists on main (88c5eadf): the `<lowMood>` loader (`FileReader::lowMood`: ramp, base, at most one
        `<target>`, `<weight when|per multiply>`, `<requires when>`, one `<effect>`, `<ends after="task">`, one
        `<relief amount>`), its references resolved, its target held to the distance bound as a ranked query, its effect
        counted as started; `LowMoodEntry` on `BehaviorEntry`. The `low_mood` rung in the ladder
        (`priority-tuning.xml`) and the Tasks panel's "Low mood" rung name, with no option on it. The weighted draw
        (`pick="weighted"`: the best 16, each in proportion to its score less the lowest plus 1, from
        `QueryWorld::generator`), and `QueryEvaluator::count`, which a counted query answers. The `<think>` and
        `<leave_colony/>` steps. Mood (`Mood`, `MoodSystem`: the target, the easing, the cause as a need slot or a
        thought id), thoughts with subjects, and the stacking `bottled_up` thought. The vocabulary declares the mood
        terms (`mood`, `mood_cause`, `in_a_row(behavior)` (question 6), `affinity`, `time_below`, `observed`, `colony_mood`) and the
        relationship and ownership terms, and answers none of them; the fact `mood_source` is declared and unanswered.
        Nothing rolls, no shipped behavior holds a `<lowMood>`, and no `<lowMood>` row's condition is parsed.
      - Load (stage 1). A `<lowMood>`'s `<weight when>` and `<requires when>` parse against the vocabulary with the
        other row conditions (`compileRowConditions`), each a load error naming the file, the behavior, the row, and the
        column when it does not parse. Its rows are the one place a row binds `target`: the behavior's drawn target. A
        row naming `target` in a behavior with no `<target>` could only read Unknown, and is a load error. `per` names a
        declared Number term that takes no argument, else a load error. The `<target>` query picks by a weighted draw
        (`pick="weighted"`), and an effect chain that uses `target` (a `go` or `do` naming it, or a `think` to it before any
        `go`, in its own steps, a chain it runs, or a `have`'s fetch) needs a `<target>`; each is a load error naming the behavior.
      - The roll (stage 2), in `AIDecisionSystem`, since the target draws are queries and the evaluator is the
        decision's. Each update, for each colony member with a mood, no episode, and the cooldown of the behavior whose
        episode last ended over, under direct control or not, once a game hour on his own clock (counted from when the roll first sees him, so a colony never rolls in one frame). The chance is
        `((rollBelow - mood + shift) / span)^exponent x maxChance`, at most `maxChance` and 0 at `rollBelow` and above,
        `shift` coming from Sanity and Volatile (question 4). On a hit every low-mood behavior the creature includes
        takes part: one with a `<target>` draws it by its query, and is out when none is drawn; its weight is
        `base x ramp(mood) x each <weight> that applies x affinity`, a `per` row's multiplier raised to its term's value,
        and 0 when a `<requires>` is false or Unknown; one behavior is drawn in proportion to its weight. The mood cause
        multiplier of the design is an ordinary weight row (`<weight when="mood_cause is hunger" multiply="2"/>`). The
        roll and its target draws use a generator of their own, seeded from the sim's seed, never the decision's, so an
        episode leaves every wander's draws as they were and the same game rolls the same episodes. A colonist's roll
        costs a decision one comparison and runs at most once a game hour.
      - The episode (stage 2). The pick is held on the colonist (`LowMoodEpisode`: the behavior, the target, whether its
        chain has started, when it began), as an order is (`PlayerOrder`), and offered at each of his decisions on the
        `low_mood` rung as a chain option of its own kind (`ChainEntryKind::LowMood`), its chain the `<effect>` and its
        target the drawn one (`go to="target"`); a decision is requested at once. It outranks orders, urgent and
        ordinary needs, and work; a critical need takes him from it through the switch gate, and an episode left is
        over, never resumed. It ends at the first of its `<ends>`: its chain finishing (`after="task"`), and the forms
        question 9 settles; every `<lowMood>` states at least one `<ends>` row, and its chain finishing ends it in any
        case, so no episode runs without end. While an episode is held, orders and direct control are refused
        (`OrderRefusal::InEpisode`), and an order he holds waits behind it on its lower rung. An episode picked for a
        colonist under direct control takes him from the player (question 21): control is released by the player's own
        release (`releaseControl`: his walk order, route, and movement), the scene is told through
        `AIDecisionSystem::setControlTakenCallback` and lets go of him with the refusal's toast under his name, and the
        episode proceeds. The rule for a target another colonist holds is the design's: the episode bumps a claim on it
        held on a lower rung ([Mood](../../design/game-systems/colonists/mood.md), the episode cycle, step 3;
        [Task claims, Bumping](../../technical/task-claims.md#bumping)), built as its own work after stage 2c (question 17).
      - Relief and development (stage 2). An episode whose chain finishes gives its relief as a timed thought, its size
        from the relief table (none, small +3 for 6 h, medium +8 for 12 h, large +15 for a day) and its words from
        question 7, and any relief ends the `bottled_up` stack. A colonist's affinity for a behavior is his baseline
        with what his episodes taught him (question 5): the baseline is 1.0 with the behavior's `<affinity>` shifts,
        an attribute row scaling with his level (none at its `from`, its `add` at its `to`) and a trait row the
        tuning's fixed 0.5, added together and held at 1.5, worked out from his attributes and traits whenever it is
        read and never kept; the behavior's learned part rises 0.15 at the pick, to at most 3.0 in all, and every other
        drifts back toward 0, so the affinity returns to his baseline. The cooldown is the ended behavior's own
        `cooldownHours`, started when its episode ends by any path, and it holds off his next roll (question 3).
        The learned parts, the run of consecutive picks, and the roll's clock are one component on the colonist
        (`MoodTendencies`).
      - Terms and facts. Stage 1 answers the term `mood` (the colonist's `Mood::value`) and the fact `mood_source`: for a
        human candidate, the signed sum of the held mood effects whose thought has that human as its subject, over the
        sum of the sizes of every held mood effect, 0 when nothing is held. Stage 2 answers `mood_cause` (a need's id or
        a thought type's id), `colony_mood` (the members' average mood), `observed` (another member's sight holds him),
        `time_below(value, hours)` (from the roll's record of when mood was last at or above each value), `affinity`, the
        consecutive-pick term (question 6), `count_of(query)` (question 1), and each fact as a term on `target`
        (`built_by_self(target)`) for a target that is a thing or a human. A term or fact whose system does not exist
        (crowding, scarcity, relationships, ownership, workload, rooms) stays declared and unanswered, so a weight on it
        does not apply and a requirement on it keeps the behavior out of the roll; when its system lands, its rows take
        effect with no change to the entries. No term stands in for a missing one.
      - What the player sees (stage 3, with the first shipped behaviors), in the design's words: the colonist is seen
        doing it; the info panel's current-task line and the task list read the behavior's `label` (question 10); the
        card carries the episode badge and the marker above his head; the Log tab shows the episode with the picked
        behavior and what set it off (question 8), and the relief thought; the Tasks panel lists the episode on the Low
        mood rung; a toast by the design's table, none for Hold it together and the quiet withdrawals; the Bio tab names a
        tendency (an affinity at 2.0 or above). The dev verb `episode` starts one on a colonist (a behavior and, for one
        with a `<target>`, a target), and `what=colonists` lists a colonist's episode and affinities.
      - The 24 behaviors. Real: the behavior does what the table says once this ticket's engine and terms are built.
        Partly real: it runs, and the named weights or ends read a system that does not exist, so they do not apply.
        Held: its effect, target, or requirement needs a missing system, so it ships with that system and not before,
        neither log-only nor out of the roll (questions 12, 13, and 30).

        Toast levels follow the design's Toasts and alerts: warn for a behavior that hits another colonist or colony
        property, crit for a dangerous behavior under way (fight, arson, vandalism) and for leaving or walking into the
        unknown, none for Hold it together and the quiet withdrawals. Venting, spreading gloom, and eating colony food
        are read as hitting a colonist or colony property.

        | Behavior | Target query | Effect chain | Status, and what is missing | What the player sees |
        |---|---|---|---|---|
        | Hold it together | none | `<think thought="bottled_up">` | real; the liked-colonist weight waits on relationships; the ramp "any" is question 11 | nothing in the world; "Bottled up xN" in the Log and the mood breakdown; no toast |
        | Dawdle | none; requires `current_task(work)` | `<do>` an interruptable 6 h idle action where he stands | partly: overworked (workload), the "mood recovers" end (question 9) | sitting idle beside his work, "Dawdling"; no toast |
        | Wander off alone | none | `<go>` a drawn place away from him, then an interruptable 3 h linger | partly: crowded (crowding), recent argument (relationships), the urgent-need end (question 9) | walking off; small relief; no toast |
        | Oversleep | a sleep spot (`<from kind="bed"/>`, `<from place="here"/>`, weighted) | `<go to="target"/>`, sleep to full, then a 4 h lie-in | real | asleep past rested; small relief; no toast |
        | Walk into the unknown | none; requires `unexplored_in_sight` | log-only | held: lands with exploring unexplored ground and getting lost | the Log entry; crit toast (question 12) |
        | Leave the colony | none; requires `time_below(12, 48)` | `<think>`, `<leave_colony/>` | held: lands with the walk to the edge and the unload; relationships, bed ownership (question 13) | off the roster; crit toast |
        | Vent to someone | a colonist within 5 m, weighted by opinion | `<go to="target"/>`, a talk action, `<think>` to self and to the target | partly: likes (relationships), the listener stopping (question 16) | talking face to face, "Venting to Rin"; medium relief; a small drain on the listener; warn toast |
        | Snipe / insult | `who_to_snipe_at` (the spec's, with `mood_source`) | `<go to="target"/>`, a snipe action, `<think thought="insulted" to="target"/>` | partly: dislikes and opinion (relationships) | "Sniping at Rin"; the target's thought; warn toast |
        | Argue | a colonist within 5 m | `<go to="target"/>`, an argue action ending on `target_left`, thoughts to both | partly: dislikes (relationships), "target also low" (question 19) | arguing face to face, "Arguing with Rin"; small relief; warn toast |
        | Spread gloom | none; requires `count_near(colonist, 5) >= 2` | a mope action, `<think to="witnesses"/>` | real | moping; the witnesses' thought; warn toast |
        | Fist fight | a colonist within 3 m | log-only | held: lands with combat and injury, breaking it up | the Log entry; crit toast (question 12) |
        | Binge eat | edible within 15 m (yields, piles, storage containers), weighted | `<go to="target"/>`, a take, eating to full | real | eating, "Binge eating"; small relief; warn toast (colony food) |
        | Eat the last of something | edible with `<exclude fact="colony_stock" above="2"/>` | `<go to="target"/>`, a take, eating | partly: scarcity, the thought for whoever wanted it (likes) | "Eating the last Stew"; small relief; warn toast |
        | Hoard | a storage container within 15 m | `<go to="target"/>`, a withdraw into his pack | partly: scarcity; the stash (question 14) | "Hoarding"; small relief; warn toast |
        | Abandon craft | none; requires `mid_craft` | a walk away, `<think>` | partly: interruptable crafts (ticket 42; a fixed-duration craft blocks every switch), repeated interruption (events) | walking off from the station; no toast (it hits nothing) |
        | Smash item | a loose item or tool within 5 m | log-only | held: lands with an item's condition (`<damage>`) | the Log entry; warn toast (question 12) |
        | Vandalize structure | a wall or station within 5 m | log-only | held: lands with a structure's condition, who built it (`built_by_self`), rooms (`hours_indoors`) | the Log entry; crit toast (question 12) |
        | Scatter stockpile | a storage container within 10 m | `<go to="target"/>`, a withdraw, a walk to a drawn place, `<drop/>` | partly: scarcity | the goods on the ground; medium relief; warn toast; the witnesses' thought |
        | Arson | none; requires a lit fire within 5 m | log-only | held: lands with fire | nothing (with fire: crit toast) |
        | Skip hygiene / go anywhere | none | relieving where he stands | real | "Going wherever"; no toast (it hits no one) |
        | Relieve self on a station or doorway | a station or door within 5 m | `<go to="target"/>`, relieving there with its bio pile | partly: recent craft interruption (events), doors where none is built, germs | warn toast; small relief |
        | Hide someone's tool | another colonist's tool within 5 m | log-only | held: lands with tool ownership | nothing (with ownership: warn toast) |
        | Soil someone's bed | `bed_to_soil` (the spec's) | the spec's | held: lands with bed ownership | nothing (with ownership: warn toast) |
        | Dirty hands in the food | food storage within 5 m; requires `need(hygiene) < 25` | log-only | held: lands with germs on food | the Log entry; warn toast (question 12) |

        Counts: 5 real (Hold it together, Oversleep, Spread gloom, Binge eat, Skip hygiene), 10 partly real (Dawdle,
        Wander off alone, Vent, Snipe, Argue, Eat the last of something, Hoard, Abandon craft, Scatter stockpile, Relieve
        on a station or doorway), 9 held (Fist fight, Smash item, Vandalize structure, Dirty hands in the food, Walk into
        the unknown, Leave the colony, Arson, Hide someone's tool, Soil someone's bed). The systems they wait on:
        relationships and their events, ownership (beds, tools), fire, scarcity, crowding, workload, rooms, combat and
        injury, item and structure condition, germs, exploring, the walk to the edge and the unload, likes and desires,
        a shared conversation, the builder record, and doors. Each behavior's duration and cooldown are the ones
        [Mood](../../design/game-systems/colonists/mood.md)'s tables give, settled by the owner (question 31), and its
        entry carries them when it ships.
      - Stages, each shippable alone:
        1. Engine, load and the stage 1 terms: the `<lowMood>` row conditions and the load checks above, the term `mood`,
           the fact `mood_source`. No shipped entry; nothing a player sees changes. Built (2026-12-05):
           `RowConditions::ofLowMoodWeight`, `perTermOfLowMoodWeight`, and `ofLowMoodRequirement`, checked by
           `compiledFrom`; `Loader::checkLowMood`; the `mood` term in `ColonistTerms`; `mood_source` in the query evaluator.
           The `per` value and the weight are read by the roll in stage 2, which calls them.
        2. The roll and the episode, proven on the test library's low-mood entries: the roll tuning in the human's
           `mood.xml` (question 2), `LowMoodEpisode` and `MoodTendencies`, the option on the `low_mood` rung, relief,
           affinity, the cooldown, the refusals of orders and direct control, the stage 2 terms and facts on `target`
           (after questions 1 and 6), and a roll case in the decision bench. No shipped behavior, so nothing rolls in the
           game. Built in two changes. (a) Built (2026-12-05): `<Episodes>` in the human's `mood.xml` (`MoodEpisodes`:
           the roll, the cooldown, the shift rows, the relief table and the thought type relief ends, the affinity, and
           the refusal's text); `<relief amount thought>`, the thought required for any relief; `<affinity when add>`
           rows, compiled with no `target` (`RowConditions::ofLowMoodAffinity`); `per` as one term answering a Number,
           with its arguments (`ConditionVocabulary::parseNumberTerm`, `RowConditions::perOfLowMoodWeight` and `number`);
           `low_mood` as a rung the decision ranks on (`DecisionRungs::lowMood`); `MoodTendencies` and `LowMoodEpisode`;
           the roll, the pick, the episode option (`ChainEntryKind::LowMood`), relief, the cooldown, and
           `OrderRefusal::InEpisode` from `issueOrder` and `enterControl` (`LowMoodEpisodes.cpp`); the terms
           `mood_cause`, `colony_mood`, `time_below`, `affinity`, and `in_a_row` (`MoodTerms.cpp`), with `behavior` and
           `mood_cause` owned sets the low-mood behaviors and the need and thought type ids fill; and `BM_EpisodeRoll`.
           `Loader::checkLowMood` reads a chain a `<run>` starts with the walking state of the chain that runs it.
           (b) Built (2026-12-05): the seam, `conditions::QueryAccess` (`count` and `targetFact`), which
           `ConditionContext::queries` carries and the decision implements with its evaluator
           (`AIDecisionSystem::EpisodeQueries`), handed to a `<lowMood>`'s weight, `per`, requirement, affinity, and
           end rows; the conditions never include the queries, which include the conditions for a row's `when`.
           `ConditionContext::targetDrawn` keeps `target` known for a drawn thing or place, which is no entity.
           `count_of(query)` over the owned set `query` (the library's query ids), and every fact a term on `target`
           (`conditions::provideQueryTerms`, the sim declaring the facts and answering the answered ones through
           `QueryEvaluator::factOf` on the drawn candidate); the fact `human_mood` (question 19); `observed` (a
           member's memory stamping him at `VisionSystem::lastPassAt`); `any_need_urgent`; `<ends hours>` (from when
           the chain starts) and `<ends when>` (asked of the colonist alone once the chain has started, at most once a
           game minute; naming `target` is a load error). An episode they end ran its course and gives its relief
           (question 25); his task leaves its chain (`runsAnOrderOrEpisodeNotHeld`), and a chain whose episode ended
           while an action that cannot be interrupted ran starts no further step (the chain runner's check). "Ramp:
           any", both ramp attributes left out (question 11). Each fact names the kinds of candidate it describes
           (`FactSpec::describes`): read on a target of another kind, or one reading a work option's goal with none, it
           is Unknown, and what it reads (the storage containers for `colony_stock`) is listed for it whatever the
           target query reads. The load checks: a term reading the query engine (`ConditionVocabulary::queryUse`:
           `count_of`, a fact) in an idle row, a query's `when`, a `<satisfiedBy>`, or a thought's line is an error,
           and a fact applied to anything but `target` in any `<lowMood>` row is an error (`compileRowConditions`,
           `ThoughtTypes`); a fact on `target` describing no kind the target query's `<from>` rows draw, or reading a
           goal, is an error (`queries::targetFactErrors`); a query with some rows of a kind it describes loads, the fact
           reading Unknown on any other candidate. A drawn thing or place is no entity, so comparing it as a target
           (`target != self`) reads Unknown. `{target}` in the label is stage 3's, with the badge.
           For stage 3: a fact on `target` costs a new evaluation's setup and query world each time a row reads it;
           cache the facts read of one drawn candidate for the roll when behaviors read several.
           Ends in the design's tables no form expresses, for stages 3 and 4 to give forms or settle: an end naming the
           target ("target walks away", Argue); hours counted from a condition ("4 h past rested", Oversleep, one of
           stage 3's five; "1 day" with "or lost", Walk into the unknown); "food runs out" (Binge eat); "the stash is
           full" (Hoard); "one side hurt or flees, or a third breaks it up" (Fist fight); "fire is lit" (Arson).
           "An urgent need" (Wander off alone) is the urgent level, which `any_need_urgent` reads: the tables name "a
           critical need" apart where they mean it (Walk into the unknown), and a critical need interrupts any episode
           through the switch gate.
           Rule (2026-12-05, the coordinator's, the owner may overrule): a pick a non-interruptable action holds off
           waits no longer than `<Start withinGameHours="1">` in `<Episodes>` after the pick, since an action may last
           hours (a sleep) while orders and direct control are refused; past it the episode is over, with no relief,
           and the cooldown starts.
           Shipped numbers: the roll's line 45, span 40, exponent 2, and 30% cap, the 10-point limit on the shift, the
           relief table, and the affinity's start 1.0, rise 0.15, and cap 3.0 are the design's; the 4-hour cooldown
           (question 3), Sanity's slide from +10 at 0 to -10 at 20 and Volatile's +5 (question 4), and the 0.01 a game
           hour drift (question 5) are this plan's recommendations, all data the owner may change. No `<affinity>` row
           ships (the design gives no shift sizes), and the refusal's text ("Needs a moment before taking orders") waits
           on the owner's words (question 20). Under direct control the roll records his mood and drifts his affinities,
           and rolls nothing (question 21); the last picked behavior holds its affinity (question 24). An episode
           offered and beaten by a higher rung before it starts is over, as one taken over after it starts; one a
           non-interruptable action on a lower rung holds off waits for that action, for at most the hour of (b). The
           colonist card reads the
           behavior's label during an episode; the badge, the marker, and `{target}` in the label are stage 3's.
           Nothing is serialized: the game has no save.
           (c) Built (2026-12-11), the owner's answers on test entries, no shipped behavior: `cooldownHours` on
           `<lowMood>`, required and above 0, the ended behavior's own cooldown however it ended, and the colony-wide
           `<Cooldown>` deleted (question 3); `<ends hours>` counted from the act, the first action the chain starts
           outside a `have`'s fetch (`LowMoodEpisode::actStartedAt`, stamped by `ActionSystem::markEpisodeAct` as the
           action starts), an `<effect>` chain with no such `<do>` beside `<ends hours>` a load error, and `startedAt`
           deleted (question 28); the start limit running to the act, a walk with no way ending the episode, and
           `<ends when>` asked only once the act has begun (question 32); a library wired again keeping his cooldown
           (question 33); the baseline affinity
           (`affinityBaseline`, `affinityOf`): `<affinity attribute from to add>` and `<affinity trait>` rows replacing
           `<affinity when add>` and `RowConditions::ofLowMoodAffinity`, `traitShift` 0.5 and `baselineMost` 1.5 in
           `<Affinity>`, the names checked by `checkEntryNames` (`EntryNameSets::isAttribute`), and `MoodTendencies`
           keeping the learned part (`BehaviorAffinity::learned`) so a changed attribute or trait moves the baseline with
           nothing to migrate (questions 5, 23, and 29); a colonist under direct control rolls, and a pick releases
           control and tells the scene (`setControlTakenCallback`), which toasts the refusal's text under his name
           (question 21). The rule that every episode ends: at least one `<ends>` row, and the chain's end ends it in any
           case (question 3).
        Then bumping, its own ticket (question 17): a low-mood episode takes its target from a colonist on a lower
        rung. Built (2026-12-11): `bumps="true"` on a ladder `<rung>` (`PriorityConfig::bumps`), the `low_mood` rung the
        one marked; `bumpable` (a lower rung, the holder's live task still the one that claimed and not at its target);
        `ClaimReading::bumps`, set from the reading's rung wherever a reading is made, which reads a bumpable holder of a
        use or a source share as holding, not taking (`queries::takes`); every lower rung reading a bumping rung's claim
        as taken, food included; `ClaimIndex::forEachClaimant`, the claimant list; and the bump wherever the chain takes
        its claims on a target, its selection and a later leg alike (`ActionSystem::takeStepClaims`, then
        `AIDecisionSystem::bumpLowerRungs`, in `Bumping.cpp`): every bumpable holder of a use, unless a holder it may not
        bump still holds it, and of a source the lowest-ranked, latest bumpable shares that cover its shortfall, none
        when they cannot or its count is unknown (`takeableUnits`, shared with the arrival check). A bumped holder's claims on the
        target leave his task and the index at once, his task is marked with the bumper (`Task::bumpedBy`), and his
        next decision ends it through the switch path as any interruption does (`bumpHolder`). A slot is never bumped,
        nor a claim on goods carried. Nothing ships a `<lowMood>`, so nothing in the game bumps. Tests on test entries
        in `LowMoodEpisodes.test.cpp` (`AnEpisodeBumpsAHolderOnALowerRungAsItsChainTakesTheTarget`,
        `AHolderWhoReachedTheTargetByWalkingIsNotBumped`, `ALaterLegOfABumpingChainBumpsAsItsSelectionDoes`,
        `ASourceOfUnknownCountIsSharedAndBumpsNobody`,
        `TwoEpisodesInOneUpdateBumpOnceAndPassOverTheSameAndAHigherRung`, `AHolderAtWorkOnTheTargetIsNotBumped`,
        `AUseAHolderItMayNotBumpStillHoldsBumpsNobody`, `AShareOfASourceIsBumpedFromTheLowestRankedLatestHolderOnly`,
        `AShortfallTheBumpableSharesCannotCoverBumpsNobody`, `AHolderBumpedFromAStoreStillHoldingSomeStartsAgainAtHisDecision`,
        `AnActionBegunAfterTheBumpDoesNotKeepTheBumpedTask`), `ArmfulBetweenCutsTest.ABumpedCutCarriesItsArmfulInRatherThanHoldTheLeg`,
        and the ladder's `bumps` in `WorkConfig.test.cpp`. A bumped task ends at its colonist's next decision on every
        path; a bumped colonist with a two-hand armful its root wants carries it in, the carry-in checked as the
        selection checks a row (`checkRow`). The rule is [Task claims, Bumping](../../technical/task-claims.md#bumping).
        Stage 3 is unblocked once this merges; a colonist who loses a target to an episode is shown nothing (question
        17 (c)).
        3. The shipped behaviors and what the player sees (behavior change), each with its duration and cooldown from
           Mood's tables (question 31). (a) The five real ones: Hold it together, Oversleep, Spread gloom, Binge eat, Skip
           hygiene. (b) Vent, Snipe, and Argue, one-sided (question 16). (c) Dawdle, Wander off alone, Eat the last of
           something, Hoard (his own pack as the stash, question 14), Scatter stockpile, and Relieve on a station or
           doorway; Abandon craft after ticket 42. Each part real as the table says, its missing system's rows waiting.
           What the engine still needs for them: `{target}` in the label, the episode badge and the marker above his
           head, the dev verb `episode`, the toasts and Log entries, the Bio tab's tendencies (an affinity at 2.0 or
           above, read in full with the baseline), hours counted from a condition (Oversleep's "4 h past rested"), a
           cache of the facts read of one drawn candidate, an end condition that cannot be true at the start, and
           scenario 18's steps.
        4. The nine held behaviors (Fist fight, Smash item, Vandalize structure, Dirty hands in the food, Walk into the
           unknown, Leave the colony, Arson, Hide someone's tool, Soil someone's bed) land with their systems (questions
           12, 13, and 30). Refusing work and refusing food are a ticket of their own (question 15).
      - Tests, bounded, each new rule one break check:
        - Stage 1: rows of `BehaviorLoaderTest.EachEntryMistakeIsOneErrorNamingTheEntryElementAndAttribute` for a
          best-pick target query and for an effect chain using `target` with no `<target>` (a `go`, a `<run>`, a
          `<think to="target">`); `BehaviorLoaderTest.OnlyARankedQueryMustBoundDistance` (a low-mood target ranks, so it may
          draw points around the creature); `QueriesTest.LowMoodRowsParseWithTheTargetBound` (a `per` on a declared term
          nothing answers loads), `QueriesTest.ALowMoodRowThatCannotBeReadIsALoadError`,
          `QueriesTest.MoodSourceWeighsTheHumanAHeldThoughtIsAbout`; `SimTermsTest.MoodReadsTheColonistsMood`.
        - Stage 2: the chance on the curve and the shift; no roll at or above the line, within the cooldown, or more than
          once a game hour; a requirement false or Unknown keeps a behavior out; a `per` row raised to its term's value;
          the pick in proportion to weight over a seeded run; a behavior with a target and none drawn is out; the episode
          outranks an order and work and yields to a critical need, and one left is over; relief only on a finished
          chain, ending the `bottled_up` stack; affinity up at the pick and drifting; the same seed rolls the same
          episodes, and the wander draws are unchanged by an episode; orders and direct control refused during one.
        - Stage 2 (b): the ramp left out full at every mood; `count_of` in a weight row; `human_mood` and
          `distance` of the drawn target in a weight and a requirement; an episode ended by its hours and by an
          `<ends when>` on `any_need_urgent`, with its relief, the end not asked before the chain starts and at most once
          a game minute; an end during an action that cannot be interrupted starts no further step; `colony_stock` of
          the target whatever its query reads; a pick held off past its hour is over and one inside it waits;
          `observed` and `any_need_urgent` as terms; the facts and `count_of` through the seam and Unknown with none, a
          fact Unknown on a kind it does not describe, and a drawn thing compared as a target Unknown; the load errors of
          the `<ends>` rows, the ramp, the start limit, an end naming target, the facts on `target`, and the terms that
          read the query engine in rows asked with none.
        - Stage 2 (c): a behavior's own cooldown after its episode ends by its chain, its hours, and a failed chain, and
          none within it, whatever behavior would be next (`NoRollAtTheLineOrMoreThanOnceAnHourOrWithinTheCooldown`); a
          fetch and the walk to a far target use none of the hours (`TheFetchAndTheWalkUseNoneOfTheHours`); an act not
          begun within the hour and a walk with no way are over (`AWalkThatNeverReachesTheActIsOver`); an end not asked
          on the walk (`AnEndIsNotAskedOnTheWalk`); the rise of 0.15 and the drift of 0.01 an hour
          (`ThePickRisesByItsStepAndTheOthersDriftByTheHour`); the affinity weighing the pick
          (`TheAffinityWeighsThePick`); a library wired again (`ALibraryWiredAgainKeepsHisCooldown`); the baseline from Civility scaled and a trait's fixed
          shift, drift back to the baseline and not 1.0, and a changed attribute or trait moving it
          (`TheBaselineFollowsHisAttributesAndTraitsAndDriftReturnsToIt`, `SimTermsTest` on the `affinity` term); the
          shifts adding and the baseline cap (`TheShiftsAddAndTheBaselineStopsAtItsCap`); an episode taking a colonist
          from direct control (`AnEpisodeTakesHimFromDirectControlAndEndsWhenHeLeavesTheColony`); the load errors of
          `cooldownHours`, the `<affinity>` forms and names, `<ends hours>` with no `<do>`, `<Cooldown>` in `<Episodes>`,
          and the baseline cap's bounds.
        - Stages 3 and 4: one flow test per behavior that runs its chain, and scenario 18's episode steps.
      - Questions for the owner, each with the options and the builder's recommendation first, and how it settled:
        1. How a mod names a query in `count_of` (and a behavior in `affinity`): the full id, `count_of(human/liked_colonist_near)`,
           as `current_task` takes a chain id; or the short id the spec's example writes, read in the row's own folder.
           Recommended: the full id, one rule for every condition, with the spec's examples rewritten.
           Settled (2026-12-05, the owner may overrule): the full id.
        2. Where the roll's numbers live (the line 45, the span 40, the exponent 2, the 30% cap, the cooldown, the
           personality shift, the relief table, the affinity rates): an `<Episodes>` element of the human's `mood.xml`, or a
           shared file under `assets/config/`. Recommended: the human's `mood.xml`.
           Settled (2026-12-05, the owner may overrule): an `<Episodes>` element in the human's `mood.xml`, read into
           `MoodConfig`, which is one config as mood is one creature's.
        3. The cooldown's length, "a few hours": recommended 4 game hours from the end of the episode.
           Settled (2026-12-11, the owner): per behavior, "depends on the episode type. they should all have a
           duration", with values "based on how long that behavior would last in the real world". Each `<lowMood>` gives
           `cooldownHours`, required and above 0, started when its episode ends by any path, and it holds off his next
           episode, whichever behavior that would be (his choice, "His next episode"); the colony-wide cooldown is
           deleted. Every behavior has a duration and an end: a `<lowMood>` takes at least one `<ends>` row, and its
           chain's end ends it in any case, so no episode runs without end. He confirmed "Yes, both": each behavior has
           its own duration and its own cooldown.
        4. How personality slides the curve: recommended Sanity 0 to 20 maps to +10 to -10 points (10 is no shift),
           Volatile adds +5, the sum held within 10 either way; or Volatile alone a full +10.
           Settled (2026-12-11, the owner): Sanity up to 10 points either way, Volatile +5, the total within 10, which is
           what `<Shift>` in the human's `mood.xml` holds.
        5. Affinity at creation and its drift. The rule is the design's: every affinity starts at 1.0, shifted at creation
           by attributes and traits (low Civility raises the confrontational behaviors, high Social Need venting, low Work
           Ethic dawdling); the design gives neither the shifts' sizes nor the drift's rate. Proposed change to the design,
           the owner deciding: the tables already weigh those attributes (low Civility x2, low Social Need x2), so a shift
           counts them twice; drop the shift, every affinity starting at exactly 1.0. If he keeps the design's rule, the
           shifts' sizes are his to give. Either way, proposed drift: the affinities not picked move back toward 1.0 by
           0.01 a game hour, so a learned rise of 1.0 fades over about four quiet days.
           Settled (2026-12-11, the owner): "its supposed to be a starting shift that lasts, its a default baseline for
           that colonist. this baseline will exist as long as the attribute or trait does on the colonist. in the
           future we'll have behavior for adding/removing attributes/traits." An attribute shifts up to +0.5, scaling
           with its level (none at the middle of its range, +0.5 at the extreme), a trait a fixed +0.5 (question 29).
           The baseline is worked out from his attributes and traits whenever the affinity is read, never stamped, and
           drift returns to it. Built as `<affinity attribute from to add>` and `<affinity trait>` (stage 2 (c)).
        6. Hold it together's "x0.8 per consecutive hold" needs the engine to know which episodes are holds. Recommended: a
           term `in_a_row(behavior)`, the consecutive episodes that picked that behavior, with `per` taking it
           (`per="in_a_row(human/hold_it_together)"`), so no behavior is special in the engine; or a `holds="true"`
           attribute that marks the hold and keeps `holds_in_a_row`. A roll that misses does not break the run.
           Settled (2026-12-05, the owner may overrule): the generic `in_a_row(behavior)` term; a missed roll does not
           break the run.
        7. The relief thought's words: recommended `<relief amount="medium" thought="vented"/>`, the thought type giving the
           words and the feeling ("Vented to Rin", its subject the target) and the relief table its size and hours; or one
           shared "Felt better" thought for every behavior.
           Settled (2026-12-05, the owner may overrule): `<relief amount thought>`.
        8. How an episode is announced in the Log with what set it off: recommended a required `announce` thought on the
           `<lowMood>` (its subject the target, the mood cause recorded with it), so no behavior goes unannounced; or the
           chain's own first `<think>` by convention; or one engine thought for every episode.
           Settled (2026-12-05, the owner may overrule): a required `announce` thought on `<lowMood>`.
        9. Ends besides the chain finishing: the tables need a time cap ("or 6 h"), a condition ("mood recovers", "full"),
           and "an urgent need". Recommended `<ends hours="6"/>` and `<ends when="..."/>`, a row with one condition asked at
           each decision, with "an urgent need" an engine term (`any_need_urgent`); long behaviors as interruptable
           actions of that length where the time is the behavior.
           Settled (2026-12-05, the owner may overrule): `<ends hours>` and `<ends when>`, with an engine term for any
           urgent need.
        10. A label naming its target ("Arguing with Rin"): recommended `{target}` in a low-mood behavior's `label`,
            checked at load as work texts are.
            Settled (2026-12-05, the owner may overrule): `{target}` allowed in the label, checked at load.
        11. "Ramp: any" (Hold it together) has no form, since `rampFull` must be below `rampStart`: recommended leaving both
            out means full at every mood.
            Settled (2026-12-05, the owner may overrule): leaving both ramp attributes out means full at every mood.
        12. The behaviors whose effect needs a missing system (fist fight, smash item, vandalize structure, dirty hands in
            the food, walk into the unknown): ship them log-only, announced with their toasts while nothing happens in the
            world; or hold each to land with its system. Recommended: hold them; a crit toast for a fight nobody sees reads
            as a bug and puts inner life in text, not the world. Hold it together is the think-only behavior that proves
            the log-only path.
            Settled (2026-12-11, the owner): held, each landing with its system.
        13. Leave the colony before the walk to the edge and the unload: membership ends and he stays, wandering, as a
            stranger. Recommended: hold it to land with that work.
            Settled (2026-12-11, the owner): held, landing with its system.
        14. Hoard's stash, with no personal storage: recommended his own pack, "the stash is full" being the pack full.
            Settled (2026-12-11, the owner): his own pack.
        15. Refusing work and refusing food (states under the same epic, not rolled behaviors) are not on this ticket's
            Built line: recommended a ticket of their own after stage 2, which they read.
            Settled (2026-12-11, the coordinator's ruling): a ticket of their own.
        16. Vent and argue with no shared conversation: the target does not stop to listen. Recommended: one-sided in
            stage 4a, the target still getting its thought; a conversation both take part in as later work.
            Settled (2026-12-11, the owner): one-sided, in stage 3 (b).
        17. A target another colonist holds (a bed slept in, food claimed): the rule is the design's, the episode bumps a
            claim held on a lower rung, and bumping (a claimant list in the index, bumped claims marked on their holders'
            tasks, a bumped colonist dropping his task) is outside this plan. Proposed interim, the owner deciding: such a
            target is passed over as in any query, and bumping replaces that when it lands with its own work.
            Settled (2026-12-11, the owner): "Build bumping first". Bumping is its own ticket, and the shipped behaviors
            wait on it; no interim.
            Built (2026-12-11): bumping by rung, the `low_mood` rung marked, as stage 2's "Then bumping" entry says. The
            design's readings it settles: the bump comes where the chain takes its claims (its selection, a later leg),
            not at the roll's pick, and is final; a holder whose task has reached the target is never bumped, whether or
            not his action can be interrupted (wider than the design's "once its holder's action on that target has
            started"); only a use and a source share are bumped, the claims a target query's candidates carry, never a
            slot; whole holders are bumped, never shrunk; the bumped colonist's claims on the target go at once, and his
            next decision ends his task through the switch path. Three questions followed, settled by the owner:
            (a) Should a starving colonist, a threat, or the player's orders also take what another colonist is heading
            for? Settled (2026-12-11, the owner): "AI decisions should not "bump". not even starving. nor should player
            orders. its an extremely rare case.", with mood episodes the one exception: nothing else ever takes a target
            from a colonist, and the ladder marks `low_mood` alone. A later possibility, not a rule and not scheduled: "as
            a follow up, we might make player orders bump. but we don't have player orders in yet, so it would be
            sequenced after that".
            (b) May a colonist in a mood episode take the thing a colonist carrying out the player's order was walking
            to? Settled (2026-12-11, the owner): "yes, your order is cancelled, not delayed". Built so: the order ends
            with his task and is never resumed (`AnEpisodeTakingAnOrderedColonistsTargetCancelsTheOrder`).
            (c) Is the colonist who lost the target told? Settled (2026-12-11, the owner): "no, "bumped" is not a game
            concept to the player". No thought, no trace line, no toast; `Task::bumpedBy` is engine state only.
        18. Whether an episode a critical need interrupts counts: recommended affinity rises at the pick, and relief comes
            only from a finished chain.
            Settled (2026-12-11, the orchestrator's ruling, which the owner may change): an interrupted episode
            counts toward affinity and gives no relief.
        19. Argue's "target also low": no term reads another colonist's mood. Recommended a fact for a human candidate's
            mood (0 to 1), read as a term on `target`.
            Settled (2026-12-05, the owner may overrule): a fact for a human candidate's mood, read on `target`.

        20. What the player is told when he would take direct control of a colonist in an episode: the design gives no
            words. Built as the colonist's name over `<Refusal text>` in `<Episodes>`, "Needs a moment before taking
            orders"; the owner's words replace it.
            Settled (2026-12-11, the owner): "Needs a moment before taking orders", the text `<Episodes>` ships.
        21. Whether a colonist under direct control can have an episode. Built as no: the roll skips him (his mood is still
            recorded and his affinities drift); the alternative is an episode that takes him from the player.
            Settled (2026-12-11, the owner): "Yes, it takes him from you". He rolls as any other; a pick releases direct
            control by the player's own release, the player is told by the refusal's toast under his name, and the
            episode proceeds; while it is held, orders and taking control stay refused (stage 2 (c)).
        22. Mood's text and the settled forms: its Conditions list names `holds_in_a_row`, its Data example writes
            `<relief amount="medium"/>` with no thought, and it says five name sets close and that behaviors and mood causes
            are open, where `in_a_row(behavior)` (question 6), `<relief amount thought>` (question 7), and eight owned sets
            filled by the engine are built. Mood's edit is the owner's.
            Settled (2026-12-11): Mood is rewritten to the settled forms by its own change.
        23. A shift at creation drifts back to 1.0 as the design words it ("the others drift slowly back toward 1.0"), so a
            personality shift fades within about two game days at the drift rate of question 5. The alternative is drift
            toward each colonist's shifted value, so a shift is a lasting lean.
            Settled (2026-12-11, the owner, with question 5): drift returns to his baseline, a lasting lean that holds as
            long as its attribute or trait does.
        24. Which affinities drift. Rule (2026-12-05, the coordinator's, the owner may overrule): the behavior most recently
            picked holds its affinity; every other drifts back toward the start.
            Settled (2026-12-11, the orchestrator's ruling, which the owner may change): the last picked does not
            drift; every other drifts back toward his baseline.

        Every question is settled. A fact applied to a target whose kind cannot answer it is caught at load as stage 2
        (b) says.
        25. An episode its own `<ends hours>` or `<ends when>` ends. Settled by the design (2026-12-05): its relief, as a
            finished chain gives. Mood's tables give relief to behaviors that end on a timer or a condition: Wander off
            alone ends "3 h, or an urgent need" with small relief, Oversleep "4 h past rested" with small, Vandalize
            structure "one structure, or a short timer" with medium. Only an interruption gives none: a higher rung
            taking him, the chain failing, leaving the colony, or the start limit.
        26. A pick that waits past its hour behind a sleep or another action that cannot be interrupted: built as over,
            with the cooldown started (the coordinator's rule in stage 2 (b)). The alternative is the episode staying
            picked and starting when the action ends, orders and direct control refused the whole time.
            Settled (2026-12-11, the orchestrator's ruling, which the owner may change): a pick whose act has not begun
            within the hour is over (question 32).
        27. What a cooldown blocks. Settled (2026-12-11, the owner's choice, "His next episode"): after any behavior's
            episode ends, he rolls into no other episode while that behavior's cooldown runs; the length is the
            behavior that just ran, and the cooldown is his alone.
        28. When a duration's clock starts. Settled (2026-12-11, the owner's choice, "When the act starts"): the walk to
            the target does not count. Built as `<ends hours>` counted from the act, the first action the chain starts
            outside a `have`'s fetch (stage 2 (c)). The load error for an `<effect>` chain with no such `<do>` beside
            `<ends hours>` is the builder's, following from it.
        29. The size of a trait's shift and the baseline's cap. Settled (2026-12-11, the owner's choice, "Fixed +0.5,
            capped together"): a trait adds a flat +0.5 to the behaviors that name it, attribute and trait shifts add, and
            a baseline never exceeds 1.5 (the start with 0.5). Both are data in `<Episodes>` `<Affinity>`
            (`traitShift`, `baselineMost`). Mood's "the behaviors it names" is read as the behaviors that name the trait:
            a behavior's `<affinity trait>` row (the orchestrator's ruling, which the owner may change).
        30. Arson, Hide someone's tool, and Soil someone's bed. Settled (2026-12-11, the owner): held back with the six
            of questions 12 and 13, landing with fire and ownership, nine held in all.
        31. The per-behavior durations and cooldowns in Mood's tables. Settled (2026-12-11, the owner): "Keep them". They
            are stage 3's values, each in its behavior's entry when it ships.
        32. What bounds an episode before its act. Settled (2026-12-11, the orchestrator's rulings, each following from
            the owner's "the walk doesn't count"; the owner may change them): the start limit of `<Episodes>` `<Start>`
            runs from the pick to the act, so an episode whose act has not begun within it is over, with no relief and
            the cooldown started, whatever held the act off (an action that cannot be interrupted, a walk that neither
            arrives nor fails); a walk that finds no way ends the episode at the decision its failure asks for, with no
            relief; `<ends when>` rows are asked only once the act has begun, as the hours are counted; and a `have`'s
            fetch is no part of the act.
        33. A behavior library wired again. Built (2026-12-11): an episode it cuts ends as interrupted and rests him for
            its behavior's cooldown (`LowMoodEpisode::cooldownHours`, taken at the pick); his roll's clock, his mood's
            record, and his cooldown stay; what he learned names the replaced library's behaviors by index and goes, so
            his affinities return to their baselines.
    - Stage 3 design (2026-12-12): the shipped behaviors and what the player sees, against main at 24103ad6, where the
      engine is whole and no `<lowMood>` ships. Each entry below is checked against the engine on main, row by row,
      against [Mood](../../design/game-systems/colonists/mood.md)'s tables; the forms the engine lacks are listed under
      "Engine work", each with the behavior that needs it.
      - The fifteen. Of Mood's 24, nine are held by the owner (questions 12, 13, and 30). Of the other fifteen:
        - Ship whole, every row answered: Oversleep, Spread gloom, Binge eat, Skip hygiene / go anywhere.
        - Ship with rows that wait on other systems (the row is written, reads Unknown, and does not apply; it takes
          effect when its system lands, with no change to the entry): Hold it together (a liked colonist near:
          relationships), Dawdle (overworked: workload), Wander off alone (crowded: crowding; a recent argument:
          relationship events), Vent to someone (likes the target: relationships), Snipe / insult (dislikes the target:
          relationships; crowded: crowding), Argue (dislikes the target: relationships), Eat the last of something
          (scarcity; the thought for whoever wanted it reaches those on their way to the food for a meal, and one who
          wants it by liking it waits on likes and desires),
          Hoard (scarcity), Scatter stockpile (scarcity), Relieve self on a station or doorway (a craft just
          interrupted: craft events; and its doorway half, which waits on doors being targets, since `door` is a kind
          with no capability and draws no candidates, so the station half ships alone). Each is still worth shipping:
          the rows that wait only lean the pick, and every requirement and end of the ten is answered. Relieve on a
          station ships by the owner's answer (question 1 below): its bio pile stays beside the station, since no work
          removes one and cleaning is later work; a bio pile has no collision, so it blocks neither the station's use
          nor walking.
        - Should wait after all: Abandon craft, on ticket 42 (interruptable crafts): `craft` is a fixed-duration action
          that cannot be interrupted, so the episode waits behind it for the start limit's hour and is over with no
          relief, and `mid_craft` is also true while he hauls inputs for a craft goal, where walking off from the
          station is not what he does.
        Fourteen ship.
      - Checks on every entry. The act is the first `<do>` outside a `have`'s fetch; an entry with `<ends hours>` has
        one. No `<ends when>` row can be true at the act's start: Dawdle's `mood >= 45` is false at any pick, since its
        ramp is 0 at 40 and above; Wander off alone's `any_need_urgent` would be true at the start for a colonist the
        roll catches with an urgent need, so the entry requires `not any_need_urgent`. No entry's every action can be
        already met at the start: an open-ended consume at its bound pays nothing and finishes at once, so Binge eat and
        Eat the last of something require `need(hunger) < 80`; a fixed-duration relief always runs, so Skip hygiene
        and Relieve on a station require a need to relieve (`need(bladder) < 80 or need(digestion) < 80`) rather than spawning a pile from
        nothing; Hoard and Scatter require room in his pack (`pack_room > 0`, Engine work), since an option whose take
        is zero is not offered, so the act would never begin and the start limit would end the episode an hour later,
        with his orders refused the whole hour. These requirements are the builder's, each following from a trap and not from
        a table cell. Vent and Argue are one-sided (question 16): no step touches the target but a `<think to="target">`,
        and the target's task is untouched. Hoard's stash is his own pack (question 14), and what he hoards is food
        (question 3 below): the take of stored food lands in his pack and no `<drop>` follows.
      - Shared forms. Every entry is one file, `assets/config/behaviors/human/<id>.xml`, included by the human
        (`<behavior id="human/vent"/>` in Human.xml). `announce` is the thought given at the pick (question 8, Engine
        work), `toast` the episode's toast level, `tendency` the Bio's name for an affinity of 2.0 or above (Engine
        work). "High" and "low" for an attribute are the thought files' lines, `>= 14` and `<= 6`. The cause multiplier
        is written where Mood names it (hunger, exhaustion) and, as the builder's reading of "matches the mood cause",
        on Eat the last of something (hunger) and Skip hygiene (bladder, digestion). The affinity rows are the four Mood's
        Affinity names, each +0.5 at the far end of its attribute (question 29); no trait names a shipped behavior.
        ```xml
        <!-- Withdrawal -->
        <behavior id="hold_it_together" label="Holding it together">
          <lowMood base="30" cooldownHours="1" announce="held_it_together" tendency="Bottles things up" toast="none">
            <weight when="attribute(sanity) >= 14" multiply="2"/>                 <!-- high Sanity x2 -->
            <weight when="observed" multiply="1.5"/>                               <!-- observed x1.5 -->
            <weight when="count_of(human/liked_colonist_near) > 0" multiply="1.5"/><!-- waits: relationships -->
            <weight per="in_a_row(human/hold_it_together)" multiply="0.8"/>        <!-- x0.8 per consecutive hold -->
            <effect chain="hold"/>
            <ends after="task"/>                                                   <!-- at once -->
            <relief amount="none"/>
          </lowMood>
          <chain id="hold"><think thought="bottled_up" to="self"/></chain>
          <query id="liked_colonist_near">
            <from kind="colonist"/><exclude fact="distance" above="5"/><exclude fact="opinion" below="0.3"/>
          </query>
        </behavior>

        <behavior id="dawdle" label="Dawdling">
          <lowMood rampStart="40" rampFull="30" base="10" cooldownHours="12" announce="dawdled"
                   tendency="Drags their feet" toast="none">
            <requires when="current_task(work)"/>                                  <!-- has a work task -->
            <weight when="hours_worked(24) > 10" multiply="2"/>                    <!-- overworked; waits: workload -->
            <weight when="need(recreation) &lt; 30" multiply="2"/>                 <!-- no recreation x2 -->
            <effect chain="dawdle"/>
            <ends after="task"/>
            <ends hours="6"/>                                                      <!-- 6 h -->
            <ends when="mood >= 45"/>                                              <!-- mood recovers -->
            <relief amount="none"/>
            <affinity attribute="work_ethic" from="10" to="0" add="0.5"/>          <!-- low Work Ethic -->
          </lowMood>
          <chain id="dawdle"><do action="dawdle"/></chain>
          <action id="dawdle" label="Dawdle" seconds="360" hands="any" interruptable="true"/>
        </behavior>

        <behavior id="wander_off" label="Wandering off alone">
          <lowMood rampStart="40" rampFull="30" base="8" cooldownHours="12" announce="wandered_off"
                   tendency="Wanders off" toast="none">
            <requires when="not any_need_urgent"/>                                 <!-- builder's: the end below -->
            <weight when="crowded" multiply="2"/>                                  <!-- waits: crowding -->
            <weight when="recent_event(self, argued, 24)" multiply="2"/>           <!-- waits: relationship events -->
            <weight when="attribute(social_need) &lt;= 6" multiply="2"/>           <!-- low Social Need x2 -->
            <effect chain="wander_off"/>
            <ends after="task"/>
            <ends hours="3"/>                                                      <!-- 3 h -->
            <ends when="any_need_urgent"/>                                         <!-- an urgent need -->
            <relief amount="small" thought="walked_it_off"/>
          </lowMood>
          <chain id="wander_off"><go query="somewhere_away"/><do action="linger"/></chain>
          <query id="somewhere_away" pick="weighted">
            <from place="around" minRadius="15" radius="30" count="8"/>
          </query>
          <action id="linger" label="Linger" seconds="180" hands="any" interruptable="true"/>
        </behavior>

        <behavior id="oversleep" label="Sleeping in">
          <lowMood rampStart="40" rampFull="30" base="8" cooldownHours="24" announce="stayed_in_bed"
                   tendency="Sleeps in" toast="none">
            <target query="sleep_spot"/>                                           <!-- a sleep spot -->
            <weight when="need(energy) &lt; 30" multiply="2"/>                     <!-- low energy x2 -->
            <weight when="is_night" multiply="1.5"/>                               <!-- night x1.5 -->
            <weight when="mood_cause is energy" multiply="2"/>                     <!-- exhausted is the cause x2 -->
            <effect chain="oversleep"/>
            <ends after="task"/>                                                   <!-- 4 h past rested: the chain -->
            <relief amount="small" thought="slept_it_off"/>
          </lowMood>
          <chain id="oversleep">
            <go to="target"/>
            <do action="human/sleep" claims="use"><ends on="target_gone"/></do>
            <do action="lie_in"/>
          </chain>
          <query id="sleep_spot" pick="weighted">
            <from capability="sleepable"/><from place="here"/>
            <prefer fact="is_place"/><weigh fact="sleep_quality" by="100"/><weigh fact="distance" by="-1"/>
          </query>
          <action id="lie_in" label="Lie in" seconds="240" hands="any" interruptable="true" asleep="true"/>
        </behavior>

        <!-- Social: one-sided, the target keeps doing what he was doing -->
        <behavior id="vent" label="Venting to {target}">
          <lowMood rampStart="40" rampFull="30" base="6" cooldownHours="6" announce="needed_to_vent"
                   tendency="Vents" toast="warn">
            <target query="who_to_vent_to"/>                                       <!-- colonist within 5 m -->
            <weight when="likes(target)" multiply="3"/>                            <!-- waits: relationships -->
            <weight when="attribute(social_need) >= 14" multiply="2"/>             <!-- high Social Need x2 -->
            <effect chain="vent"/>
            <ends after="task"/>                                                   <!-- he has said his piece; 10 min -->
            <relief amount="medium" thought="got_it_off_my_chest"/>
            <affinity attribute="social_need" from="10" to="20" add="0.5"/>        <!-- high Social Need -->
          </lowMood>
          <chain id="vent">
            <go to="target"/>
            <do action="vent"><ends on="target_left"/></do>
            <think thought="got_an_earful" to="target"/>                           <!-- small drain on the listener -->
          </chain>
          <query id="who_to_vent_to" pick="weighted">
            <from kind="colonist"/><exclude fact="distance" above="5"/>
            <weigh fact="distance" by="-0.2"/><weigh fact="opinion" by="5"/><weigh fact="mood_source" by="3"/>
          </query>
          <action id="vent" label="Vent" seconds="10" hands="any" interruptable="true"/>
        </behavior>

        <behavior id="snipe" label="Sniping at {target}">
          <lowMood rampStart="40" rampFull="30" base="6" cooldownHours="3" announce="snapped_at"
                   tendency="Snipes" toast="warn">
            <target query="who_to_snipe_at"/>                                      <!-- colonist within 5 m -->
            <weight when="dislikes(target)" multiply="3"/>                         <!-- waits: relationships -->
            <weight when="crowded" multiply="1.5"/>                                <!-- waits: crowding -->
            <weight when="attribute(civility) &lt;= 6" multiply="2"/>              <!-- low Civility x2 -->
            <effect chain="snipe"/>
            <ends after="task"/>                                                   <!-- exchange finishes; 2 min -->
            <relief amount="none"/>
            <affinity attribute="civility" from="10" to="0" add="0.5"/>
          </lowMood>
          <chain id="snipe">
            <go to="target"/>
            <do action="snipe"/>
            <think thought="sniped_at" to="target"/>
          </chain>
          <query id="who_to_snipe_at" pick="weighted">                             <!-- queries-and-chains' -->
            <from kind="colonist"/><exclude fact="distance" above="5"/>
            <weigh fact="distance" by="-0.2"/><weigh fact="opinion" by="-5"/><weigh fact="mood_source" by="-6"/>
          </query>
          <action id="snipe" label="Snipe" seconds="2" hands="any" interruptable="true"/>
        </behavior>

        <behavior id="argue" label="Arguing with {target}">
          <lowMood rampStart="25" rampFull="15" base="8" cooldownHours="12" announce="picked_an_argument"
                   tendency="Argues" toast="warn">
            <target query="who_to_argue_with"/>                                    <!-- colonist within 5 m -->
            <weight when="dislikes(target)" multiply="3"/>                         <!-- waits: relationships -->
            <weight when="human_mood(target) &lt; 0.3" multiply="2"/>             <!-- target also low x2 -->
            <effect chain="argue"/>
            <ends after="task"/>                                                   <!-- said his piece, or target leaves -->
            <relief amount="small" thought="said_my_piece"/>
            <affinity attribute="civility" from="10" to="0" add="0.5"/>
          </lowMood>
          <chain id="argue">
            <go to="target"/>
            <do action="argue"><ends on="target_left"/></do>                       <!-- out of earshot -->
            <think thought="argued_at" to="target"/>
          </chain>
          <query id="who_to_argue_with" pick="weighted">
            <from kind="colonist"/><exclude fact="distance" above="5"/>
            <weigh fact="distance" by="-0.2"/><weigh fact="opinion" by="-5"/><weigh fact="mood_source" by="-6"/>
          </query>
          <action id="argue" label="Argue" seconds="15" hands="any" interruptable="true"/>
        </behavior>

        <behavior id="spread_gloom" label="Moping">
          <lowMood rampStart="25" rampFull="15" base="4" cooldownHours="6" announce="moped"
                   tendency="Mopes" toast="warn">
            <requires when="count_near(colonist, 5) >= 2"/>                        <!-- 2+ colonists nearby -->
            <weight when="colony_mood &lt; 30" multiply="2"/>                      <!-- low colony mood x2 -->
            <effect chain="mope"/>
            <ends after="task"/>
            <ends hours="1"/>                                                      <!-- 1 h -->
            <relief amount="none"/>
          </lowMood>
          <chain id="mope">
            <think thought="gloomy_company" to="witnesses"/>
            <do action="mope"/>
          </chain>
          <action id="mope" label="Mope" seconds="60" hands="any" interruptable="true"/>
        </behavior>

        <!-- Consumption -->
        <behavior id="binge_eat" label="Stress eating">
          <lowMood rampStart="40" rampFull="30" base="5" cooldownHours="12" announce="stress_ate"
                   tendency="Stress eats" toast="warn">
            <target query="food_to_binge"/>                                        <!-- food within 15 m -->
            <requires when="need(hunger) &lt; 80"/>                                <!-- builder's: room to eat -->
            <weight when="mood_cause is hunger" multiply="2"/>                     <!-- hunger is the cause x2 -->
            <weight when="trait(gourmand)" multiply="2"/>                          <!-- Gourmand x2 -->
            <effect chain="binge"/>
            <ends after="task"/>                                                   <!-- full, or food runs out -->
            <ends hours="1"/>                                                      <!-- 1 h -->
            <relief amount="small" thought="comfort_food"/>
          </lowMood>
          <chain id="binge">
            <go to="target"/>
            <do action="take" claims="use source_quantity" amount="full"/>
            <do action="binge"><ends on="held_gone"/></do>
          </chain>
          <query id="food_to_binge" pick="weighted">
            <from yields="edible"/><from pile="edible"/><from container="edible"/>
            <exclude fact="distance" above="15"/>
            <weigh fact="distance" by="-0.2"/><weigh fact="quality" by="3"/>
          </query>
          <action id="binge" label="Eat" hands="free" interruptable="true">
            <consume capability="edible" count="1" seconds="2" upTo="100" need="hunger"/>
          </action>
        </behavior>

        <behavior id="eat_the_last" label="Eating the last {target}">
          <lowMood rampStart="40" rampFull="30" base="3" cooldownHours="12" announce="ate_the_last"
                   tendency="Eats the last of everything" toast="warn">
            <target query="last_of_a_food"/>                                       <!-- a food type with 1 or 2 left -->
            <requires when="need(hunger) &lt; 80"/>                                <!-- builder's: room to eat -->
            <weight when="scarcity(food) is short" multiply="2"/>                  <!-- waits: scarcity -->
            <weight when="mood_cause is hunger" multiply="2"/>                     <!-- builder's: matches the cause -->
            <effect chain="eat_the_last"/>
            <ends after="task"/>                                                   <!-- eaten -->
            <ends hours="0.25"/>                                                   <!-- 15 min -->
            <relief amount="small" thought="had_the_last_of_it"/>
          </lowMood>
          <chain id="eat_the_last">
            <go to="target"/>
            <do action="withdraw" claims="source_quantity" amount="full"/>
            <do action="human/binge"><ends on="held_gone"/></do>
          </chain>
          <query id="last_of_a_food" pick="weighted">
            <from container="edible"/>
            <exclude fact="colony_stock" above="2"/><exclude fact="colony_stock" below="1"/>
            <exclude fact="distance" above="30"/><weigh fact="distance" by="-0.2"/>
          </query>
        </behavior>

        <behavior id="hoard" label="Hoarding food">
          <lowMood rampStart="25" rampFull="15" base="5" cooldownHours="24" announce="stashed_food"
                   tendency="Hoards" toast="warn">
            <target query="store_to_hoard_from"/>                                  <!-- storage within 15 m -->
            <requires when="pack_room > 0"/>                                       <!-- builder's: a take of zero fails -->
            <weight when="scarcity(food) is short" multiply="3"/>                  <!-- waits: scarcity -->
            <effect chain="hoard"/>
            <ends after="task"/>                                                   <!-- his pack is full -->
            <ends hours="1"/>                                                      <!-- 1 h -->
            <relief amount="small" thought="felt_prepared"/>
          </lowMood>
          <chain id="hoard">
            <go to="target"/>
            <do action="withdraw" claims="source_quantity" amount="pack"/>         <!-- into his own pack -->
          </chain>
          <query id="store_to_hoard_from" pick="weighted">
            <from container="edible"/><exclude fact="distance" above="15"/>
            <weigh fact="distance" by="-0.2"/><weigh fact="quality" by="3"/>
          </query>
        </behavior>

        <!-- Property -->
        <behavior id="scatter_stockpile" label="Making a mess of the stores">
          <lowMood rampStart="12" rampFull="3" base="5" cooldownHours="48" announce="trashed_the_stores"
                   tendency="Makes a mess" toast="warn">
            <target query="store_to_scatter"/>                                     <!-- storage within 10 m -->
            <requires when="pack_room > 0"/>
            <weight when="scarcity(food) is short" multiply="0.5"/>                <!-- waits: scarcity -->
            <weight when="affinity(human/hoard) >= 2" multiply="2"/>               <!-- hoard affinity x2 -->
            <effect chain="scatter"/>
            <ends after="task"/>                                                   <!-- one stockpile -->
            <ends hours="0.5"/>                                                    <!-- 30 min -->
            <relief amount="medium" thought="let_off_steam"/>
          </lowMood>
          <chain id="scatter">
            <go to="target"/>
            <do action="withdraw" claims="source_quantity" amount="pack"/>
            <think thought="saw_the_stores_trashed" to="witnesses"/>
            <go query="somewhere_to_fling"/>
            <drop to="ground"/>
          </chain>
          <query id="store_to_scatter" pick="weighted">
            <from container="carryable"/><exclude fact="distance" above="10"/><weigh fact="distance" by="-0.2"/>
          </query>
          <query id="somewhere_to_fling" pick="weighted">
            <from place="around" minRadius="2" radius="6" count="6"/>
          </query>
        </behavior>

        <!-- Spite -->
        <behavior id="go_anywhere" label="Going wherever">
          <lowMood rampStart="40" rampFull="30" base="4" cooldownHours="6" announce="went_wherever"
                   tendency="Goes wherever" toast="none">
            <requires when="need(bladder) &lt; 80 or need(digestion) &lt; 80"/>   <!-- builder's: something to relieve -->
            <weight when="count_of(human/latrine_known) &lt; 1" multiply="2"/>     <!-- no latrine x2 -->
            <weight when="mood_cause is bladder or mood_cause is digestion" multiply="2"/>
            <effect chain="go_here"/>
            <ends after="task"/>                                                   <!-- done; 5 min -->
            <relief amount="none"/>
          </lowMood>
          <chain id="go_here"><do action="human/relieve_both"/></chain>
          <query id="latrine_known"><from capability="toilet"/></query>
        </behavior>

        <behavior id="relieve_on_station" label="Fouling the {target}">
          <lowMood rampStart="40" rampFull="30" base="3" cooldownHours="24" announce="fouled_a_station"
                   tendency="Leaves messes at work" toast="warn">
            <target query="station_to_foul"/>                                      <!-- station or door within 5 m -->
            <requires when="need(bladder) &lt; 80 or need(digestion) &lt; 80"/>   <!-- builder's: something to relieve -->
            <weight when="recent_event(self, craft_interrupted, 2)" multiply="2"/> <!-- waits: craft events -->
            <weight when="not observed" multiply="2"/>                             <!-- unobserved x2 -->
            <effect chain="foul_station"/>
            <ends after="task"/>                                                   <!-- done; 5 min -->
            <relief amount="small" thought="petty_revenge"/>
          </lowMood>
          <chain id="foul_station"><go to="target"/><do action="human/relieve_both"/></chain>
          <query id="station_to_foul" pick="weighted">                             <!-- doors join when they are targets -->
            <from kind="station"/><exclude fact="distance" above="5"/><weigh fact="distance" by="-0.2"/>
          </query>
        </behavior>
        ```
        What each entry needs that main lacks: the time-only actions (`dawdle`, `linger`, `lie_in`, `vent`, `snipe`,
        `argue`, `mope`), `announce`, `tendency`, and `toast` on `<lowMood>`, `{target}` in a label, the amounts `full`
        and `pack`, the term `pack_room`, the declared term `crowded`, and `<drop to="ground">`; each is under Engine
        work. `recent_event(self, argued, 24)` names an event of the open set nothing answers, so it reads Unknown and
        is logged once, as Mood says. `<from container="carryable">` is the builder's reading of "storage" for Scatter
        stockpile (every stored good is carryable); Hoard's is food alone (question 3). Vent's `target_left` end
        reads Mood's "he has said his piece" with a listener who walked out of earshot as the piece said, with its
        relief (the orchestrator's ruling, 2026-12-12). Relieve on a station's label names the station ("Fouling the
        Crafting Bench").
      - What the player sees. Every action shows the colonist standing still: `biped.motion.xml` has one clip, `walk`,
        and nothing picks a clip by action, so a sleeper, an eater, and a talker all stand. Missing for these behaviors:
        a sit or slump (Dawdle, Moping, Wander off alone's linger), lying down (Oversleep, and every sleep), facing the
        target with a talking gesture (Vent, Snipe, Argue), eating (Binge eat, Eat the last of something), and an
        armful flung down (Scatter stockpile); with them, an action naming its clip (`<action clip="sit">`). They are
        their own ticket and stage 3 does not wait on them: the card's label, the badge, and the marker say what he is
        doing. What exists: walking, the take actions (harvest, pickup, withdraw), `human/sleep`, `human/eat`, the
        relief actions with their bio pile, and `<drop/>`.

        | Behavior | In the world, step by step | Card and task line | Thoughts (to whom: label, feeling, mood) | Toast |
        |---|---|---|---|---|
        | Hold it together | nothing; his task goes on (Engine work) | unchanged | self: "Bottled up" x N, resigned, -2 each, 1 day | none |
        | Dawdle | stops where he is and stands for up to 6 h | "Dawdling" | announce only | none |
        | Wander off alone | walks 15 to 30 m off, stands there up to 3 h | "Wandering off alone" | self: "Walked it off", relieved, +3, 6 h | none |
        | Oversleep | walks to his bed or lies where he is, sleeps the night's 8 h, then 4 h more | "Sleeping in" | self: "Slept it off", relieved, +3, 6 h (and the sleep's own thoughts) | none |
        | Vent | walks to a colonist within 5 m, talks at him 10 min, less if he walks off | "Venting to Rin" | self: "Got it off my chest", relieved, +8, 12 h; Rin: "Got an earful from Mara", weary, -2, 6 h | warn |
        | Snipe | walks up to a colonist, 2 min, walks on | "Sniping at Rin" | Rin: "Sniped at by Mara", annoyed, -4, 12 h | warn |
        | Argue | walks up, 15 min, less if Rin walks off | "Arguing with Rin" | self: "Said my piece", smug, +3, 6 h; Rin: "Argued at by Mara", annoyed, -4, 12 h | warn |
        | Spread gloom | stands among the others for an hour | "Moping" | each colonist who sees him start: "Sat near a raincloud", uneasy, -2, 6 h | warn |
        | Binge eat | walks to food within 15 m, takes what fills him, eats it there to full | "Stress eating" | self: "Comfort food", content, +3, 6 h | warn |
        | Eat the last of something | walks to the storage container with the last one or two, eats them there | "Eating the last Berries" | self: "Had the last of it", smug, +3, 6 h | warn |
        | Hoard | walks to a storage container within 15 m, fills his pack with its food | "Hoarding food" | self: "Felt prepared", relieved, +3, 6 h | warn |
        | Scatter stockpile | takes a packful from a storage container within 10 m, walks a few metres, drops it in a pile | "Making a mess of the stores" | self: "Let off steam", relieved, +8, 12 h; each who sees: "Watched Mara trash the stores", annoyed, -4, 12 h | warn |
        | Skip hygiene / go anywhere | relieves himself where he stands, leaving a bio pile | "Going wherever" | announce only | none |
        | Relieve on a station | walks to a station within 5 m, relieves himself at its foot, leaving a bio pile that stays | "Fouling the Crafting Bench" | self: "Petty revenge", smug, +3, 6 h | warn |

        A relief's mood and hours are the relief table's (`<Relief>` in `mood.xml`); the feeling's `mood` is written to
        match. Every announce thought is `importance="major"` with no mood effect, so the Log's Notable view shows it,
        save Hold it together's, which is trivial since the bottled-up stack already shows. The announce, target, and
        witness thoughts, in `assets/config/thoughts/mood.xml`, in the thought files' form:
        ```xml
        <thought id="dawdled" label="Dragged my feet" importance="major">
          <feeling is="bored"/>
          <line>I'll get to it. Eventually.</line>
          <line>This can wait. Everything can wait.</line>
        </thought>
        <thought id="got_an_earful" label="Got an earful from {subject}" importance="normal">
          <feeling is="weary" mood="-2" hours="6"/>
          <line>{subject} sure had a lot to say.</line>
          <line>I nodded for ten minutes straight.</line>
        </thought>
        ```
        | Thought | Label | Feeling | Lines |
        |---|---|---|---|
        | `held_it_together` (trivial) | Kept it together | resigned | "Deep breaths. Count to ten." |
        | `wandered_off` | Wandered off alone | weary | "I just need some air." "Don't follow me." |
        | `stayed_in_bed` | Stayed in bed | weary | "Five more minutes. Or hours." "The blanket understands me." |
        | `needed_to_vent` | Vented to {subject} | annoyed | "Can I tell you something? It's long." |
        | `snapped_at` | Snapped at {subject} | annoyed | "Oh, so that's how we fold blankets?" |
        | `picked_an_argument` | Argued with {subject} | furious | "And ANOTHER thing." |
        | `moped` | Moped | miserable | "What's even the point of soup." |
        | `stress_ate` | Stress ate | desperate | "Regret later. Snacks first." |
        | `ate_the_last` | Ate the last {subject} | smug | "Nobody was saving it. Probably." |
        | `stashed_food` | Stashed food away | uneasy | "Mine. For emergencies. Like this one." |
        | `trashed_the_stores` | Trashed the stores | furious | "Oops. All of it." |
        | `went_wherever` | Went wherever | resigned | "Latrines are a social construct." |
        | `fouled_a_station` | Left a present by the {subject} | smug | "Let's see them craft around THAT." |
        | `petty_revenge` (relief) | Petty revenge | smug | "Small. Petty. Deeply satisfying." |
        | `walked_it_off` (relief) | Walked it off | relieved | "Okay. Better. Mostly." |
        | `slept_it_off` (relief) | Slept it off | relieved | "I feel almost human." |
        | `got_it_off_my_chest` (relief) | Got it off my chest | relieved | "{subject} is a good listener." |
        | `said_my_piece` (relief) | Said my piece | smug | "That needed saying." |
        | `comfort_food` (relief) | Comfort food | content | "That helped. Don't judge me." |
        | `had_the_last_of_it` (relief) | Had the last of it | smug | "Finders keepers." |
        | `felt_prepared` (relief) | Felt prepared | relieved | "Nobody's starving me." |
        | `let_off_steam` (relief) | Let off steam | relieved | "That felt better than it should." |
        | `sniped_at` (target) | Sniped at by {subject} | annoyed, -4, 12 h | "What did I ever do to {subject}?" |
        | `argued_at` (target) | Argued at by {subject} | annoyed, -4, 12 h; furious, -6, 12 h, when `attribute(civility) <= 6` | "{subject} yelled at me. Rude."; furious: "Fine. I have words for {subject} too." "Oh, I'll remember this, {subject}." |
        | `gloomy_company` (witnesses) | Sat near a raincloud | uneasy, -2, 6 h | "{subject} is a whole raincloud." |
        | `saw_the_stores_trashed` (witnesses) | Watched {subject} trash the stores | annoyed, -4, 12 h | "Who's picking all that up? Not me." |

        Every number in these thoughts is data the owner may change; the sizes are set below the relief they answer,
        so a one-sided snipe costs the room less than an argue, and a vent's listener least.
      - The UI, by Mood's "Where it shows in the UI". Severity is the kit's green, orange, red; in stage 3 every
        episode is orange, since no shipped behavior is dangerous.
        | Surface | On main | Stage 3 adds | Needed for stage 3 |
        |---|---|---|---|
        | World view: the colonist | seen walking and standing | the behaviors above, standing (no poses) | yes, by the entries |
        | World view: marker | nothing above heads | a small orange marker above a colonist with an episode under way, drawn by world-view beside the colonist, none for Hold it together (it ends at once) | yes: the only sign in the world that a standing colonist is in a mood |
        | Roster card (`ColonistListItem`) | mood-tinted avatar, mood %, the activity meter reading the behavior's label (`lowMoodLabelOf`) | a `ui::Badge`, warning tone, reading "Low mood", beside the name while an episode is held; the label with its target ("Venting to Rin") | badge yes; the pulse on a band drop follows |
        | Info panel header (`EntityInfoView`) | the mood bar reads "34% Low"; the task line reads the label | the mood cause after the band, "34% Low · Hunger" (Mood's form); the label with its target | yes: the player can always see why |
        | Info panel Needs tab | needs bars only | the mood block with the top three contributors | follows; the dossier's Needs tab has the whole breakdown |
        | Log tab (`ThoughtLogList`, both) | thought blocks | the announce block, "Dragged my feet. Bored. Mood cause: Hunger", then the relief or the target's thoughts as ordinary blocks | yes |
        | Dossier header | Mood stat "34%" | the band after it, "34% Low" | follows (one line) |
        | Dossier Needs tab | the full breakdown, "Bottled up x3" | nothing; refusal rows belong to the refusal ticket | no |
        | Dossier Bio tab (`BioTabView`) | background and traits | a Tendencies divider over one line each for an affinity of 2.0 or above, read whole with the baseline: "Hoards · 4 times in the last 15 days" | its own PR, after question 2 |
        | Dossier Social tab | placeholder | nothing; waits on relationships | no |
        | Dossier Tasks tab | the rungs' options | the episode on the Low mood rung, by its label | comes with the episode option |
        | Toasts (`GameUI::pushNotification`) | the refusal toast "Needs a moment before taking orders" | an episode's toast at its level, the colonist's name over the label ("Mara" / "Venting to Rin"), pressing it selecting him and moving the camera; a warning when a colonist drops to Very low or Collapsing ("Mara" / "Very low") | yes |
        | Top bar alert count | critical toasts | nothing: it counts refusal states, a later ticket | no |
        | Colony overview | no such surface | average mood, colonists per band, the commonest mood cause | follows, a surface of its own |
      - Engine work stage 3 still needs, each with the behavior that needs it:
        1. Time-only actions: an action with `seconds` and no effect row, which `FileReader` refuses ("has no effect"),
           so the test library pays a dummy `restore`. Dawdle, Wander off alone, Oversleep's lie-in, Vent, Snipe, Argue,
           and Spread gloom; no term or effect stands in. Small: the loader, `ActionSystem` finishing with no rows, one
           loader row.
        2. Think-only episodes without the switch: an episode whose chain has no `go` or `do` is given at the roll and
           ends there, his task untouched, since otherwise each hold takes him off his work (a haul's goods suspended, a
           sleep woken) for a thought. Hold it together. Small.
        3. No roll while asleep: the hourly look records his mood and drifts his affinities and rolls nothing while his
           action is an `asleep` one, so no episode wakes a sleeper to sulk. Every behavior, Oversleep first. Small.
        4. `announce` on `<lowMood>` (question 8), required: the thought given at the pick, its subject the target, the
           mood cause stamped on the held thought, and the Log block reading "Mood cause: Hunger" after its feeling.
           Every behavior. Medium: the loader, the stamp on `Thought`, `ThoughtLogModel`.
        5. `{target}` in a `<lowMood>` behavior's label (question 10): checked at load as work texts are, a mover read as
           his name, a thing or a storage container's item as its label. Vent, Snipe, Argue, Eat the last of something,
           Relieve on a station. Small.
        6. `toast="none|warn|crit"` and `tendency` on `<lowMood>`, both required, and the scene's toast at the act's
           start (not the pick, so a pick that never starts raises none). Every behavior. Small.
        7. The episode badge and the marker: the badge on the card and the marker in world-view, from
           `LowMoodEpisode`. Every visible behavior. Medium, most of it the marker.
        8. Take amounts `full` (what takes the need to full at the item's nutrition, at least one unit) and `pack`
           (what his pack has room for), beside `meal`. Binge eat and Eat the last of something; Hoard and Scatter
           stockpile. Small.
        9. The term `pack_room` (Number, the mass his pack can still take). Hoard, Scatter stockpile. Small.
        10. `<drop to="ground"/>`: sets down what the chain took as a pile where he stands, passing over the storage
            container within reach the drop path would choose. Scatter stockpile. Small.
        11. The term `crowded` declared in `vocabulary.xml` and unanswered, as the other waiting terms are. Wander off
            alone, Snipe. Data only.
        12. The dev verb `episode` (`/api/dev/episode?colonist=<id>&behavior=human/vent&target=<id>`, a target only for
            a behavior with one), starting it whatever its requirements, his roll, and his cooldown, and in
            `what=colonists` each colonist's `episode` (behavior, target, act begun) and
            `affinities` (whole, with the baseline). Testing every behavior. Small to medium.
        13. Tendency counts: `MoodTendencies` counts each behavior's picks in the last 15 days for the Bio line.
            The Bio's tendencies. Small.
        Not needed by stage 3: hours counted after a condition (Oversleep's "4 h past rested" is its chain, a full sleep
        then a 4 h lie-in, with no `<ends hours>`; the form waits for Walk into the unknown's "1 day, or lost"), and the
        fact cache for one drawn candidate (Argue reads one fact on its target, `human_mood`, once a roll; the cache
        lands with the first behavior that reads two).
        The two edge cases recorded for stage 3:
        - A walk that finds no way, even a passing one (a target colonist stepping where the mesh is not built),
          ends the episode as interrupted: no relief, his affinity risen, its cooldown started. Kept (the builder's):
          the walking behaviors that meet it most, Vent, Snipe, and Argue, have short cooldowns, and a retry would hold
          off his orders longer for a mood the player cannot see.
        - Mood's episode cycle, step 3, says the episode "bumps another colonist's claim". Proposed sentence, in game
          terms, for the owner's edit of Mood: "It may take the thing it is for from another colonist who is only on
          his way to it, and that colonist does something else; nothing else in the game takes a thing someone is
          heading for."
      - The split into changes, each shippable alone, least risky visible change first:
        1. Mood's signals and the test hooks: engine work 1, 3, 4, 5, 6 (the forms), 11, and 12, the band-drop
           warning toast, and the mood cause in the info panel header. The player newly sees a warning when a colonist
           drops to Very low or Collapsing, and why his mood is low beside the band. No `<lowMood>` ships. Its
           scenario steps are 1 and 2 below; `/api/dev/episode` answers that no behavior is loaded.
           Built (2026-12-12), change 1: an action with no effect row is time alone, lasting its `seconds` (a load error without
           them, or with `pays`), and the test library's dummy `restore` on its time-only actions deleted; no roll while
           his action is an `asleep` one (`Action::asleep`, which the `asleep` term reads too), his hourly look still
           recording his mood and drifting his affinities; `announce`, `toast` (`assets::ToastLevel`), and `tendency` on
           `<lowMood>`, each required, `announce` a thought type `checkEntryNames` checks, given at the pick
           (`AIDecisionSystem::beginEpisode`, the roll's and the dev verb's one path) about the drawn target with his mood
           cause stamped on it by its words (`CreateThoughtArgs::moodCause`, `Thought::moodCause` into
           `Thoughts::causeNames`, `moodCauseLabel`), the Log's block for it change 2's; `toast` read and stored, its
           raising at the act's start change 3's, with the first behaviors whose toast is not none; `{target}` in a label
           (`kLowMoodLabelPlaceholders`), only in a behavior with a `<target>` whose query draws no place, read by
           `lowMoodLabelText` on the card (`lowMoodLabelOf`) and the task line (`EvaluatedOption::lowMoodLabel`); the
           term `crowded` declared; the dev verb `episode` (`AIDecisionSystem::startEpisode`) and `episode` and
           `affinities` in `what=colonists` (`affinitiesOf`). What the player sees: `toast="warn"` on the Very low and
           Collapsing bands of the human's `mood.xml` (`MoodBand::toast`, `MoodSystem::setBandDropCallback`, once a drop,
           a colony member's only), the toast his name over the band, pressing it selecting him and moving the camera to
           him; and the info panel's header naming the mood cause on its own line under the mood bar's band ("34% Low",
           then "Mood cause: Hunger"; no line with no cause), since the bar's inline text could not hold a long cause
           ("Had an accident in public") beside the band at any interface size. Mood's Data example gained `announce="soiling_a_bed" toast="warn" tendency="Soils beds"`.
           Scenario 32 holds the steps change 1 makes checkable.
           The orchestrator's rulings on its review (2026-12-12, the owner may change them): after a band toast for a
           colonist, no band toast for him for `<Bands quietGameHours>` (6) unless he drops to a worse band than the
           one announced, so one hovering at a band's edge is told once (`Mood::toastedBand`, `toastedAt`); the cause
           line shows only below Content, a content colonist's small worry being no cause; the cause stays on its own
           line (the owner holds the question of it beside the band); a merged or repeated announcement keeps the
           newest cause given, a repeat with none leaving the held one; the dev verb refuses a sleeper as the roll does;
           a label's `{target}` name is read at the pick and kept on the episode (`LowMoodEpisode::targetName`), so it
           holds for the episode whatever becomes of the target; "Soils beds" stands as the Data example's tendency.
        2. The quiet ones: Hold it together, Dawdle, Wander off alone, Oversleep, Skip hygiene, with engine work 2
           and 7 and the Log's announce block. The player newly sees a colonist in a bad mood stop work, walk off,
           sleep in, or relieve himself where he stands, each with the card badge, the marker, and a Log entry, and no
           toast. Nobody else is touched, which is why it goes first.
           Built (2026-12-12), change 2: the five entries as written above, each a file under
           `assets/config/behaviors/human/` the human includes, their announcements and reliefs in
           `assets/config/thoughts/mood.xml` with the table's words; Oversleep's `sleep_spot` excludes a distance above
           50 m, since a weighted draw needs a bound (the builder's, a bed farther off is passed for where he lies). Engine
           work 2: an episode whose chain is `<think>` steps alone (`onlyThinks`) is given at the pick, its thoughts given
           as the runner would (`ActionSystem::giveThoughts`), and ended there as run its course, with no decision asked
           and no control taken; the dev verb starts one on a sleeper, which it leaves asleep, and refuses a sleeper for
           any other. Engine work 7: the card's `sitka::Badge` "Low mood" in warning tone beside the name while an
           episode is held (`ColonistData::inEpisode`), the name row always the badge's height so nothing moves as it comes
           and goes, and the meter reading the label with no percent so "Wandering off alone" fits the card at every
           interface size; and the marker (`EpisodeMarkers`), a small orange disc over the
           head of each colony member holding an episode, drawn in the blocked markers' batched pass. The Log's block for
           an announcement ends with its cause, "Dragged my feet. Bored. Mood cause: Hunger" (`thoughtSummary`). The
           affinity drift stays 0.01 a game hour, change 5's to set. Tests: `LowMoodBehaviorsTest`, one flow per
           behavior on its shipped entry with the trap requirements; `EpisodeMarkersTest`; the Log block in
           `ThoughtLogModelTest`. Scenario 32 gains the steps that start each of the five.
           On its review (2026-12-12): Dawdle's end reads the term `roll_line`, his line as the roll slides it
           (`episodeShift`), not a fixed 45; Wander off's place excludes `on_shore`, so a stream he could wade is never
           where he lingers; the bed is his through the lie-in (a `<do>` holds the claims it names as it starts, since two
           steps naming one claim share it and the first lets it go); the relief thoughts carry no mood of their own, the
           relief table being their one source; an episode shows no progress on the card or the panel; the additions to
           Mood's cells are recorded in its addendum as the orchestrator's rulings. Accepted as they stand: an urgent need
           that comes on Wander off's walk ends it, with its relief, once the act begins, which is the design's end.
           Oversleep is "4 h past rested" by a new step form, the orchestrator's ruling (2026-12-12, the owner may
           change it): a `<do>` may carry `when`, asked once as the step is reached, false skipping the step (no action,
           its claims let go) and the chain going on (`DoStep::when`, `RowConditions::ofChainStep`, the runner's `do`
           branch); `do` alone takes it, and it names no `target` and reads no query engine. Oversleep sleeps until rested
           (`sleep_until_rested`, an open-ended restore at the night's rate) only while `need(energy) < 100`, then lies in
           4 h, so a rested colonist only lies in; no other shipped chain uses the form. His sleep is a sleep: "Slept on
           the ground" and "Slept in a bed" take a second `<source>` row on `human/sleep_until_rested` with the same
           conditions, so an oversleeper on the ground has the ground's thought once, and one who only lies in has
           neither; on the ground he sleeps until rested, longer than the ordinary night at its low quality, which is
           "past rested". A colonist's last roll's weights are kept on him (`MoodTendencies::lastRoll`) and shown in
           `what=colonists` as `lastRoll`, for tuning. The marker stays drawn over the
           world, a tree's canopy included: it is the "where is he" sign (the orchestrator's
           ruling, 2026-12-12). The tendency names "Drags their feet", "Wanders off",
           "Sleeps in", and "Goes wherever" are the builder's (only "Bottles things up" is the design's), to be shown to the
           owner with change 5, which shows tendencies.
        3. The one-sided social ones: Vent, Snipe, Argue, Spread gloom, with the episode toasts and `{target}` labels.
           The player newly sees colonists take a mood out on each other, the targets' thoughts, and warning toasts.
           Built (2026-12-12), change 3: the four entries as written above, each a file under
           `assets/config/behaviors/human/` the human includes, their announcements, reliefs, and the others' thoughts
           in `assets/config/thoughts/mood.xml` with the table's words ("I nodded for ten minutes straight." became "I
           just nodded. A lot.", since a vent may end sooner). Their target queries exclude a sleeper (the fact
           `sleeping`), and Vent's, Snipe's, and Argue's `go` ends on `target_asleep`, a new end event, so a target
           asleep by the time he arrives ends the chain unfinished. The toast (`ActionSystem::setEpisodeActCallback`, fired where
           `markEpisodeAct` stamps the act, once an episode; `AIDecisionSystem::episodeToastOf`, the level and the label
           with its target), the scene raising it with the band toast's `toastColonist`, so pressing it selects him and
           moves the camera to him, and a band toast's quiet hours never hold it back. A `go` to a creature arrives
           beside it (`ActionSystem::besideCreature`: within `kActionReachMeters` of its edge), since two colonists push
           each other apart and the walker never reached the other's own spot. Earshot: `<ends on="target_left"
           beyond="5"/>` (`ChainStep::leftBeyond`), the creature farther than that from him, where `target_left` alone
           is a move from where it stood, which a listener at work makes at his first step. A `think` gives to a target
           or a witness with a mood, whether or not he has had a thought before (with a thought record required, a
           colonist who had had none got nothing), and a sleeper witnesses nothing. `{subject}` in a thought type's label (`renderThoughtLabel`, the Log's blocks, the mood breakdown, and
           the cause line), "someone" for a subject with no name. Tests: `LowMoodBehaviorsTest`, a flow per behavior
           through the real roll, decision, chain runner, and action system with walking and collision registered, the
           roll's weights per behavior, two arguers at each other, the listener followed and the listener out of
           earshot, a target gone on the way; `ChainsTest.ADoEndsWhenItsCreatureTargetIsFartherThanItsBeyond`,
           `ChainsTest.AGoToACreatureEndsBesideIt`, `QueriesTest.SleepingReadsACreatureCandidateAsleep`, the label in
           `ThoughtLines.SubjectIsRenderedByNameAndALineNamingNoOneIsSkipped`, and three loader rows for `beyond`. The test
           wiring takes the shipped `<Kind>` declarations unless given others (`shippedKinds`), so a shipped fact on a
           colonist target loads in every suite that wires the shipped library. Scenario 32 gains the steps that start
           each of the four. The additions to Mood's cells are in its addendum as the orchestrator's rulings.
           On its review (2026-12-12, the orchestrator's rulings, the owner may change them, the numbers tunable):
           `card` on `<lowMood>`, required and naming no target (checked as a work entry's `card`), is what the roster
           card reads (`AIDecisionSystem::lowMoodCardOf`; "Venting", "Sniping", "Arguing", "Moping", and "Holding it
           in", "Dawdling", "Wandering off", "Sleeping in", "Going wherever" for the earlier five), since "Arguing with
           Rosalind" overran the card's meter at 100%; the info panel's task line, the toast, and the Log read the whole
           label, and `lowMoodLabelOf`, which only the card read, is deleted. "Argued at" is -4 for 12 h, and -6 for 12 h
           at Civility 6 or less (`<=`, as Snipe's row reads it), with lines of their own for the furious case, since -6 or
           -8 for a day was out of proportion to the arguer's +3 for 6 h. A target asleep on arrival ends it as one gone
           on the way (`target_asleep` on the `go`, asked as the walk begins too; a `do`'s `when` names no target, so
           it could not). A target that dies or is unloaded during the act ends the episode unfinished, no relief and no
           thought attempted (the runner, at each tick of a low-mood chain whose drawn creature is gone); one who walks
           out of earshot during it leaves him his relief and gets his thought. Spread gloom requires two awake
           colonists within 5 m (`count_of(human/awake_colonist_near) >= 2`, a query excluding `sleeping`) rather than
           any two; its witnesses are whoever sees him start, by sight, not capped. The dev view's list of thought types
           shows a `{subject}` label with "someone" (`thoughtTypeLabel`). Accepted as built: arrival beside a colonist
           is by straight-line distance, so it can be across a thin wall; a target who is himself in an episode, or
           under the player's direct control, can still be vented at, sniped at, or argued with.
           Open with the owner, in game terms: a vent or an argument cut short by the listener walking off pays the
           whole relief, though Bob said only part of his piece; and reliefs from different listeners add up (venting at
           Rin and then at Tom inside 12 hours gives +8 twice), since each names its own listener.
           Names to show the owner with change 5, which shows tendencies, beside Dawdle's, Wander off's, Oversleep's, and
           Go anywhere's: "Vents", "Snipes", "Argues", and "Mopes", the builder's. The design's example tendency "Picks
           fights" may suit Snipe or Argue better than its own name; his choice.
        4. Binge eat, Eat the last of something, Hoard, Scatter stockpile, and Relieve on a station, with engine work 8,
           9, and 10. The player newly sees food eaten and stores emptied or strewn by a low colonist, and a bio pile left
           at the foot of a station.
           Built (2026-12-12), change 4: the five entries as written above, each a file under
           `assets/config/behaviors/human/` the human includes, their announcements, reliefs, and the witnesses' thought
           in `assets/config/thoughts/mood.xml` with the table's words; the card texts "Stress eating", "Eating the last",
           "Hoarding food", "Making a mess", and "Fouling a station", and the tendency names, are the builder's. Engine
           work 8: the amounts `full` and `pack` (`StepAmount::Full`, `Pack`). A take to full is sized by the eating after
           it: the first open-ended `<consume>` of a later `do` in its chain (`assets::fillAfter`; a `full` with none is a
           load error), its need and its bound, at the item's nutrition, at least one unit (`ecs::mealUnits`); its take
           makes room to eat as a meal's does. A packful is what his pack has room for of the item
           (`ecs::pickupUnitsThatFit`). Both are sized where the episode draws its target
           (`AIDecisionSystem::lowMoodTargetRequest`, `queries::ClaimReading::mealShortfall` and `packOf`), so the share
           it claims of a pile or a storage container is what it takes, and sized again at the take
           (`ActionSystem::episodeTakeUnits`), bounded by that claim, its surplus released: hunger lost on the walk takes
           no more than he eats. A take that would lift nothing ends the chain before its act, so no toast and no relief,
           with the cooldown every ended episode leaves. Hoard's take names `every="edible"`: after each take it takes
           the next food the storage container holds, the best first (edible quality, then name), each sized to his pack
           and to what claims his rung may not bump leave (`ActionSystem::takeNextOfEvery`), and ends when his pack is
           full or no food is left. An episode that ends while he holds goods its chain would have dropped (a scatter cut
           short between the take and the fling) sets them down where he stands (`LowMoodEpisodes` `endEpisode`,
           `ActionSystem::dropOnGround`, which warns and keeps them when no drop callback is wired); a hoard keeps its
           food. Scatter stockpile's witness thought comes at the drop. `<relief wanted>` names a thought each colonist
           whose need claim on the target the episode bumped is given, about him, when it is over (Eat the last of
           something's "{subject} ate the last of it"); the bump records them (`LowMoodEpisode::wantedBy`). A low-mood
           behavior's take that runs inside a `run` or a `have` fetch chain is found there as at its top
           (`ChainOptions` `readTakeOnTarget`). Engine work 9: the term `pack_room`, the kilograms
           he can still carry. Engine work 10: `<drop to="ground"/>` (`DropStep::toGround`, `dropTaken`), the drop callback
           alone, no storage container within reach taking the goods. Binge's eating action is the human's eat made
           open-ended: a unit every 2 s to hunger 100, each restoring hunger and costing digestion as a meal does, so the
           design's `<consume>` row gains the two `<restore>` rows the eat has. A `<consume>` eats what it set out to eat
           while he holds it, and an eating after a chain's take sets out to eat what the take lifted
           (`ActionSystem::heldEdibleUnit(inventory, preferred)`), so a colonist with berries of his own who takes the last
           stew eats the stew, and `held_gone` watches it. This holds for ordinary eating too, and changes nothing there:
           the shipped fetch takes food only when he carries none, and eating from his pack is a chain with no take. A thought about a target drawn from a
           storage container is about the goods drawn from it, as the label names them ("Ate the last Berry"), not the
           storage container. An episode's withdraw is no pull: the minimum a storage container's rules keep holds back
           only work, so what limits a hoard or a scatter is his pack and what the storage container holds less what other
           colonists' claims on the same rung or higher hold. Scattered goods are loose piles, which the haulers stock
           back as any loose goods: hauling work the episode makes, as intended. Hoarded food is his provisions under the
           rule of [Provisions and equipment](../../technical/task-claims.md#provisions-and-equipment): he eats from it and no carry-in
           offers it. Also from the last review: `<ends on="target_asleep">` is a load error on any step but a `go`.
           Tests: `LowMoodBehaviorsTest`, a flow per behavior on its shipped entry through the real roll, the stock before
           and after, the toast at the act and not on the walk, the traps (full or nearly, three left, a full pack, an
           empty storage container, nothing to relieve), a binge whose hunger drifts on the walk, a hoard of a mixed
           storage container at the shipped masses past its minimum, hoards never hauled to another storage container,
           a scatter's pile hauled back, a scatter cut short before the fling, each taking behavior on a storage container
           emptied on the way, an eater on his way to the last two berries going for other food and told who took them,
           a hauler losing his share of a pile to a binge and planning again, and an ordinary eater on the shipped
           chains; the five's roll weights; a station with a bio pile in its strip still worked at
           (`AIDecisionUseAreaTest`); a drop to the ground beside a storage container within reach (`ChainsTest`);
           loader rows for `target_asleep`, `<drop to>`, the amounts, `every`, and `full` with no eating after it.
           Scenario 32 gains steps 64 to 78. Mood's addendum records each addition to its cells as the orchestrator's
           rulings, items 20 to 31, with the hunger weight on Eat the last of something removed.
        5. Tendencies in the Bio, with engine work 13 and the drift of question 2, `driftPerGameHour="0.002"` in
           `<Episodes>` `<Affinity>`.
           Built (2026-12-12), change 5: the drift 0.002 a game hour in the human's `mood.xml`, and beside it
           `tendencyAt="2"`, required, where a tendency begins (`EpisodeAffinity::tendencyAt`; above `baselineMost`, so
           a tendency is always learned, and below `most`, so an affinity can rise past it; the loader refuses a
           `tendencyAt` at or under `baselineMost` and a `most` at or under `tendencyAt`, each naming the attribute). Engine work 13: each
           learned record keeps when he picked its behavior in the last 15 days (`BehaviorAffinity::recentPicks`,
           `picksSince`, kept in `beginEpisode`, the roll's and the dev verb's one path); a pick drops out of the
           count 15 24-hour days after it (WOR-749 replaced the count by the calendar's 15-day season, Kevin
           2026-12-13). `affinitiesOf` reads each affinity's `tendency` name when the whole is at
           `tendencyAt` or above and its `recentPicks`, and `what=colonists` shows both on each affinity. The Bio
           tab (`BioTabView`) has a Tendencies divider under Traits, one row a tendency, strongest first: the name, and
           at the right "4 times in the last 15 days", "once in the last 15 days", or nothing with no pick in that time;
           "None" with none. The names are the `tendency` attributes the entries shipped with. Tests:
           `LowMoodTest.ATendencyIsNamedAtTwoAndCountsThePicksOfTheLastFifteenDays` (a pick dropping out at 15
           days included) and `LowMoodTest.AnAffinityOfExactlyTwoIsATendency`; the rows' wording and order in
           `ColonistDetailsModelTest`; the drift's 0.002 in
           `LowMoodTest.ThePickRisesByItsStepAndTheOthersDriftByTheHour` and
           `LowMoodTest.TheBaselineFollowsHisAttributesAndTraitsAndDriftReturnsToIt`; `tendencyAt` in
           `WorkConfigTest.MoodConfig_ShippedValuesArePinned` and three rows of
           `WorkConfigTest.MoodConfig_EpisodeMistakesNameTheElementAndAttribute`. Scenario 32 gains steps 109 to 119.
           Mood's addendum records the display's choices as the orchestrator's rulings 42 to 45, the tendency names
           among them.
        The order is the owner's to leave to the builder ("you choose", 2026-12-12), and stands as written. Each lands
        with the owner's sign-off (Design, 2026-12-05). Abandon craft follows ticket 42.
        Scenario steps, in a new `docs/testing/scenarios/32-low-mood.md` (Quick Start, `--background --no-settings`,
        paused; `ID` Bob's id, `RIN` another colonist's, standing within 5 m of Bob):
        1. Give Bob `bottled_up` 30 times and `accident_in_public` once, then run at 10x for 15 game hours: his
           mood eases down; at Very low a warning toast names him. (A need emptied to reach it would turn critical,
           and a critical need ends any episode.)
        2. Pause and click Bob's card: the header reads his band and "Bottled up" as the cause.
        3. `/api/dev/episode?colonist=ID&behavior=human/dawdle`: Bob stops; his card reads "Dawdling" with the "Low mood"
           badge, an orange marker shows over him, and no toast.
        4. LOG tab: a "Dragged my feet" block with "Mood cause: Bottled up".
        5. Right-click to order Bob somewhere: refused, "Needs a moment before taking orders" under his name.
        6. Skip 6 game hours (`/api/dev/time?skip=360`): the episode is over, the badge and marker gone.
        7. `/api/dev/episode?colonist=ID&behavior=human/vent&target=RIN`: Bob walks to Rin; card "Venting to Rin"; a
           warning toast; pressing it selects Bob and moves the camera to him.
        8. Rin keeps doing what he was doing; after 10 game minutes Rin's Log has "Got an earful from Bob" and Bob's
           "Got it off my chest".
        9. `/api/dev/episode?colonist=ID&behavior=human/hoard` beside a storage container holding food: Bob's pack
           fills from it; the storage container's count falls by what he carries.
        10. `/api/dev/episode?colonist=ID&behavior=human/scatter_stockpile`: a pile of goods lands a few metres from the
            storage container; colonists who saw it get "Watched Bob trash the stores".
        11. `what=colonists`: Bob's `affinities` list `human/scatter_stockpile` above its baseline by 0.15.
        12. Give Bob seven Snipe episodes at Rin, each run to its end: the dossier's Bio shows "Snipes · 7 times this
            season".
        13. `/api/ui/lint` on the card, the panel, and the dossier: `"count":0`.
        Unit tests: one flow test per shipped behavior running its chain to its relief on the shipped entry
        (`LowMoodBehaviorsTest`), the trap requirements among them (a full colonist not stress-eating, an urgent need
        keeping Wander off alone out, a full pack keeping Hoard out); loader rows of
        `EachEntryMistakeIsOneErrorNamingTheEntryElementAndAttribute` for `announce`, `toast`, `tendency`, `{target}`,
        the amounts, and `<drop to>`; a time-only action finishing; a think-only episode leaving his task as it was; no
        roll while asleep; the season count. No golden numbers.
      - Balance, with the shipped numbers (line 45, span 40, exponent 2, cap 30%, Mood's cooldowns and durations), for
        a colonist of middle Sanity working in a camp with another colonist within 5 m, seen by someone, food and a
        storage container within 15 m, hungry enough to eat, no food down to its last two, not mid-craft. A colonist
        rolls once a game hour at the curve's chance, and an episode blocks rolls for its act and its cooldown, so
        episodes a day are `24 / (1 / chance + mean hours blocked)`.
        | Mood | Chance an hour | Episodes a game day | Visible a day | Warning toasts a day | Picks, most likely first |
        |---|---|---|---|---|---|
        | 40 | 0.5% | 0.11 | 0 | 0 | Hold it together alone (every other ramp is 0 at 40) |
        | 30 | 4.2% | 0.75 | 0.38 | 0.14 | Hold 49%, Dawdle 11%, Wander off 9%, Oversleep 9%, Vent 7%, Snipe 7%, Binge 5%, Go anywhere 4% |
        | 20 | 11.7% | 1.39 | 0.76 | 0.33 | Hold 46%, Dawdle 10%, Wander off 8%, Oversleep 8%, Vent 6%, Snipe 6%, Binge 5%, Argue 4%, Go anywhere 4%, Hoard 3% |
        | 10 | 23.0% | 1.72 | 0.99 | 0.50 | Hold 42%, Dawdle 9%, Argue 8%, Wander off 8%, Oversleep 8%, Vent 6%, Snipe 6%, Binge 5%, Hoard 5%, Go anywhere 4%, Scatter 1% |
        Hold's x0.8 a consecutive hold lowers its share after a run, and a colonist alone loses the social picks
        (Hold near half of what is left, then Dawdle). Oversleep and Dawdle block longest (about 32 h and 18 h), so
        they set the pace at every mood. Moping needs a second colonist near and appears below 25 in a crowd.
        A station within 5 m adds Relieve on a station at a weight of 3 (6 unobserved) from mood 40 down, about 3% of
        the picks.
        The table checks the design's own numbers; it says nothing of how often a colony comes to be that low. A tester
        brings an episode on with the dev verb `episode`, whatever the colonist's mood, or lowers the mood itself with
        thoughts (`bottled_up` and `accident_in_public` through `/api/dev/thought`, then a run of game hours while mood
        eases 5 points an hour), never by emptying needs, since a critical need ends any episode.
        Tendencies, with the drift of 0.002 a game hour (question 2): a learned rise of 0.15 fades in 75 game hours, and
        an affinity at 2.05 returns to a baseline of 1.0 in about 22 game days. At mood 10, Hold it together, the likeliest
        pick, comes about every 33 hours and nets about +0.11 a pick after drift, so it is named ("Bottles things up")
        after about two weeks that low. A rarer pick is named only when it comes close together: a baseline raised by
        an attribute (a low Work Ethic's Dawdle, a high Social Need's Vent), or a situation that keeps favouring it (an
        exhausted colonist's Oversleep at night, x3 with its cause and the hour). The dev verb names any of them in a
        few episodes (1.0 to 2.05 in seven).
      - Questions for the owner (2026-12-12), asked in game terms, and how they settled:
        1. A colonist in a foul mood relieves himself beside the workbench out of spite, and no job cleans it up.
           Settled (2026-12-12, the owner): "ship it, cleaning can come later". Relieve on a station ships, its station
           half; its doorway half waits on doors being targets.
        2. How fast an affinity drifts back to its baseline, so how long a tendency lasts once earned. Settled
           (2026-12-12, the owner: "pick a number we can tune it later"; the number is the orchestrator's): 0.002 a game
           hour, so a tendency earned in a bad week or two clears over about three weeks of not doing it. Tunable data,
           `driftPerGameHour` in `<Episodes>` `<Affinity>`.
        3. What a hoarder takes. Settled (2026-12-12, the owner): "hoard food for now is fine". Hoard takes stored food
           into his own pack. He sees other kinds of hoarding later, stealing things of value among them, perhaps as a
           behavior of its own: "in the future we should have other types of hoarding. this could include stealing
           things of value. or maybe thats a different behavior but similar".
        4. The order of the five changes. Settled (2026-12-12, the owner): "you choose"; the order above stands.
        The orchestrator's rulings (2026-12-12, the owner may change them): poses and an action naming its animation
        clip are their own ticket, not stage 3's, the label, badge, and marker carrying it; the thirteen engine items
        stand, split across the changes as placed; a passing no-route ends an episode with no relief; Dawdle's "mood
        recovers" is his roll line, 45; Spread gloom's "nearby" is 5 m; Vent ends with its relief when the listener walks
        out of earshot.
        The rest is the builder's, marked in the entries above: the requirements that keep an episode from starting
        with nothing to do, Scatter's goods, the cause multiplier on Eat the last of something and Skip hygiene, the
        announce and thought texts, the tendency names, and the marker's single orange.
        Mood's own text follows these (2026-12-12): step 3 of the episode cycle in game terms, the Data example's
        `announce` (below), Hoard's food, Dawdle's line, Spread gloom's 5 m, Vent's end, the drift, and the owner's answers
        in its addendum. Its Data example is read and loaded by `BehaviorLoaderTest.TheMoodDesignsDataExampleLoads`, and
        `FileReader::lowMood` refuses an attribute it does not know, so the example gains `announce="soiling_a_bed"` in
        change 1, the change that teaches the loader `announce`; added before it, the test fails on main. The example
        then needs nothing more beside it: the test gives no thought names, so neither `got_even` nor the announce
        thought is checked against a thought type.
    - Bursts design (2026-12-12): Vent, Snipe, Argue, and Spread gloom in short bursts, against main at 543b99e4,
      where each ships as one long act (change 3 of the stage 3 split). Settled by the owner (2026-12-12): the model,
      the numbers, and the lines below are his approved design, and Mood carries them. Built by the changes at the
      end of this entry.
      - The owner's change (2026-12-12): "I would imagine that vent or these are short bursts. so like 10 insults in
        row, which gives the colonist time to travel/chase in between them. not one long event." His answers to the
        follow-ups: all four work this way, Spread gloom as "he mopes in bursts and follows people around"; a behavior
        is sized by a count of bursts and ends when he has delivered them all, or when its time limit runs out because
        he could not keep up, Mood's minutes (Vent 10, Argue 15, Spread gloom 1 h; Snipe's 2 stretched to 10, question
        1) becoming that limit; the
        colonist on the receiving end gets one thought an episode, which grows with the bursts that landed (one insult
        stings a little, ten sting more, up to the full amount), and his Log shows one entry, not ten; and the relief
        of the colonist in the episode is by bursts delivered: the whole relief only if every burst landed, half the
        bursts half the relief, none nothing, which replaces his earlier "Scale by time" for these four. Earlier
        answers still bind: one-sided (the other colonist keeps doing what he was doing), a cooldown per behavior,
        sleepers left alone, orders and direct control refused during an episode, no engine words in what the player
        reads, a little wry and never cruel, inner life shown in the world and not in text, numbers visible.
      - Time on screen. A game minute passes in one real second at normal speed (`kClockRate` is 60 game seconds a real
        second), and a colonist walks 2 m a game minute (`Movement::speed`). Vent's 10 minutes is ten seconds on screen,
        and a burst of a game minute is one second. So no burst is shorter than a quarter of a game minute, below which
        nothing reads; and a colonist walking away at the same pace is never caught. Bob catches up when the other
        stops (working, eating, at a station), which colonists do most of the day; one who keeps walking is the "could
        not keep up" the time limit ends.
      - What the player sees, per behavior, with Bob in the episode and Rin the other colonist. Before the first burst
        lands the panel's task line reads the label alone; from then on it reads the label and the bursts landed of
        the count ("Venting to Rin, 2 of 6"), so the number is visible. The card keeps its short text ("Venting")
        throughout. One toast an episode, as he starts the first burst, as on main; none per burst. The orange marker
        over his head flashes as each burst begins (question 5). Nothing about Rin changes but his mood and his Log.
        - Vent. Bob walks up beside Rin; the toast. A burst: Bob stands and talks for a game minute, and Rin carries on
          with what he was doing. Bob pauses a beat (a quarter minute) and starts the next. When Rin has moved on, Bob
          walks after him, the line unchanged, and starts the next burst as he comes beside him. Rin's Log holds one
          "Got an earful from Bob", its line the one Rin heard last and its sting growing with each burst. It ends at
          the sixth burst, with Bob's whole relief, or 10 minutes after the first burst began, with relief for what he
          got out. Rin asleep when Bob reaches him, or gone, ends it with what had landed, and so does anything else
          that stops Bob partway, a critical need among them: his relief is for the bursts he got out (question 2).
        - Snipe. As Vent, each burst one quick remark (a quarter minute) and a beat. Bob follows Rin about making them:
          ten in a row while Rin stands at his work, fewer as Rin walks off. Rin's one "Sniped at by Bob" grows. No
          relief for Bob, as on main.
        - Argue. As Vent, each burst a game minute of arguing, ten of them in 15 minutes. Rin's one "Argued at by Bob"
          grows, toward -4, or -6 for Rin at Civility 6 or less. Bob's relief by bursts delivered.
        - Spread gloom. No toast at the walk. Bob walks over to stand near the nearest awake colonist, mopes there five
          game minutes (the toast at the first spell), then walks to whoever is nearest then and mopes again, six
          spells in the hour, so he drifts round the camp from person to person. Each colonist who sees a spell begin
          holds one "Sat near a raincloud", growing with the spells he saw. No relief, as on main. With nobody awake
          within 15 m to walk to, it ends with what landed.
        Who Spread gloom follows (question 3): the nearest awake colonist each time. Bob walks to where that colonist
        stands as he sets off and mopes there, and whoever sees him gets the gloom, so it spreads through whoever is
        about; walking to where someone stands, not following him as he moves, keeps Bob from trailing a walker for the
        whole hour. The options not taken: one colonist shadowed for the hour, and no walking at all.
      - The numbers (the owner's, question 6). A burst lands when the thought it gives is given: Vent's, Snipe's, and Argue's to the
        one colonist, Spread gloom's to each who sees the spell begin. The receiver's sting and Bob's relief are the
        full amount times the bursts landed over the count, rounded to the nearest whole number (a half away from
        zero), each receiver's by the bursts he received. A sting is at least 1 once a burst has landed, since "one
        insult stings a little"; a relief that rounds to 0 gives no thought. The hours are the full hours, starting
        again at each burst that lands. Mood's full amounts are kept: no reason has come up to change them.

        | Behavior | Bursts | A burst | Beat between | Time limit, from the first burst | Receiver, at full | Bob's relief, at full |
        |---|---|---|---|---|---|---|
        | Vent | 6 | 1 game min of talking | 0.25 min | 10 min | "Got an earful", -2 for 6 h | +8 for 12 h |
        | Snipe | 10 | 0.25 min, one remark | 0.25 min | 10 min (Mood's 2 min stretched, question 1) | "Sniped at", -4 for 12 h | none |
        | Argue | 10 | 1 min of arguing | 0.25 min | 15 min | "Argued at", -4 for 12 h; -6 at Civility 6 or less | +3 for 6 h |
        | Spread gloom | 6 | 5 min of moping | the walk to the next colonist | 1 h | each who sees it: "Sat near a raincloud", -2 for 6 h | none |

        With every burst back to back (the other standing still), each with its pause, Vent takes 7.5 minutes of its
        10, Snipe 5 of 10, Argue 12.5 of 15, and Spread gloom 30 of its 60 plus its walks: room to chase, and a
        listener who keeps walking uses it up.

        | Bursts landed | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 |
        |---|---|---|---|---|---|---|---|---|---|---|
        | Vent, Rin's sting | -1 | -1 | -1 | -1 | -2 | -2 | | | | |
        | Vent, Bob's relief | +1 | +3 | +4 | +5 | +7 | +8 | | | | |
        | Snipe, Rin's sting | -1 | -1 | -1 | -2 | -2 | -2 | -3 | -3 | -4 | -4 |
        | Argue, Rin's sting | -1 | -1 | -1 | -2 | -2 | -2 | -3 | -3 | -4 | -4 |
        | Argue, Rin's sting at Civility 6 or less | -1 | -1 | -2 | -2 | -3 | -4 | -4 | -5 | -5 | -6 |
        | Argue, Bob's relief | none | +1 | +1 | +1 | +2 | +2 | +2 | +2 | +3 | +3 |
        | Spread gloom, each witness's sting (by the spells he saw) | -1 | -1 | -1 | -1 | -2 | -2 | | | | |

        Chasing and giving up. Earshot stays 5 m: Bob picks someone within 5 m, and a burst is said beside
        him, as on main. A burst the listener walks out of earshot of while Bob is saying it still lands ("he heard
        some of it", Mood's addendum, the orchestrator's 2026-12-12 ruling 14 as amended), and Bob follows him for the
        next; with a burst of a minute or less
        a walker gets 2 m off at most, so it comes up only when Rin is moved. Bob gives up on Rin only by the time
        limit: Vent's, Snipe's, and Argue's limits are short enough (ten to fifteen seconds on screen) that trailing a
        walker to the end of them reads as "could not keep up", not as stalking, and a second limit per chase would add
        a rule the player cannot see. All of an episode's bursts go to one colonist for Vent, Snipe, and Argue
        (question 4: he keeps after Rin to the end of his time and leaves Tom, standing near, alone); Spread gloom's go
        to whoever sees each spell. Every receiver's thought is his own, sized by the bursts he received.
        Relief and interruption (question 2). Relief always follows the bursts delivered, however the episode ended:
        all of them, his time running out, the receiver asleep, gone, or dead, or a critical need taking him partway.
        Bob stopped by hunger after five of Argue's ten has half his relief. The general rule stands for every other
        behavior: an interrupted episode that is not in bursts gives no relief (Mood, Ending and relief). The receiver
        keeps the sting for what he heard either way.
        A rule the builder adds, following from one thought an episode: a burst's thought never lowers the one the
        receiver holds about Bob (Rin still holding -4 from this morning's sniping is not cut to -1 by the first remark
        of the afternoon; he keeps -4, its hours starting again).
        Open with the owner, from stage 3: reliefs from different listeners add up, since each names its own listener.
        Vent's cooldown is 6 h and its relief lasts 12 h, so Bob venting at Rin and, 6 hours later, at Tom holds +8
        twice for the hours they overlap.
      - The lines. The rule is a movie, not a novel, so the smallest thing that reads: no words over his head (a
        remark of a quarter minute is a quarter of a second on screen) and no Log entry per burst. Each burst gives
        the receiver's thought again, and the thought's line is chosen again at each repeat, never the one he was given
        last (`ThoughtSystem::chooseLine`, `Thoughts::lastLines`), so Rin's one Log entry reads the last remark he
        heard and a player who keeps the panel open sees it change with each burst. The lines are the receiver's, in
        his own voice, reporting what Bob said: petty and human, about chores, food, and how someone does things; nothing about
        appearance, identity, or worth; no threats. The lines on main are kept among them. Approved by the owner
        (question 6):
        - Snipe, "Sniped at by {subject}" (annoyed): "{subject} says I hold a shovel like it owes me money."
          "Apparently I chew loudly. Thanks, {subject}." "{subject} asked if I planned to finish that this year." "{subject}
          says my knots are more of a suggestion." "{subject} timed my break. Out loud." "{subject} says I stack wood
          like it's a dare." "{subject} pointed out I missed a spot. Several spots." "{subject} asked who taught me to
          fold. Nobody, apparently." "{subject} sighed at my stew. A long sigh." "What did I ever do to {subject}?"
        - Argue, "Argued at by {subject}" (annoyed): "{subject} says it was my turn for water. It was not." "We went
          three rounds over who left the gate open." "{subject} has opinions about the woodpile. Many." "{subject}
          brought up the berries again." "Apparently I always do this. I don't. Mostly." "I said one thing. {subject}
          said eleven." "{subject} yelled at me. Rude."; furious: "Fine. I have words for {subject} too." "Oh, I'll
          remember this, {subject}." "Next time I'm getting the last word, {subject}." "{subject} does not get to be
          right about the woodpile."
        - Vent, "Got an earful from {subject}" (weary): "{subject} told me all about the soup. All of it." "Heard a lot
          about {subject}'s back." "{subject} has feelings about the rain. Loud ones." "I said \"mm\" eleven times.
          {subject} kept going." "{subject} needed someone to tell about the latrine. I was someone." "Apparently the
          whole week has been against {subject}." "{subject} sure had a lot to say." "I just nodded. A lot."
        - Spread gloom, "Sat near a raincloud" (uneasy): "{subject} is a whole raincloud." "{subject} sighed at a
          perfectly good sunset." "{subject} stood next to me and sighed. Then did it again." "Hard to whistle with
          {subject} moping right there." "{subject} asked what the point of soup is. I had no answer."
          "{subject} looked at my work like it was sad. It is, a bit." "{subject} drifted by like a slow, damp cloud."
        Beside the line, the Log block and the mood breakdown name the bursts heard, "Sniped at by Bob x4", as the
        bottled-up stack reads "Bottled up x3": one entry, its number visible. In the world, the marker over Bob's head
        flashes as each burst begins (question 5), so a burst reads even with Rin standing still.
      - Engine. What exists on main: a creature followed by a `go` and arrival beside it (`besideCreature`), the
        earshot end (`<ends on="target_left" beyond>`), `target_asleep` on a `go`, an episode ended when its creature
        target dies or is unloaded, the act stamp and its toast once an episode (`markEpisodeAct`), `<ends hours>`
        counted from the act, relief at the episode's end, the witnesses as those whose sight holds him, and a held
        thought given again with the same type and subject updated in place: its mood effect replaced (a caller may
        give its own, `CreateThoughtArgs::moodEffect`), its hours started again, its line chosen again, and no new Log
        entry (`ThoughtSystem::create`, the repeat path). What does not exist: any way to run steps more than once.
        The data rule (Queries and chains, Data rule) is a straight list of steps, each performed once, no loops, and
        `<run>` starts another chain once, nested at most `ChainProgress::kMaxDepth` (4) deep, a chain that runs
        itself a load error; so neither a `<repeat>` block nor a chain running itself is the form. The count belongs
        on the episode, as its hours do, and the chain stays one burst. The pieces:
        1. `<bursts count="N"/>` on `<lowMood>`: the effect chain is one burst, and the chain runner, reaching the end
           of a low-mood chain whose episode has landed fewer than N, starts it again from its first step with the
           same target, in the same update, so no decision comes between bursts (a critical need still takes him at
           his next decision, as from any step). The episode ends when N have landed, at the end of that run, or by
           its `<ends>` rows. Load checks: N at least 1; `<bursts>` with `<ends hours>` (the time limit) beside it; a
           chain with a `<think to="target">` or `<think to="witnesses">`, which is what lands. Small: the loader,
           `LowMoodEntry::bursts`, the restart where `runSteps` finishes a chain, loader rows.
        2. The bursts landed, on the episode: `LowMoodEpisode::landed` (the total) and the count per receiver (a short
           list of colonist and count, a spell of gloom adding one to each witness), counted where the runner gives a
           `think` to the target or the witnesses. Small.
        3. The thought that grows: in a bursts episode, the runner gives the receiver's thought with a share (his
           landed over the count), and `ThoughtSystem::create` sizes the feeling it chooses by it (a new
           `CreateThoughtArgs` field beside `moodEffect`), rounded as above, at least 1 for a sting; through the repeat
           path, so the held thought is raised in place, one Log entry, its hours started again, never lowered below
           what he holds; and the count heard kept on the thought for the Log's "x4", apart from a stack's count, which
           multiplies its mood. Medium: the create path, the runner's `giveThought`, the Log block and the breakdown's
           label, tests.
        4. Relief by bursts: `endEpisode` gives the relief table's mood times the share landed, rounded, none at 0, its
           hours whole, for a bursts behavior however it ended (question 2); `endEpisode`'s rule that only a run that
           ran its course gives relief stays for every behavior without `<bursts>`. Small.
        5. The time limit: `<ends hours>` counted from the act, as on main; Vent, Snipe, and Argue gain it (their
           ends on main are the chain alone). Data only.
        6. Spread gloom's walk to a colonist without following him: `<go query follow="false">`, the walk ending
           beside where the creature stood as it set off, where a `go` to a creature otherwise follows it. Small: the
           loader, `goTarget` and the follow in `runChain`, one chains test.
        7. The count on the panel's task line ("Venting to Rin, 2 of 6"), read from the episode beside its label.
           Small.
        8. The dev state view: `what=colonists` gives an episode's `bursts` (landed and count) and its receivers with
           their counts. The dev verb `episode` takes nothing new: it starts the episode, which runs its bursts.
           `lastRoll` is the roll's weights and is untouched. Small.
        9. A burst shown in the world (question 5): the marker over Bob's head flashing as each burst begins, drawn by
           `EpisodeMarkers` from the episode's landed count. Small.
        The act for the toast and the clock is the first burst's action (the first `<do>`), so the toast stays once an
        episode and the limit counts from the first burst; the beat is a time-only action after the `think`, so the
        last run's beat is spent before the episode ends. A listener asleep, dead, or unloaded mid-episode ends it at
        the next step the runner takes, as on main, with what had landed and Bob's relief for it (question 2); with
        one listener an episode there is no switch (question 4).
      - The four entries, with the numbers above (their `<lowMood>` heads, queries, weights, and affinity
        rows unchanged from main):
        ```xml
        <!-- human/vent -->
          <effect chain="vent"/>
          <bursts count="6"/>
          <ends after="task"/>
          <ends hours="0.1667"/>                                   <!-- 10 min from the first burst -->
          <relief amount="medium" thought="got_it_off_my_chest"/>
        <chain id="vent">
          <go to="target"><ends on="target_asleep"/></go>
          <do action="vent"><ends on="target_left" beyond="5"/></do>
          <think thought="got_an_earful" to="target"/>
          <do action="pause"/>
        </chain>
        <action id="vent" label="Vent" seconds="1" hands="any" interruptable="true"/>
        <action id="pause" label="Pause" seconds="0.25" hands="any" interruptable="true"/>

        <!-- human/snipe: the same chain with snipe, sniped_at, no earshot end on a quarter-minute remark -->
          <bursts count="10"/>
          <ends after="task"/>
          <ends hours="0.1667"/>                                   <!-- 10 min from the first remark -->
        <action id="snipe" label="Snipe" seconds="0.25" hands="any" interruptable="true"/>

        <!-- human/argue: the same chain with argue, argued_at -->
          <bursts count="10"/>
          <ends after="task"/>
          <ends hours="0.25"/>                                     <!-- 15 min -->
        <action id="argue" label="Argue" seconds="1" hands="any" interruptable="true"/>

        <!-- human/spread_gloom -->
          <effect chain="mope"/>
          <bursts count="6"/>
          <ends after="task"/>
          <ends hours="1"/>
          <relief amount="none"/>
        <chain id="mope">
          <go query="someone_to_mope_near" follow="false"/>
          <think thought="gloomy_company" to="witnesses"/>
          <do action="mope"/>
        </chain>
        <query id="someone_to_mope_near">                          <!-- the nearest awake colonist within 15 m -->
          <from kind="colonist"/>
          <exclude fact="distance" above="15"/>
          <exclude fact="sleeping"/>
          <weigh fact="distance" by="-1"/>
        </query>
        <action id="mope" label="Mope" seconds="5" hands="any" interruptable="true"/>
        ```
        Spread gloom keeps its requirement of two awake colonists within 5 m at the pick. The receivers' thoughts in
        `assets/config/thoughts/mood.xml` gain the lines above; their feelings, amounts, and hours are unchanged, since
        they are the full amounts.
      - Tests and the scenario. In `LowMoodBehaviors.test.cpp`, the four flows change:
        `VentWalksUpToAListenerWhoKeepsWorkingAndTalksAtHimTenMinutes` (one 10-minute act, "9.5 of his 10 minutes", and
        no thought before the end) becomes six bursts beside a listener at work, Rin's one thought growing -1 to -2
        with one Log entry and changing lines, Bob's +8 at the sixth; `VentFollowsAListenerAndEndsWhenHeWalksOutOfEarshot`
        (out of earshot ends the episode) becomes a burst landing as the listener walks off, Bob following him for the
        next, and the time limit ending a chase with the relief for what landed; its dead-listener case gives the
        relief for what landed (on main, none), its leaving-colony case unchanged; a critical need taking Bob after
        three of six gives +4; `SnipeIsAPettyRemarkAndAGoneTargetEndsItUnsaid` ("over at 2 minutes", Rin at -4 from
        the one remark) becomes ten remarks, Rin at -4 at the tenth, its gone and asleep cases unchanged (nothing
        landed, nothing given); `ArgueRunsFifteenMinutesAndTwoArguingAtEachOtherBothFinish` ("over at 15 minutes",
        "said my piece" +3 from a cut argument) becomes ten bursts with relief by count, two arguing at each other each
        finishing his own ten; `SpreadGloomMopesAnHourAndGloomsThoseWhoSeeHimStart` ("given as he starts, not again")
        becomes six spells, Bob walking to the nearest awake colonist, each witness's thought sized by the spells he
        saw. `TheRollWeighsTheSocialBehaviorsByBaseRampAndTheirRows` is unchanged. New: relief by count (three of six
        vented, +4); a sting rounded and at least 1; a held thought never lowered; the loader rows for `<bursts>`; a
        chain started again at its end (`ChainsTest`); `follow="false"`; the marker's flash in `EpisodeMarkersTest`. Scenario 32's steps 52 to 63 change with
        them: step 56 reads "Within 10 game minutes Bob has vented six times, pausing between; Rin's Log has one 'Got an
        earful from Bob x6. Weary. -2 mood, 6 hours', its line changing as each burst lands; the marker over Bob's
        head flashes at each; Bob's panel reads 'Venting to Rin, 6 of 6' and then his 'Got it off my chest. Relieved.
        +8 mood, 12 hours'"; step 57 ten remarks and Rin at -4 with x10; step 58 ten bursts, Clementine's sting by the
        bursts she heard; step 60 Bob walking from Rin to Clementine between spells, each with "Sat near a raincloud"
        sized by the spells they saw; step 63 Bob's relief for the bursts he got out before Clementine died; a new step
        releasing Rin mid-vent and walking him away, Bob following and the episode ending at 10 minutes with the relief
        for what landed.
      - The same form elsewhere, a note and no redesign: Scatter stockpile could be several armfuls flung, each a
        burst, its witnesses' thought growing; Fist fight, held, reads naturally as blows, each a burst. Binge eat and
        Hoard do not need it: eating runs to full and a withdrawal fills his pack in one action.
      - Mood's text follows the settled design, in [Mood](../../design/game-systems/colonists/mood.md), with this
        design's change: a Social paragraph on bursts (a count, a time that runs out, one colonist for Vent, Snipe, and
        Argue, the nearest each time for Spread gloom); the Social table's Duration, Ends, and Relief cells for the four
        (Snipe's 10 quick remarks within 10 minutes); a paragraph in Ending and relief (relief by bursts delivered
        however the episode ended, an interrupted episode not in bursts still giving none, the time from the first
        burst); a paragraph in How it spreads (one thought a receiver, growing, one Log entry with how many); the
        marker's flash in Where it shows in the UI, World view; and the addendum: the "Kevin, 2026-12-12, on the social
        behaviors" entry with his words and answers, and the orchestrator's 2026-12-12 rulings 4, 14, and 16 amended
        (out of earshot ends a burst, not the episode, and he follows for the next; a listener dying, gone, or asleep
        partway leaves Bob the relief for what he got out; gloom's witnesses those who see each spell start). The Data
        example's XML, which `BehaviorLoaderTest.TheMoodDesignsDataExampleLoads` loads, is unchanged: `<bursts>` is
        this design's, not built, and Mood names bursts in prose only.
      - The split into changes:
        1. The engine, on test library entries, no shipped behavior changes: pieces 1 to 4 and 6 to 8, with their
           tests. Nothing the player sees changes.
        2. The four entries in bursts, their lines, the tests above, scenario 32's steps, and piece 9, the marker's
           flash: the player sees the bursts.
      - Questions for the owner (2026-12-12), asked in game terms, and how they settled:
        1. Snipe's time, Mood's 2 minutes being two seconds on screen. Settled (the owner): 10 game minutes, ten quick
           remarks with a pause between each and time to follow Rin if he walks off.
        2. Bob stopped partway, five of his ten arguments out when hunger takes him. Settled (the owner): half his
           relief, for the five he got out. Relief always follows the bursts delivered, however the episode ended,
           and the receiver keeps the sting for what he heard. The rule that an interrupted episode gives no relief
           holds for every behavior not in bursts.
        3. Who Bob mopes at. Settled (the owner): he walks to whoever is nearest each time, mopes there, then to whoever
           is nearest next.
        4. One colonist or several, Rin out of reach and Tom standing near. Settled (the owner): one colonist for the
           whole episode for Vent, Snipe, and Argue; he keeps after Rin and leaves Tom alone.
        5. What shows a burst in the world. Settled (the owner): "yes", the marker over his head flashes with each
           burst.
        6. The numbers and the lines. Settled (the owner): "good", approved as written above: the bursts, their
           lengths, the quarter-minute pause, the time limits, the stings and reliefs growing evenly with the first
           burst stinging at least 1, and every line.
        Open, from stage 3: reliefs from different listeners adding up (Vent's 6-hour cooldown against its 12-hour
        relief), above under Relief and interruption.
      - Built (2026-12-12), change 1: the engine on test entries, pieces 1 to 4 and 6 to 9; no shipped behavior has
        `<bursts>`, so nothing the player sees changes; change 2 gives the four theirs. Piece 9, the marker's
        flash, moved into this change from change 2 by the orchestrator's brief; change 2 keeps the four entries, their
        lines, their tests, and scenario 32's steps.
        1. `LowMoodEntry::bursts`, read in `EntryBehaviorReading.cpp` (`<bursts count>`, a whole number from 1 to
           `kMostBursts`, 100, at most one row, an `<ends hours>` row beside it) and checked in `EntryResolution.cpp` (the effect chain, or a
           chain it runs, outside a fetch, has a `<think to="target">` or `to="witnesses"`). The restart is in
           `ActionSystem::runSteps` (`ChainRunner.cpp`): where the outermost chain finishes, an episode that has
           landed fewer than its count starts it again from its first step, in the same task and update.
        2. `LowMoodEpisode::landed` and `receivers` (`BurstReceiver`, `heardBy`, `hear`), counted in the runner's
           `think` step and `giveThought`, once a run (`run`, `runLanded`, `BurstReceiver::lastRun`), never under a
           fetch (`ActionSystem::inFetch`).
        3. `CreateThoughtArgs::burst` (`BurstShare`), `burstAmount` (`ThoughtSystem.h`), and the repeat path in
           `ThoughtSystem::create`; `Thought::burstsHeard` is what the Log's "x4" reads (`thoughtEventText`).
        4. `AIDecisionSystem::endEpisode` (`LowMoodEpisodes.cpp`) gives relief by `burstAmount` of the relief table's
           mood for a behavior in bursts, however the episode ended; the finished-run rule is unchanged for the rest.
        6. `GoStep::follow` (`follow="false"`, on any `go`), read in `EntryChainReading.cpp`; `runSteps` moves a
           walk's creature target to where it stands as the walk sets off, whether or not it follows (a burst's walk
           after its target moved), and `besideCreature` and `runChain` follow only a walk that follows. A `do`'s `<ends on="target_left">` after such a walk in the same chain is a load
           error: the place is what he acts at.
        7. The task line in `adaptColonistStatus` (`SelectionAdapter.cpp`).
        8. `serializeEpisodes` (`DevCommandHandler.cpp`) through `episodeBurstsJson` (`EpisodeJson.cpp`): `bursts`
           `{landed, count}` or null, and `receivers` `[{colonist, heard}]`; `docs/testing/README.md` names them.
        9. `EpisodeMarker::flashing` (`EpisodeMarkers.cpp`): drawn 1.6 times larger for `kBurstFlashRealSeconds`
           (0.4 real seconds) from the first frame that sees a new `LowMoodEpisode::burstBeganAt`, which
           `markEpisodeAct` stamps at each run's first action; `EpisodeMarkers::frame` keeps what each frame saw,
           one `EpisodeMarkers` held by the game scene.
        The builder's rulings, following from the design, and the orchestrator's on the PR's review:
        - The flash is from when each burst begins (its run's first action), not from the landed count piece 9 names:
          Vent's thought lands at its burst's end, so a flash on landing would come after the talking, not with it.
          It is timed in real seconds so it shows at every game speed and does not hold while paused.
        - A burst's repeat of a stacking thought type adds nothing to its stack; the Log's number is the bursts of
          the episode that gave the amount he holds, so a smaller share that leaves the amount leaves the number.
        - The sting's least of 1 holds for any burst's thought with a mood effect, a lift as well as a sting.
        - A run lands once however many of its steps give a thought and whatever they reach, and each receiver hears
          a run once; it counts a thought given to the target or to at least one witness, in the effect chain or a
          chain it runs, never a fetch's.
        - A run that starts no action, or lands on nobody, ends the chain rather than start again; an action starts
          at most once an update, so no two bursts share one, and the `<ends hours>` count from the first act.
        - `follow="false"` is allowed on any `go`, not only a query's, since Vent's chase is a `go to="target"` too.
        - The task line's count shows only while his task runs the episode's own chain and a burst has landed.
        Tests: the `<bursts>` and `follow` loader rows and `ABehaviorInBurstsAndAWalkThatDoesNotFollowLoad`
        (`BehaviorLoaderTest`); `ABurstsThoughtGrowsInPlaceAndIsNeverLowered` (`ThoughtSystemTest`); a walk that does
        not follow in `AGoWhoseTargetIsGoneEndsTheChainAndAGoFollowsACreature` (`ChainsTest`);
        `ABehaviorInBurstsRunsItsChainUntilItsCountHasLanded`, `AnEpisodeInBurstsGivesReliefForTheBurstsThatLanded`,
        `ABurstToWitnessesLandsOnceAndCountsEachReceiver`, `ARunLandsOnceAndEachReceiverHearsItOnce`,
        `BurstsLandAtMostOneAnUpdateAndARunWithNoActEndsTheChain`, `TheTimeLimitCountsFromTheFirstBurst`,
        `AnEpisodeInBurstsLeftOrEndedEarlyGivesReliefForWhatLanded`, `ABurstFollowsATargetWhoMovedAndLandsWhereSheStands`,
        `ABurstThatLandsOnNobodyEndsTheChain`, and a relief of no mood in
        `AFinishedEpisodeGivesItsReliefAndEndsTheBottledUpStack` (`LowMoodTest`);
        `BurstsHeardReadsTheShareOfTheAskersBurstsACandidateHasHad` (`QueriesTest`, replaced in change 2);
        `TheTaskLineCountsTheBurstsLanded` (`SelectionAdapterTest`); `TheMarkerFlashesAsABurstBegins`
        (`EpisodeMarkersTest`); `AnEpisodeInBurstsListsItsCountAndReceivers` (`EpisodeJson`); the bursts' "x4" in
        `AMergedEntryShowsItsCountAndDateRange` (`ThoughtLogModelTest`).
      - Built (2026-12-12), change 2: the four shipped entries in bursts, with the owner's later answer on who he goes
        to ([Mood](../../design/game-systems/colonists/mood.md), "Kevin, 2026-12-12, on who he goes to") in place of
        questions 3 and 4 above: before every burst he picks again, from the awake colonists within the behavior's
        range of where he stands.
        - `human/vent`, `human/snipe`, `human/argue`, and `human/spread_gloom` (`assets/config/behaviors/human/`):
          `<bursts>` 6, 10, 10, and 6; `<ends hours>` 0.1667, 0.1667, 0.25, and 1; acts of 1, 0.25, 1, and 5 game
          minutes. The chain of each is `<go query>` (the behavior's own `<target>` query, no `to`), the act, the
          thought, and for the first three the shared `pause` (`assets/config/actions/pausing.xml`, 0.25 game
          minutes); Spread gloom's go is `follow="false"` and its thought comes before the act, to whoever sees the
          spell begin. Each query excludes a sleeper and anyone past its range (30, 20, 30, and 30 m, measured
          where each stands) and weighs distance against `latest_target` (the first three), `went_to` (Spread
          gloom), and `gave_up_on`, as [Bursts](../../technical/queries-and-chains.md#bursts) tables; Vent keeps its mood_source
          weight, Snipe and Argue theirs. The opinion rows are out of all four: `opinion` has no answer, and the
          opinion rows wait on opinions between colonists. Spread gloom's requirement of two
          awake colonists within 5 m is gone: its `<target>` query takes its place.
        - The receivers' thoughts in `assets/config/thoughts/mood.xml`: every approved line as approved. The thought
          tuning's `maxLineLength` is 73 (from 48), the longest approved line with `{subject}` counted as 16.
          "Argued at by {subject}" is -4 for 12 h, -6 for 12 h at Civility 6 or less, as the design's numbers say.
        - The query facts `went_to`, `latest_target`, and `gave_up_on` (`Facts.h`, `QueryEvaluator.cpp`, declared in
          `Entries.h`) read `LowMoodEpisode::visited`, `latestVisited`, and `gaveUpOn` (`LowMood.h`); a burst's landing
          records its walk's creature (`LowMoodEpisode::visit`), which clears who he gave up on. A mover candidate's
          position is where it stands (`Position`), not its last sighting.
        - `ActionSystem::checkBurstWalk` (`ChainRunner.cpp`), once a game minute on a burst's walk: out of range, or in
          range without closing 1 m, draws again; nobody ends it. In range is the walked creature's live `Position`
          within the query's own distance exclusion (`rangeOf`), however many others are in range; the distance
          closed is measured to that live position too. A witnesses thought before the act that reaches nobody gives
          up on the creature (`LowMoodEpisode::unseenBy`) and runs the chain again at once; after three such in one
          update he stands where he is for a game minute (`unseenWaitUntil`), then draws afresh with `unseenBy`
          cleared, so an unseeing colonist in range costs a few draws a minute, not four every update. `restartBurstRun` sends a run whose creature died before
          landing back to its first step. The relief after bursts names the colonist who received most (the latest
          on a tie) when its words name `{subject}` (`mostHeard`, `LowMoodEpisodes.cpp`), and nobody otherwise; the
          shipped reliefs, "Got it off my chest" and "Said my piece", name nobody. `labelOf` is the one reading of a
          behavior's label for the option, the toast, and the rename.
        - Engine: `AIDecisionSystem::renameEpisodeTarget` (`LowMoodEpisodes.cpp`) and `ActionSystem::nameEpisodeTarget`
          (`ChainRunner.cpp`, called where a `go` sets off and where `requeryGo` redraws): a burst's walk drawn to
          another creature names him in the episode's label and the task line. `runChain` reads the creature the
          latest burst's walk was drawn to, not the pick's, for one who is gone. `resolveChainTarget`
          (`ChainOptions.cpp`) offers an episode's chain whose first `go` has no `to` at the target its pick drew, or
          the one the running burst walked to, asking no query of its own: a weighted query asked at each decision
          drew another colonist each time and started the chain over. The test wiring (`wireChains`) passes the
          memory config's sighting window as `GameScene` does.
        Rulings: the ranges, the leans, giving up on a walker, and the line limit are the orchestrator's rulings in
        Mood, starting values for the owner to confirm; Argue's Sam, who walks out of earshot mid-burst, is followed
        for the next burst rather than ending it; a colonist who leaves the colony is nobody for the next burst. The
        builder's: a walk is given up on when a game minute's walking has not closed 1 m, not when a minute passes
        without arriving, which would give up on anyone standing more than 2 m off; a colonist walks 2 m a game
        minute (`MovementTarget` speed 2 m a walking second, and a walking second is a game minute), so a straight
        walk to one standing still closes 2 m a minute. The odds Mood ruling 34 tables are with neither colonist the
        cause of his mood; a whole cause moves Vent's by 3 m and Snipe's and Argue's by 6 m, and the ruling tables
        the furthest that goes.
        Tests (`LowMoodBehaviorsTest`): `VentTalksAtAListenerInSixBurstsWhileHeKeepsWorking`,
        `VentFollowsAListenerAndTurnsOnAnotherWhenSheWalksOutOfRange`,
        `VentGivesUpOnAWalkerAndDrawsAgainWhenHisListenerLeavesOrDies`,
        `ABurstsWalkKeepsItsColonistWithTwentyOthersInRange`,
        `VentEndsWithReliefForWhatHeDeliveredWhenNobodyIsLeftInRange`, `SnipeIsTenPettyRemarksAndAGoneTargetEndsItUnsaid`,
        `ArgueIsTenBurstsAndTwoArguingAtEachOtherBothFinish`,
        `SpreadGloomMovesRoundTheColonistsAndGloomsThoseWhoSeeEachSpell`,
        `SpreadGloomGoesRoundEveryoneBeforeAnyoneHasAThird`, `SpreadGloomDrawsAgainAtOnceWhenNobodySeesASpellBegin`,
        `EachBurstIsDrawnWithinRangeNearerFirstLeaningAsTheBehaviorDoes` (the chances by the pick's own rule, with
        and without a whole cause of his mood, and each range's edges), and the lone, out-of-range, and moved-off colonists in
        `TheRollWeighsTheSocialBehaviorsByBaseRampAndTheirRows`; they load the shipped thoughts with the shipped
        thought tuning, so a line too long for the game fails them. `LowMoodTest`:
        `ABurstsReliefNamesWhoReceivedTheMostOfThemTheLatestOnATie`,
        `AnEpisodeItsHoursEndGivesReliefForTheBurstsThatLanded`. `QueriesTest`:
        `BurstFactsReadWhomHisBurstsWentToTheLatestAndWhomHeGaveUpOn`,
        `AColonistIsMeasuredWhereSheStandsNotWhereHeLastSawHer`. Scenario 32: the social steps are 50 to 67, the
        food and stores steps (64 to 94 before) are 68 to 98, and "Who he goes to", steps 99 to 107, has the chase,
        the switch, nobody in range, and the lone colonist.

### Phase 7

44. Delete the closed lists.
    - Built: nothing new.
    - Deleted: `TaskType`, `ActionType` with `Action::fromEntry`'s type parameter, `kActionTypeNames`, the
      factories, `FactoryAction` and the factory shape layer of `resolveActionEntries` (every entry's
      resolution stays), the claim holder's task type,
      `EvaluatedOption::taskType` and `needType`, the rest of `classifyTier`, `ConfigValidator`'s work
      checks, `assets/config/legacy/`. Tests asserting `ActionType::Chain` change here.
    - Left: the target variant on `Action`, as [Queries and chains](../../technical/queries-and-chains.md#retired) keeps it, with one
      struct per kind of thing a row acts on. It is no closed list of behaviors: an action row (`<take/>`, `<put/>`,
      `<work>`, `<craft/>`, `<install/>`) names no target, the chain's `do` supplies it when the action starts, and the
      variant holds what that one target-acting row reads, so a modder's data never extends it.
      - Done in the first change: `TaskType` with `Task::type`, `ActionType` with `Action::type`, `kActionTypeNames` and
        `actionTypeName`, `Action::fromEntry`'s type parameter, `ActionEvent::type`, `ClaimHolder::taskType` (the claim
        fingerprint mixes the needs and the suspended flag alone), `EvaluatedOption::taskType`, and `classifyTier` with the
        rung list `OptionPriority` carried for it: every option is a chain's and is filed on its rung when offered. A task
        is active while its chain is, an action while it holds its entry's values. The dev `what=colonists` action is its
        entry's id (or `None`), the task list's action line its entry's label, as they were. `FactoryAction`, the factory
        shape layer, `kTaskTypeNames`, `ConfigValidator`'s work checks, and `assets/config/legacy/` had gone with earlier
        tickets; their stale comments went here, as did the docs naming `legacy/work-types.xml` and `WorkTypeRegistry`.
        A test of a system that reads a task's chain without running it gives the task a shipped chain
        (`ecs::testing::holdChain`); a pure-data fake read only by the claim index, the services, or the panels may hold
        `depth = 1` alone.
      - Done in the third change, no behavior change: the target variant is named by the kind of thing each struct
        holds. `ActionEffect` became `ActionRowTarget` and `Action::effect` became `Action::rowTarget` (apart
        from `assets::ActionTarget`, the kind an action's `on` matches); `CollectionEffect`
        became `TakeSource`, `DepositEffect` `PutReceiver` (its `storageEntityId` `receiverEntityId`, since the
        receiver may be a station or a blueprint), `ProgressEffect` `WorkedBlueprint`, `CraftingEffect`
        `CraftAtStation` (`CraftReady::effect` `CraftReady::craft`), and `PlacePackagedEffect` `PackagedThing`, with
        their `has...`/`...()` pairs. Every field is read, so none went; what a start captures (the yield roll, the
        sized quantity, the skill level, the craft-station flag) is still captured when the action starts. The doc
        leftovers naming deleted types went here too: `task-generation-architecture.md`'s validation errors and mod
        loading (work types, `legacy/`), `config-loading.md`'s action factories (an entry with a `<craft>` row is the
        one held to a shape), and `WorkTypeRegistry` in `work-priorities.md`'s pseudocode.
    - Also: the `NeedType` enum, `trackedNeed`, `needIdOf`, `NeedsComponent::typeOf`, `NeedLevel::type`, the type
      slots, and the test-only accessors (`slotOf(NeedType)`, `bitOf`, `get`). First the `NeedType` tie order of need
      options and of the need a chain is shown by is replaced by a stated rule (the creature's need-list order, say);
      that changes how needs `NeedType` does not name, a mod's, tie, so it is a behavior change the owner signs off.
      - Done in the second change, a behavior change the owner signed off: two equally pressing needs go in the order of
        the creature's own need list, as its definition loads it. `EvaluatedOption::needType` became `needSlot`, the
        need's slot in the deciding creature's list, which `higherPriority` compares and the need a chain is shown by is
        picked with (a critical need first, then the earliest slot). The `NeedType` enum, `kNeedTypeCount`,
        `trackedNeed`, `needIdOf`, `NeedsComponent::typeOf`, `NeedLevel::type`, and the type slots (`NeedList`'s and
        `NeedsComponent`'s) are deleted. The test and bench accessors `slotOf`, `get`, and `bitOf` take a need's id
        (`get("hunger")`) in place of a `NeedType`, since a test still names the need it sets; a test compares an
        option's slot with `ecs::testing::shippedNeedSlot`. The shipped human lists its needs in the order `NeedType`
        had, so no shipped colonist decides differently; a creature listing them in another order, and a mod's need,
        tie by that list. `TiedNeedsGoInTheCreaturesOwnNeedListOrder` holds it for a creature listing thirst before
        hunger, where alphabetical order, the human's list, the library's chain order, and the tie-break id all put
        hunger first.
    - Must pass: suite, the full scenario list, the perf check.
    - Depends on: 31, 41, 43.
45. Docs to the code, and the development log entry.
    - Built: `config-loading.md`, `main-loop-timing.md`, `task-claims.md`'s function names,
      `colonist-task-arbitration.md`'s ladder, the development log entry.
    - Deleted: none.
    - Must pass: review.
    - Depends on: 44.
    - Done (2026-12-13, PR 679): `config-loading.md` names the seven rungs the decision ranks on (`low_mood` among them), what
      the load hands the game, and the row conditions compiled at load; `main-loop-timing.md` the per-update caches,
      the chain runner as the claim index's other reader, and the switch gate by rung; `task-claims.md` the carry-in,
      the craft's slot claim on `craft_at_station`'s `do`, cargo handed between gathering legs, and the work entries'
      source queries; `colonist-task-arbitration.md` the ladder with `low_mood` and committed work classified by its
      root goal. The stale names in `priority-config.md` (`servesActiveWorkOrder`, `<WorkCategoryOrder>`),
      `decision-trace.md` (`selectTaskFromTrace`, marked as the design's sketch), `crafting-provisioning-architecture.md`,
      `interruptable-crafts.md`, `sim-cli.md`, `queries-and-chains.md`, and this plan's "What exists now" went too,
      with the design index's two dead links. The development log entry is
      `docs/development-log/entries/2026-12-13-behavior-data-migration.md`. The plan was marked complete and
      archived here on 2026-12-14.

### Order

- The main line: 8, 9, 11, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 24, 30, 33, 34, 35, 38, 39, 40,
  41, 44, 45.
- Before the main line, in parallel: 1, 2, 3, 4, 5, 6, 7 (8 waits on 5 and 7).
- Beside the main line:
  - 10 after 6 and 9, before 15; 12 after 9, beside 10 and 11.
  - 15a after 15, before 21 and 24, beside 16 to 20.
  - 23 beside 19 to 22; 36 beside 33 to 35; 37 any time after 9.
  - 31 after 21; 32 after 15, before 43; 43 after 32, beside phase 5.
- Behavior changes, each after its path and the owner's sign-off: 25, 27, and 28 after 24; 26 after
  22; 29 after 21; 42 after 41.

## How regressions are caught

- The tests are the contract, ported by the rules above. A port that would need an expectation
  changed stops the path and goes to the owner.
- The happy-path scenarios in `docs/testing/scenarios/` named for each phase run as a manual regression
  pass before each path is committed, with the cheapest subagent fleet that can, each launch with
  `--background --no-settings`. A path that adds behavior adds its steps.
- The development-build claim validator (`ClaimIndex::findViolation`) runs after every AI update in
  every test, so claims named on steps are checked against a fresh rebuild from the first path moved.
- The decision hot path follows CLAUDE.md's timed-perf rules: `node scripts/machine-load.mjs` before and
  after, a capture scoped with `--zooms` and `--no-scroll` only when it reads `idle` or `mostly-idle`,
  the verdict from `node scripts/perf.mjs compare`, and a `Perf:` line in each PR. A worse number on a
  machine that was not idle is "worse under load, unconfirmed", and the nightly batch settles it.
  `BM_ChainGatheringDecision`, `BM_ClaimIndexRebuild`, `BM_NeedDecision`, and `BM_IdleDecision` run on every path
  that touches the decision, and the counted tests (`FindsANeedSourceInALargeMemory`,
  `ChainGatheringTest.WorkGatesComeBeforeTheSourcesAndNoSourceIsWalked`, `EachRemainingNeedIsWorkedOutOncePerUpdate`) keep their counts.

## Risks

- A lesson the old code learned is lost in the move. Guard: each path lists its tests and moves only
  with them passing unchanged; the spec's two requirement lists name the test for each lesson; review
  of each path reads the deleted code against the new chain before merging.
- Queries cost more than the hand-written loops on the decision hot path; an idle colonist walking a
  wander decides every frame and pays the full query set. Guard: the definition cache and nearest-first
  walk are built and benched in phase 1; the need and idle benches exist before anything moves; the
  perf rules above.
- The hunger, food-claims, and gather code share one block of about 400 lines. Guard: the food
  services are extracted first, as a refactor with no behavior change.
- Two runners meet mid-migration. Guard: the seams above; gather food moves with Eat; the gathering
  moves as one change; the pull moves after it; the validator runs throughout.
- Claims named on steps diverge from what `recordChainClaims` recorded for a shape. Guard: the
  `ChainClaims.test.cpp` tests assert the claim lists themselves
  (`PileHaulClaimsTheSourceThenCarriesWhatItLifted` and its siblings), and they run against each moved
  shape.
- Recreation becomes acted on, an activity of up to 120 s (two game hours) on the ordinary-need rung
  above opportunistic work, so
  colony throughput changes after about five game days. Guard: the enjoy-nature scenario and the owner's
  sign-off of WOR-1054.
- Dev and UI readers of `kNeedLabels` and `needToFulfill` (`DevCommandHandler.cpp`, `SelectionAdapter`,
  `ColonistDetailsModel`, `EntityInfoView`, the developer client's `DevToolsPanel.tsx`) break when the
  fixed list goes. Guard: ticket 18 moves them before any need moves.
- The asset folder rename leaves a stale staged copy beside the exe. Guard: ticket 7 prunes the staged
  assets and checks the old definitions no longer load.
- Data errors in shipped entries reach players. Guard: every loader fails the whole file on any error
  and shows it on the loading scene (scenario 19); the tests load the shipped folders.

## Not in this plan

- Ownership, beds as slots, and
  mobile-target claims.
- The command-mode UI and context menus for player orders; phase 4 builds the orders and a dev verb.
- Lua: the `script` attribute stays reserved.
- Animals, the cow, and the care goal system.
- The facts that wait on systems not built (likes, diets, spoilage, relationships, ownership, fire,
  scarcity); they read 0 until their systems answer them.
- Save and load: there is no save system in `libs/sim`.
