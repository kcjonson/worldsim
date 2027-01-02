# Queries and chains

Epics: WOR-919 (Colonist mood: low-mood behaviors, refusal, and colony failure), WOR-1056 (needs as
data), WOR-951 (behavior definitions as data)

Everything a creature does on purpose is defined in data and run by two generic mechanisms. A
**query** answers "which thing, for this creature, for this purpose": which food, which bed, which
pile to haul from, which builder spot, who to snap at. A **chain** is an ordered list of steps the
creature carries out: go there, do this, give that thought. Needs, actions, colony work, idle
activity, the player's orders, and low-mood behaviors are XML entries built from them, grouped into
**behaviors** that creatures include by name. The C++ provides the engine they run on: the decision
loop, arbitration, claims, supply read from the world, routing, the hands rules, and the effects an
action can have.

---

## Scope

### The end state

A creature is the behaviors it includes. A behavior bundles what belongs together: the needs it
brings (each with its drain and levels), the chains that meet them, the queries those chains pick
targets with, and the actions they perform. Each thing a creature can do is a chain, and the decision
loop offers it as an option: a need's chain at the need's rung, a piece of colony work at the work's
rung, an idle chain, a player's order, a low-mood behavior. Each `do` step performs an action, and an
action is an entry that names engine-provided effects with the values to use. Adding a need, a kind of
work, an action, or a behavior is adding entries; nothing about what a creature can do is a C++ list.

### Retired

The code that hard-wires what a creature can do and how each thing is done:

- `TaskType` and `ActionType` as closed lists of behaviors, and the names built on them
  (`assets::kTaskTypeNames`, `kActionTypeNames`).
- The per-need and per-task-type option builders in `AIDecisionSystem`: the needs loop and its hunger
  special case, `evaluateHaulOptions`, `evaluateCarryInOptions`, `evaluateHarvestOptions`,
  `evaluateBuildOptions`, `evaluateDeconstructOptions`, `evaluatePlacePackagedOptions`, the craft
  station options, the wander and gather-food options, and the per-type rules in `classifyTier`.
- The per-type start routines in `ActionSystem` and `action/*.cpp` (`startNeedAction`,
  `startHarvestAction`, `startHaulAction`, `startCraftAction`, `startBuildAction`,
  `startPlacePackagedAction`) and the `Action` factories. The `ActionRowTarget` variant stays, with one
  struct per kind of thing a row acts on (`TakeSource`, `PutReceiver`, `WorkedBlueprint`, `CraftAtStation`,
  `PackagedThing`, `WorkedStrip`): it holds the target of the one row of a `do`'s action that acts on one (`take`, `put`,
  `work`, `craft`, `install`, `till`, `sow`, or `reap`). A row names no target and the `do` fills it, so the variant is not a list
  a modder's data extends.
- The hand-written leg sequencing: `Task::chainStep`, `ActionSystem::headToDeposit`,
  `ActionSystem::carryHarvestIn`, and the PlacePackaged legs.
- The per-type fields on `Task` (`needToFulfill`, `harvestTargetKey`, `craftRecipeDefName`,
  `haulItemDefNameId`, `placePackagedEntityId` and the rest), replaced by the chain's progress and its
  step targets.
- The per-chain-shape claim recording in `ChainClaims.cpp`, replaced by claims named on steps; the craft's station
  slot (`recordCraftSlotClaim`) is the part the craft's own entry replaces.
- The fixed need list: `NeedType`, `kNeedLabels`, the fixed-size array in `NeedsComponent`,
  `kActionableNeeds`, `needToCapability`, `firstAction`, the decay literals in `Needs.cpp`,
  `findToiletLocation`, whose rules become facts of a query, and every `switch` over a need.
- The config that described this without being run: `task-chains.xml` with `TaskChainRegistry`,
  `assets/config/legacy/work-types.xml` with `WorkTypeRegistry`, and `assets/config/legacy/action-types.xml`
  with `ActionTypeRegistry`.

### Kept

The engine mechanisms the data-defined system runs on:

- The decision loop and its cadence (`AIDecisionSystem::shouldReEvaluate`, `kReEvalInterval`), the
  (rung, score) key, the hysteresis margin, and the switch gate
  ([Colonist task arbitration](./colonist-task-arbitration.md)).
- The claim kinds, `Task::claims`, `instanceId`, `claimSeq`, `SuspendedWork`, the claim index
  (`ClaimIndex`), and its development-build validator ([Task claims](./task-claims.md)).
- Supply read from the world: `GoalTaskRegistry::remainingNeed` and its per-update caches
  (`RemainingNeedCache`, `StorageContainerRoomCache`, `ColonyStorageKnowledge`), and `LoosePileIndex`.
- The goal systems that say what colony work exists and how much (`StorageGoalSystem`,
  `CraftingGoalSystem`, `BuildGoalSystem`, `ConstructionSystem`'s goals) and `GoalTaskRegistry`. The
  types of goal they create stay a C++ list, `GoalType`, separate from what a creature does.
- Memory and discovery gating, the colony's shared storage knowledge, routing (route tickets, the
  nearest-of request, `SourceReachMemo` verdicts, connectivity), stand points beside obstacles, and
  the arrival and reach rules in `ActionSystem`.
- Hands and inventory: stow or drop (`storeOrDrop`), `makeRoomToEat`, the two-hand rules, packaged
  items, provisions.
- The effects an action can have, as the primitives listed under [Actions](#actions), reshaped from
  the `apply*Effect` functions to take their values from an action entry.
- Direct control (`issuePlayerMoveOrder`: a click snapped to walkable ground, with the AI suspended).
- Thoughts, mood, the condition language, and the decision trace.

### Reshaped

Kept structures keyed on `TaskType` or `NeedType` take a new key:

| Structure | Keyed on | Becomes |
|---|---|---|
| `GoalTask::type`, the registry's index of goals | `TaskType` | `GoalType`: `haul`, `harvest`, `marked`, `craft`, `build`, `deconstruct`, `place_packaged`, `care`; a site's clear is a region's `marked` goal, not a harvest goal with `clearFootprint` |
| `ClaimHolder::taskType`, which the food rule reads | `TaskType` | the holder's entry id, its need id when it serves one, and its rung |
| a suspended record filed as a work chain | `TaskType::Chain` | the record's root, item, and destination |
| `ClaimIndex::addLoad`'s sleeper rule | the need the task serves (Energy) | `Task::boundForSleep`, true from the choice of a chain with an `asleep` action until that action ends, the steps before it included; `SuspendedWork::letGo` says the same of a search for food or water |
| `chainItem`, `claimedCargo`, `recordToAdopt`, `suspendableWork` | `TaskType` | the option's work entry (`goal`, `gathers`) and the claims its chain names |
| `ColonyGoalWork`'s task panel | trace rows by `TaskType` | trace rows by work entry and goal |
| `SourceReachMemo::roundWidening`, `FoodWait`, `lastToiletSpot` | a need slot, hunger, the toilet | the query entry |
| `actsOnArrival` | `TaskType` | the chain: a `go` followed by a `do` acts on arrival; a chain that ends on a `go` does not |
| `EvaluatedOption::taskType`, `needSlot` | both | the entry id, and the need's slot in the creature's need list |
| `current_task(...)` and `<TaskGroup>` | task type names | chain ids |

### Where the line is drawn

What a creature does, in what order, and with what values is data. What every doing relies on is
engine: whether a target is known, free, reachable, and still there; how much of it is wanted; what
the hands may hold; when to decide again. The start routines mix two jobs, a per-type choice of
effect (which goes to data) and the checks every start needs (arrival, a target still in memory, a
stale entry forgotten, a start that starts nothing ending the task), which become one start path for
every `do` step. The option builders mix a per-type choice of target (which goes to queries and work
entries) with claims, supply, reach, and gathering (which become services every query and step asks
for).

Goal types stay in C++ because the goal systems that create them stay: a craft goal exists because a
station has a queued job, and that is world state the engine owns. What is done about a goal is data.

---

## Data rule

Every need, action, query, chain, behavior, work entry, order, and creature is an XML entry that works
on its own for the simple case, as an asset definition does. XML holds no control flow: no branching
and no loops. A chain is a straight list of steps, each performed once; a query is a list of weighted
facts.

One yes-or-no test that picks whether a row of data applies is allowed on a row, written as `when=` in
the [condition language](../design/game-systems/colonists/mood.md#conditions), the way thought feelings
and low-mood behavior weights use it. A row whose `when` is false or Unknown does not apply. A `when`
is never on an entry as a whole, never on a step, and never chooses between steps.

A row's `when` is parsed once, when the config loads, against the condition vocabulary. One that does
not parse (a term or a name the vocabulary lacks, a value of the wrong type) is a load error naming the
file, the entry, the row, and the column. A term the vocabulary declares and nothing answers parses and
reads Unknown. The condition is asked about the creature the row is read for, as `self`; nothing is
bound as `target`, so a term about `target` reads Unknown. Asking it allocates nothing.

Rows that each add an option (`<satisfiedBy>`, `<idle>`) are independent options, scored against each
other by arbitration, and never alternatives: no row is written as the else of another. Two
`<satisfiedBy>` rows of one need, or two `<idle>` rows of one behavior, whose conditions are exact
negations of each other load with a warning naming both. Two conditions are exact negations when one is
`not` of the other (`is_night` and `not is_night`), or when both are one comparison of the same two
operands with complementary operators: `<` with `>=`, `<=` with `>`, `==` with `!=`
(`need(hunger) < 30` and `need(hunger) >= 30`). Nothing else counts, however equivalent.

Repetition is never a row. An action that goes on until something holds carries that as a numeric
bound on its effect (`upTo`), and a step ends only on events the engine reports.

`have` is the one step with a precondition. It is a skip, not a branch: when the creature already has
what the step names, its fetch chain is skipped, and either way the chain continues with the same next
step ([Chains](#chains)).

Every entry may name a Lua script for rich expression, the way an asset definition names a generator,
with the entry's own values passed to it. The format reserves an optional `script` attribute on every
entry type for this: a path relative to the entry's file, whose script takes the entry's values as a
table. An entry that gives `script` is a load error naming the file, the entry, and the attribute as
reserved, so no mod ships a script that is silently ignored, and a later hook adds meaning to the
attribute without changing any entry that works.

### Files

What is the same for every creature is shared under `assets/config/`. What a creature is lives in its
asset folder.

| Folder | Root | Entries |
|---|---|---|
| `assets/config/behaviors/<folder>/` | `<behavior>` | one behavior a file, holding its `<need>`, `<chain>`, `<query>`, `<action>`, `<idle>`, `<lowMood>`, and `<changeClothes>` entries |
| `assets/config/actions/` | `<actions>` | `<action>`, `<actionGroup>`: the actions colony work and many behaviors share (take, put, work, install) |
| `assets/config/work/` | `<colonyWork>` | `<row>`, `<work>`, and the `<chain>`, `<query>`, and `<action>` entries colony work uses |
| `assets/config/orders/` | `<orders>` | `<order>` and the `<chain>` entries orders use |
| `assets/config/facts/` | `<facts>` | `<fact>` tuning values the engine's facts read |
| `assets/config/arbitration/` | `<arbitration>` | `<ladder>` and the within-rung bonuses (moved from `work/priority-tuning.xml`) |
| `assets/world/creatures/<Name>/` | see [Creatures](#creatures) | the creature's definition |

A loader reads a file whose root it owns; a file in one of these folders with any other root is a load
error, so no tuning file is ever silently skipped. Each folder loads its own files first, then its
subfolders' in path order, as `assets/config/conditions/` does ([Config loading](./config-loading.md)).
The same full id twice within one entry type, in one file or in two, is a load error naming both; no
entry silently replaces another.

The library loads first, then the creatures. Need ids are collected from every behavior and every
creature folder before the condition vocabulary loads, because they fill its owned `need` set. The
references between entries (a need naming a chain, a chain naming a query or an action, a creature
naming a behavior, a work entry naming a row) are resolved once all are read, so no folder order
matters for them.

Any problem in a file (an unknown element or attribute, a name that does not exist, a bad number)
loads nothing from it. Every load error names the file, the entry, the element, and the attribute,
is prefixed with the folder's name (`[behaviors]`, `[actions]`, `[work]`, `[orders]`, `[facts]`,
`[arbitration]`, `[creatures]`), and reaches the loading scene's failure view like the colonist rules'
errors.

### Ids

Every entry has an `id` and, where the player sees it, a `label`. An entry is defined with `id` and
referred to by the same id; there is no second name. Ids are case-sensitive paths. The shipped library
names its files and entries in snake_case; a creature's folder part is its definition name as written.
Every declared id, and every file and folder name an id is made from, is letters, digits, and underscores,
case as written; anything else is a load error showing the text. The entries of `actions/`, `work/`,
`orders/`, and `facts/` take top-level ids, so a subfolder in one of those folders is a load error.

Ids are unique per entry type: behavior, chain, query, action (actions and action groups together), work,
order, and row. A need is keyed by its behavior and its id, so two behaviors may each bring a need of
one id, and the creature that includes both settles which one it takes. The attribute that refers to an
entry names its type (`chain="human/sleep"`, `action="human/sleep"`, `query=`, `work=`), so a chain and an
action may share an id, and a work entry and its chain often do.

A behavior's id is its path under `assets/config/behaviors/` without the extension:
`assets/config/behaviors/human/eating.xml` is `human/eating`, and
`assets/config/behaviors/herbivore/eating.xml` is `herbivore/eating`. The file declares only the last
part (`<behavior id="eating">`), and one that disagrees with its file name is a load error. A
creature's own behaviors take the creature's definition name as their folder: the cow's
`being_milked.xml` is `Cow/being_milked`. A mod's ids start with the mod's folder.

The chains, queries, and actions defined in a behavior's file are in its folder too: `human/fetch_food`,
`herbivore/graze`. Inside a file, a short id names an entry of the same folder, else a top-level entry
of the shared folders (`deposit`, `harvest`); from outside the folder an entry is written in full. A
folder entry whose short id is also a top-level id of the same type loads with a warning naming both,
since inside the folder it hides the top-level one.

A need's id is a plain name, the same for every creature that has the need: in a thought's `need`, in
a `<restore>` effect, and in the condition term `need(hunger)`. Two creatures' needs with the same id
share that name and nothing else: a human's `hunger` and a deer's `hunger` drain, rise, cost, and are
met in their own ways. `need(hunger)` reads the creature's own hunger and is Unknown for a creature
without one.

---

## Behaviors

A behavior is a named bundle of what a creature can do and what starts it. Its entries are what a
creature gets by including it.

```xml
<!-- assets/config/behaviors/common/drinking_at_water.xml: common/drinking_at_water -->
<behavior id="drinking_at_water" label="Drinking">
  <need id="thirst" label="Thirst" seek="50" urgent="25" critical="10">
    <drains perGameMinute="0.12"><rate when="asleep" multiply="0.5"/></drains>
    <satisfiedBy chain="drink_at_water"/>
  </need>

  <chain id="drink_at_water">
    <go query="water_nearby"/>
    <do action="drink"/>
  </chain>

  <query id="water_nearby">
    <from capability="drinkable"/>
    <weigh fact="distance" by="-1"/>
  </query>

  <action id="drink" label="Drink" seconds="180" hands="free" interruptable="false">
    <restore need="thirst" amount="100"/>
    <restore need="bladder" amount="-15"/>
  </action>
</behavior>
```

- A behavior may bring any number of needs, chains, queries, actions, idle rows, and low-mood
  episodes. Something started by nothing (a chain no need, idle row, work entry, order, episode, or
  change of clothes names) is a load warning.
- An effect on a need the creature does not have does nothing, so a deer that includes
  `common/drinking_at_water` drinks without a bladder.
- A behavior may not include another behavior. Sharing is by a creature listing several, and by
  referring to another folder's chain or query by its full id.

The library's folders group behaviors by who has them: `common/` for many kinds of creature,
`human/` for humans, `herbivore/` for grass eaters. A behavior one creature alone uses may live in that
creature's folder instead.

A low-mood behavior is a behavior whose start is a mood episode rather than a need: it holds a
`<lowMood>` entry with the roll's values ([Low-mood behaviors](#low-mood-behaviors)). The human
includes the low-mood behaviors it can have, the same way it includes the ones that meet its needs.

---

## Creatures

A creature is a definition in its own asset folder, `assets/world/creatures/<Name>/`. The folder's
primary file, `<Name>/<Name>.xml`, holds its asset definitions (sprites, motion, size), loaded by the
asset registry like every asset. The base definition, the one whose `defName` is the folder's name,
carries a `<creature>` block; a `<creature>` block on any other definition is a load error.

```xml
<AssetDefinitions>
  <AssetDef>
    <defName>Human</defName>
    <assetType>figure</assetType>
    <figure skeleton="skeleton.xml" body="body.xml" clips="clips.xml" face="face.xml" hair="hair.xml" .../>

    <creature mood="true">
      <behavior id="human/eating"/>
      <behavior id="common/drinking_at_water"/>
      <behavior id="human/sleeping"/>
      <behavior id="human/relieving"/>
      <behavior id="human/washing"/>
      <behavior id="human/enjoying_nature"/>
      <behavior id="human/temperature"/>
      <behavior id="human/idling"/>
      <moodCost need="hunger" cost="25"/>
      <moodCost need="thirst" cost="25"/>
      <moodCost need="energy" cost="20"/>
      <moodCost need="bladder" cost="10"/>
      <moodCost need="digestion" cost="10"/>
      <moodCost need="hygiene" cost="15"/>
      <moodCost need="recreation" cost="15"/>
      <moodCost need="temperature" cost="60"/>
    </creature>
  </AssetDef>
</AssetDefinitions>
```

- `<behavior id>` includes a behavior from the library or the creature's folder, by its full id. A
  creature is the behaviors it includes; there is no parent creature and no chain of inheritance.
- A `<need>` row in the `<creature>` block with the id of an included need changes only the values it
  gives: `<need id="hunger"><drains perGameMinute="0.05"/></need>` gives a cow a slower hunger and
  keeps the rest. A `<need>` with an id no included behavior has is the creature's own need.
- Two included behaviors that both bring a need of the same id are a load error naming both, unless
  the `<creature>` block settles it with `<need id="hunger" from="herbivore/eating"/>`, naming the
  behavior whose entry it takes.
- `mood` says whether the creature has a mood. A creature with mood gives each of its needs a mood
  cost with a `<moodCost>` row, the most mood the need takes off at its worst
  ([Needs](../design/game-systems/colonists/needs.md#what-a-need-costs-mood)); a need of such a creature
  with no cost is a load error naming it. The penalty curve, easing, and bands are the creature's
  `mood.xml`.
- The creature's order (below) breaks a tie between two needs equally low, and ranks idle rows.

### Loading a creature

The asset registry parses only the primary file and only the elements of an asset definition; it reads
nothing of the `<creature>` block. The creature loader, run on the loading scene after the asset
registry and beside the colonist rules, reads the rest:

- It finds each creature folder under `assets/world/creatures/`, and in each mod's own creature
  folders, and re-reads the base definition's `<creature>` block from the primary file.
- It reads every other XML file at the top level of the folder, in file name order, except a file the
  definition names as a helper (as it names its motion file). Each is read by its root: a `<creature>`
  file adds rows to the block; a `<behavior>` file is one of the creature's own behaviors; `<Mood>`,
  `<Memory>`, `<Traits>`, and `<Attributes>` go to their own loaders. Any other root is a load error.
  These files are never named after the folder, which the asset scan keeps for the primary file, and
  the folder has no subfolders.
- The creature's order is the primary block's `<behavior>` includes in the order written, then each
  `<creature>` file's includes in file name order, then the creature's own behavior files in file name
  order, then mods' additions in mod load order.
- The same behavior included twice is a load error naming both places. A creature's own behavior file
  is included by being in its folder, and a `<behavior id>` row naming it places it in the order without
  including it twice. Two rows that set the same
  value of the same need (an override, a settling row, a `<moodCost>`) are a load error naming both
  files.
- Traits and attributes keep their own loaders' rule: a later file replaces a trait or an attribute of
  the same name and the replacement is logged. They are the human's config, not entries of this
  design.

A mod only adds its own behaviors; it cannot replace a shipped one, and its entry with a shipped
entry's full id is the duplicate load error above. A mod never writes into a shipped folder. Its files sit in the mod's own folder: its behaviors under
its own behavior folder, its ids starting with that folder, and a `<creature for="Human">` file naming
the creature it adds to, which includes the mod's behaviors and gives their `<moodCost>` rows. A mod
adds a creature with a creature folder of its own, and traits with a `<Traits for="Human">` file.
Nothing is replaced whole to add to it.

### The human and the colony

A colonist is a human with colony membership, a role a human gains and loses; there is no colonist
definition. Membership is engine state the sim grants and removes: a human spawned by the colony is a
member, and one who leaves the colony stops being one
([Mood](../design/game-systems/colonists/mood.md), leaving the colony). Colony work is offered to
members; a member counts for the colony's sight and work, and appears in the colonist UI. Every human
has a mood, thoughts, and traits, member or not; what the player sees of them, and what the player can
set, follows membership. The condition kind `colonist` is a human who is a member.

### Shipped human files

| File | Holds |
|---|---|
| `assets/world/creatures/Human/Human.xml` | the human's asset definition (a skeleton figure) and the `<creature>` block |
| `assets/world/creatures/Human/skeleton.xml`, `body.xml`, `clips.xml`, `face.xml`, `hair.xml` | the figure's data ([Skeleton figures](./rendering/skeleton-figures.md)) |
| `assets/world/creatures/Human/mood.xml` | the penalty curve, easing, and bands |
| `assets/world/creatures/Human/memory.xml` | memory tuning |
| `assets/world/creatures/Human/traits.xml` | the traits |
| `assets/world/creatures/Human/attributes.xml` | the attribute ranges |

### A cow

```xml
<!-- assets/world/creatures/Cow/Cow.xml, base definition -->
<creature mood="false">
  <behavior id="herbivore/eating"/>
  <behavior id="common/drinking_at_water"/>
  <behavior id="common/sleeping_on_the_ground"/>
  <behavior id="common/wandering"/>
  <behavior id="Cow/being_milked"/>
  <need id="hunger"><drains perGameMinute="0.05"/></need>
</creature>

<!-- assets/world/creatures/Cow/being_milked.xml: Cow/being_milked -->
<behavior id="being_milked">
  <need id="milking" label="Milking" seek="40" urgent="20" critical="5">
    <drains perGameMinute="0.02"/>
    <satisfiedBy work="milk"/>
  </need>
</behavior>
```

```xml
<!-- assets/config/behaviors/herbivore/eating.xml: herbivore/eating -->
<behavior id="eating" label="Grazing">
  <need id="hunger" label="Hunger" seek="50" urgent="25" critical="10">
    <drains perGameMinute="0.08"/>
    <satisfiedBy chain="graze"/>
  </need>
  <chain id="graze">
    <go query="grass_nearby"/>
    <do action="graze"/>
  </chain>
  <query id="grass_nearby">
    <from capability="grazable"/>
    <weigh fact="distance" by="-1"/>
  </query>
  <action id="graze" seconds="600" hands="any" interruptable="true" pays="along">
    <restore need="hunger" amount="30"/>
  </action>
</behavior>

<!-- assets/config/work/milking.xml -->
<colonyWork>
  <work id="milk" goal="care" need="milking" category="farming" rung="opportunistic_work">
    <chain id="milk_a_cow"/>
  </work>
  <chain id="milk_a_cow">
    <go to="destination"/>
    <do action="milk" claims="use"/>
  </chain>
  <action id="milk" seconds="300" hands="free" interruptable="false">
    <restore who="target" need="milking" amount="100"/>
    <spawn def="Milk" into="hands"/>
  </action>
</colonyWork>
```

A deer would include `herbivore/eating` too, with its own drain, and a human's `hunger` comes from
`human/eating`: the same need id, met in different ways. The care goal's destination is the cow. `milk` restores the target's Milking and puts the milk in the
milker's hands; the milk is then carried to storage by carry-in from possession when a storage container takes milk,
or put down by the idle rule when none does. A cow is a mover, so the claim is on a mobile target: the
go step follows the cow when it walks off, and the milk step ends with `target_left` if the cow has moved
more than 0.5 m since it began
([Task claims](./task-claims.md#built-now-and-planned), mobile targets).

---

## Needs

A need is an entry in a behavior, from the library or from a creature's own folder.

```xml
<need id="hunger" label="Hunger" seek="50" urgent="25" critical="10">
  <drains perGameMinute="0.08"/>
  <satisfiedBy chain="eat_a_meal"/>
</need>
```

- `seek`, `urgent`, and `critical` are the three levels, need percentages, each below the one before
  ([Interruptable crafts](./interruptable-crafts.md#needs-in-three-levels)).
- `<satisfiedBy>` names what meets it (below). A need with none is tracked, costs mood where the
  creature has one, and is never acted on.

A colonist's needs are built from the human's: each need's levels, its drain, and its mood cost come
from the entries, and no value of a need is written in code.

### How a level moves

A level is how well the need is met: 100 is fully met and 0 is empty. A need that builds up in the
creature (a bladder, a cow's udder) is written the same way, its level falling as the pressure grows,
so every need reads alike to the AI, the mood curve, and the player.

A need moves in one of two ways, and an entry gives exactly one:

- `<drains perGameMinute="r"/>`: the level falls by `r` each game minute, clamped at 0.
- `<setBy provider="..."/>`: the level is set each tick by a provider the sim implements in C++, an
  enumerated set like the facts, and nothing drains it. Temperature is set this way by the creature's
  surroundings. A provider the sim declares and nothing answers holds the need at full, and the load
  logs once that it is unanswered.

A drain may carry rate rows, each a multiplier with one `when`, all that apply multiplying together:
`<rate when="current_task(work)" multiply="1.5"/>`. The decay asks each row's condition of the creature
every tick, and a row whose condition is false or Unknown does not apply. The human's energy holds while
he sleeps, `<rate when="asleep" multiply="0"/>`, where `asleep` is true while the action he is doing is an
`asleep` one, and the sleep pays it back as it goes. Recreation holds too, since nobody gets bored asleep,
and thirst, hunger, bladder, digestion, and hygiene drain at half their rate
(`<rate when="asleep" multiply="0.5"/>`); temperature is set by its provider as ever. A `multiply` is
from 0 to 100, so the rows that apply multiply to a finite number. Anything else that moves a level is an action's
effect (drinking fills the bladder) or a chain's `<need>` step.

### Levels and rungs

Below `seek` the need's option is on the `ordinary_need` rung, below `urgent` on the `urgent_need` rung, and
below `critical` on the `critical_need` rung; the last two interrupt work. A creature decides at once when a
need crosses into critical, unless it already serves a critical need (requirement 5), and when one crosses into
urgent, unless it already serves an urgent or critical one. An ordinary need outranks opportunistic work and
waits for committed work ([An urgent-need rung](#an-urgent-need-rung)).

For a `<satisfiedBy>` chain the player's work table lists (recreation's), the colonist's setting for its row takes the
place of `seek` (`ecs::seekLevelOf`): `seekPerStep` points up or down a step from the need's own seek level, never below
`urgent` nor past halfway from `seek` to 100, and for a forbidden row no level at all, so the chain is not offered however
low the need is. While he is asleep no level is above the need's own. The decision, the
re-check on arrival, and the look taken as a need turns urgent or critical all go by it, a need whose every chain is
forbidden asking for no look. The rung is still the need's own level's, `ordinary_need` anywhere above `urgent`. The
condition `seeking(need)`, thoughts, and mood read the need's own levels
([Work priorities](../design/game-systems/colonists/work-priorities.md#recreation)).

### What satisfies a need

`<satisfiedBy chain="..."/>` names a chain the creature runs itself. A need may list several, each with
an optional `when`; each that applies is its own option at the need's rung, and arbitration picks
between them. The chain's first target is found by a query, so the search for a need is a query and
nothing else. How a need is met belongs to the creature's need, so a cow's hunger grazes while a
human's runs the meal chains.

`<satisfiedBy work="..."/>` names a work entry another creature does: the need's holder cannot meet it
itself. While the holder's level is below `seek`, a care goal for that need exists on it (`GoalType`
care, made by the care goal system, one engine system for every need met this way), and the work entry
offers it to colony members. The care work's rung is its work entry's.

### What replaces the fixed list

| Retired | Replaced by |
|---|---|
| `NeedType`, `kNeedLabels`, `needLabel` | a need id interned at load, with the entry's `label` |
| `NeedsComponent`'s array of every need | the creature's own list: its need ids and their values, inline with a fixed capacity of 16, so no creature's needs are on the heap; levels and rates are read from the entries |
| `kActionableNeeds` | a need with a `<satisfiedBy>` |
| `needToCapability`, the Hunger special case | the satisfying chains' queries |
| `startNeedAction`, `firstAction` | the chain's `do` steps and the action entries' `hands` |
| `Task::needToFulfill`, `criticalNeedsAtDecision` as a bit per `NeedType` | the option's need id, and a bit per slot in the creature's need list |
| the sim filling the condition vocabulary's `need` set from `kNeedLabels` | every loaded need id |
| thought triggers `needFalls` and `needRises` checking `kNeedLabels` | the same check against the creature's needs |
| `<NeedWeights>` in `mood.xml` | the creature's `<moodCost>` rows |
| the decay literals in `Needs.cpp`, `assets/world/creatures/Human/needs.xml` | each need's `<drains>` and levels |

A creature holds at most sixteen needs; a creature with more is a load error naming the creature and the count.
A creature's needs are the ones its behaviors and its `<creature>` block bring; no need is required of it. An action's
`<restore>` and `<consume>` take any need a behavior or creature brings, a mod's included; a creature without that
need is not restored, and an open-ended action bound by it ends at once.

---

## The human behaviors

The behaviors in this section reproduce the hand-written behavior value for value, with the
differences [Relief decided on arrival](#relief-decided-on-arrival) and
[Relief spots sampled](#relief-spots-sampled) state, except where a change is built: eating is
[Eating to full, at a place to eat](#eating-to-full-at-a-place-to-eat), and its food query is
[Food preference](#food-preference).
[Changes to behavior](#changes-to-behavior) gives what some of them become, and the human behaviors
with no hand-written predecessor, enjoying nature among them. Each block below is one file under
`assets/config/behaviors/`.

```xml
<!-- human/eating.xml: human/eating -->
<behavior id="eating" label="Eating">
  <need id="hunger" label="Hunger" seek="50" urgent="25" critical="10">
    <drains perGameMinute="0.08"><rate when="asleep" multiply="0.5"/></drains>
    <satisfiedBy chain="eat_a_meal"/>
  </need>
  <idle chain="gather_food" when="carried_food &lt; 1" label="Gathering food"
        noRoom="Gathering food (no room to carry it)" reserved="Food source" regrowing="Food source regrowing"
        noSource="No food source known" card="Gathering food"/>

  <chain id="eat_a_meal">
    <have capability="edible" fetch="fetch_food"/>
    <go query="place_to_eat"/>
    <do action="eat" claims="use"/>
  </chain>
  <chain id="fetch_food">
    <go query="food_to_eat"/>
    <do action="take" claims="use source_quantity" amount="meal"/>
  </chain>
  <chain id="gather_food">
    <go query="ripe_food_bush"/>
    <do action="harvest" claims="use"/>
  </chain>

  <query id="food_to_eat">
    <from yields="edible"/>
    <from pile="edible"/>
    <from container="edible"/>
    <prefer fact="held"/>
    <weigh fact="against_diet" by="-20"/>
    <weigh fact="distance" by="-0.1"/>
    <weigh fact="liking" by="8"/>
    <weigh fact="eaten_recently" by="-3"/>
    <weigh fact="quality" by="4"/>
    <weigh fact="freshness" by="3"/>
    <weigh fact="maker_opinion" by="6"/>
    <weigh fact="fits_meal_time" by="2"/>
    <scale trait="gourmand" fact="quality" by="2"/>
  </query>
  <query id="ripe_food_bush">
    <from yields="edible"/>
    <weigh fact="distance" by="-1"/>
  </query>
  <query id="place_to_eat">
    <from kind="dining_table"/>
    <from kind="chair"/>
    <from place="here"/>
    <weigh fact="distance" by="-0.2"/>
    <weigh fact="comfort" by="5"/>
  </query>

  <action id="eat" label="Eat" hands="free" interruptable="false">
    <consume capability="edible" count="1" seconds="120" upTo="95" need="hunger"/>
    <restore need="hunger" from="nutrition" scale="100"/>
    <restore need="digestion" from="nutrition" scale="-100"/>
  </action>
</behavior>

<!-- human/washing.xml: human/washing -->
<behavior id="washing" label="Washing">
  <need id="hygiene" label="Hygiene" seek="40" urgent="25" critical="15">
    <drains perGameMinute="0.015"><rate when="asleep" multiply="0.5"/></drains>
    <satisfiedBy chain="wash_at_water"/>
  </need>
  <chain id="wash_at_water">
    <go query="water_to_wash_in"/>
    <do action="wash"/>
  </chain>
  <query id="water_to_wash_in">
    <from capability="washable"/>
    <weigh fact="distance" by="-1"/>
  </query>
  <action id="wash" label="Wash" motion="work" seconds="1080" hands="free" interruptable="false">
    <restore need="hygiene" amount="100"/>
  </action>
</behavior>

<!-- human/sleeping.xml: human/sleeping -->
<behavior id="sleeping" label="Sleeping">
  <need id="energy" label="Energy" seek="30" urgent="20" critical="10">
    <drains perGameMinute="0.05"><rate when="asleep" multiply="0"/></drains>
    <satisfiedBy chain="sleep"/>
  </need>
  <chain id="sleep">
    <go query="place_to_sleep"/>
    <do action="lay_gear_by" claims="use" when="wears_gear"><ends on="target_gone"/></do>
    <do action="sleep" claims="use"><ends on="target_gone"/></do>
  </chain>
  <query id="place_to_sleep">
    <from capability="sleepable"/>
    <from place="here"/>
    <prefer fact="is_place"/>
    <weigh fact="owned_by_self" by="200"/>
    <weigh fact="sleep_quality" by="100"/>
    <weigh fact="distance" by="-1"/>
  </query>
  <action id="sleep" label="Sleep" seconds="28800" hands="any" interruptable="true" pays="along" asleep="true" motion="sleep">
    <restore need="energy" amount="100" scaleBy="sleep_quality"/>
  </action>
</behavior>

<!-- human/relieving.xml: human/relieving -->
<behavior id="relieving" label="Relieving self">
  <need id="bladder" label="Bladder" seek="30" urgent="20" critical="10">
    <drains perGameMinute="0.03"><rate when="asleep" multiply="0.5"/></drains>
    <satisfiedBy chain="relieve_bladder"/>
    <satisfiedBy chain="relieve_both" when="seeking(digestion)"/>
  </need>
  <need id="digestion" label="Digestion" seek="30" urgent="20" critical="10">
    <drains perGameMinute="0.02"><rate when="asleep" multiply="0.5"/></drains>
    <satisfiedBy chain="relieve_bowels"/>
    <satisfiedBy chain="relieve_both" when="seeking(bladder)"/>
  </need>
  <chain id="relieve_bladder">
    <go query="place_to_relieve"/>
    <do action="urinate" claims="use"/>
  </chain>
  <chain id="relieve_bowels">
    <go query="place_to_relieve"/>
    <do action="defecate" claims="use"/>
  </chain>
  <chain id="relieve_both">
    <go query="place_to_relieve"/>
    <do action="relieve_both" claims="use"/>
  </chain>
  <query id="place_to_relieve">
    <from capability="toilet"/>
    <from place="around" radius="20" count="16"/>
    <from place="here" fallback="true"/>
    <exclude fact="distance" above="300"/>
    <exclude fact="on_shore"/>
    <exclude fact="on_blueprint"/>
    <prefer fact="is_place"/>
    <weigh fact="distance" by="-1"/>
    <weigh fact="waste_nearby" by="10"/>
    <weigh fact="food_nearby" by="-20"/>
  </query>
  <action id="urinate" label="Toilet" seconds="120" hands="any" interruptable="false">
    <restore need="bladder" amount="100"/>
  </action>
  <action id="defecate" label="Toilet" seconds="240" hands="any" interruptable="false">
    <restore need="digestion" amount="100"/>
    <spawn def="Misc_BioPile" unlessAt="toilet"/>
  </action>
  <action id="relieve_both" label="Toilet" seconds="300" hands="any" interruptable="false">
    <restore need="bladder" amount="100"/>
    <restore need="digestion" amount="100"/>
    <spawn def="Misc_BioPile" unlessAt="toilet"/>
  </action>
</behavior>

<!-- human/temperature.xml: human/temperature -->
<behavior id="temperature" label="Getting comfortable">
  <need id="temperature" label="Temperature" seek="40" urgent="25" critical="15">
    <setBy provider="thermal_comfort"/>
  </need>
</behavior>

<!-- human/idling.xml: human/idling -->
<behavior id="idling" label="Wandering">
  <idle chain="common/wander" searchesFor="hunger thirst" label="Looking for food or water" card="Seeking food/water"/>
  <idle chain="stroll" about="idle_place" keepHours="4" label="Wandering" card="Wandering"/>
  <chain id="stroll">
    <go query="stroll_point"/>
  </chain>
  <query id="idle_place" pick="weighted">
    <from place="slept" weight="20"/>
    <from place="ate" weight="3" within="40"/>
    <from place="worked" weight="2" within="40"/>
  </query>
  <query id="stroll_point" pick="weighted">
    <from place="around" minRadius="2.4" radius="8" count="6"/>
    <prefer fact="idle_place_distance" above="10"/>
    <weigh fact="idle_place_distance" by="-1"/>
  </query>
</behavior>

<!-- common/wandering.xml: common/wandering, for a creature with no place of its own, a cow say -->
<behavior id="wandering" label="Wandering">
  <idle chain="wander" label="Wandering" card="Wandering"/>
  <chain id="wander">
    <go query="wander_point"/>
  </chain>
  <query id="wander_point" pick="weighted">
    <from place="around" minRadius="2.4" radius="8" count="6"/>
  </query>
</behavior>
```

Food already carried is eaten first: `eat_a_meal`'s `have` is met while the creature holds an edible unit, and
only an unmet one runs `fetch_food`, whose take puts one meal in the pack. The meal is sized at each decision to
what takes the need to the bound of the chain's eating (95) at the item's nutrition, at least one unit, capped by what
a pile or storage container has left for the creature, so one who turns critical on the way takes the larger meal and
the share of the source it claims follows; a cut makes room for the meal and takes the whole yield. The eat is one
open-ended action: a unit every 120 game seconds, the first edible unit he carries by name, out of the pack and then
the hands, until hunger reaches 95 or he carries no more food, the last unit passing 95 as it may. What a low-mood episode he is in took to set
down is not his food (Scatter's packful is the episode's, never his meal): the `have` does not count it, and neither
does `carried_food`, a condition term for the number of edible units in the creature's pack and hands. The `eat` action's
Digestion effect is why `human/relieving` brings Digestion.

An option to eat that can be done reads as what the creature does, with no level and no reason: "Eating carried food" for the
pack and the hands, "Eating harvested food (12m away)" for a cut, and "Eating from a pile (12m away)", "Eating from storage (12m away)",
or "Eating from the pack (12m away)" for a pack laid down to sleep, by the action the step performs and its target. One that
can't be done, and every other need's, reads the need's level and why it waits or how far its source is. An idle row may give
its option's text for each status: `label` while it can be done, `noRoom`, `reserved` (the holder is named after
it), `regrowing`, and `noSource`; and `card`, the short text the colonist card reads while its chain runs (left out,
the card reads "Idling"). An idle row whose first `go`'s query draws nothing from the generator is resolved
at each decision with the other options, so its row shows why it waits; one that draws is resolved only when the
selection reaches it. A gatherer whose row no longer applies on the way (food put in his pack) is a running chain no
option names: it yields to an idle option on its rung, a wander.

`seeking(need)` is true while that need of the creature is below its own seek level, whatever the work table says, so a
row with it can apply while the player forbids that need's chains, and not yet while a high number already has him go
for it. A chain that several needs' `<satisfiedBy>` rows name is one option, serving every one of those needs that is
below seek, or below the level the work table puts in its place.
It ranks ahead of its sibling chains, the chains of the needs it serves: at a decision by winning a
tie of score (they ask one query, so with none of them running they tie), and on arrival by rule
([Re-checked on arrival](#re-checked-on-arrival)). It does not rank ahead of anything else on its rung
by serving more needs, and a running sibling keeps its in-progress bonus against it. So when Bladder
and Digestion are both below seek, `relieve_both` is offered once and wins over `relieve_bladder` and
`relieve_bowels` at a fresh decision; when only one is below seek, `relieve_both` is not offered. It is
shown by the need that set its rung, a critical one first and then the earliest in the creature's own need
list (the human's: hunger, thirst, energy, bladder, digestion, hygiene, recreation, temperature), so Bladder and
Digestion both below seek read as Bladder.

Any known latrine within 300 m, free and with a way to it, is taken before a spot on the ground. The
`do` steps claim it (`claims="use"`), so one colonist uses it at a time and another passes it over
without waiting; a spot on the ground is a place, which no claim is taken on. The 300 m only ever rules out a
latrine, since the spots lie within 20 m and a fallback skips the excludes. A latrine gone or taken while he
walks to it has the query asked again; gone while he uses it, he finishes as he began. With none, 16 spots drawn
within 20 m, off the shore, are scored by distance, by how near the nearest known bio pile is, and by
how near the nearest known food is ([Relief spots sampled](#relief-spots-sampled)); a spot with a route
verdict is passed over for the next one, and with no spot left the colonist relieves itself where it
stands.

Sleep takes any known bed it can get to before the ground, at any distance (`prefer is_place` puts the ground in the
lower class), and the ground where the colonist stands when it knows none it can get to. Among beds a quality point
is worth a metre (`sleep_quality` weighed by 100 against distance by -1), so a Straw Bed (70) is taken over a
Sleeping Spot (55) up to 15 m farther. A colonist's own bed is worth another 200 m (`owned_by_self`), so he passes
nearer shared ones for it, and takes one of those when his own is farther than that or he can't get to it. Another
colonist's bed is passed over, as the evaluator does for any placed thing a step would use. He comes to own a shared
bed as he falls asleep in it, when it isn't communal and he has none
([Beds](./physical-stack-inventory.md#beds)). Packs and armour come off first
([Gear laid by to sleep](#gear-laid-by-to-sleep)). A bed is claimed (`claims="use"` on both `do` steps) from selection
until the sleep ends or the chain does, so a second tired colonist passes it over for the next bed or the ground; the ground
is a place and is never claimed. A bed crated, torn down, or destroyed under a sleeper is forgotten when he sees it
gone (vision remembers a crated item only as a crate), and the sleep's `target_gone` ends it with what it has paid
so far; he decides again. A
sleepable thing must sleep better than the ground, or the game config load fails,
since the query would send a colonist to it over the ground. A sleep on the ground starts where the colonist stands,
with no walk, unless he stands on a bed he may not use or on a blueprint, when it's the [ground beside it](#ground-beside-a-bed). One
walked to a bed is
[re-checked on arrival](#re-checked-on-arrival), so a colonist whose Energy is no longer below seek there does not
lie down.

Drinking and washing are separate chains, so a colonist low on both takes the critical one first, else
the one whose behavior is included first
([AI behavior](../design/game-systems/colonists/ai-behavior.md#ordinary_need)).

`common/sleeping_on_the_ground`, which a cow or a deer includes, has Energy with a chain whose only
query candidate is `<from place="here"/>`.

A behavior may hold a need and nothing else, as `human/temperature` does: the need is tracked and costs
mood, and nothing acts on it. Every need of the human's comes from a behavior it includes; Recreation's
is `human/enjoying_nature` ([Enjoying nature](#enjoying-nature)).

---

## Actions

An action is what a `do` step performs where the creature stands. The engine provides a fixed set of
effects in C++; an action entry is a named use of them, with the values to use, how long it takes,
whether it needs free hands, whether it may be interrupted, and when it pays.

### Primitive effects

| Effect | Does |
|---|---|
| `<restore need amount>` | moves a need by a signed amount, the creature's own or, with `who="target"`, the target creature's. `amount` is a number, or `from` names a property of what the step consumes (`nutrition`) with `scale`, or `scaleBy` names a fact of the step's target (`sleep_quality`). With `seconds` and `upTo`, it restores `amount` per that many seconds and the action is open-ended, ending when the level reaches `upTo`, where it stops exactly |
| `<consume capability count>` | uses up held units with the capability, chosen among the units in the creature's pack each time it applies; a `from="nutrition"` restore credits the nutrition of the unit used. An action that consumes is offered only while the creature holds such a unit. With `seconds`, `upTo`, and `need` the action is open-ended and runs in rounds: each `seconds`, the first after `seconds`, one round of every row in the order written; it ends when the need reaches `upTo` or a round takes nothing, or one leaves no edible unit held. The last unit may pass `upTo`, and the need stops at 100 |
| `<take>` | takes from the target into hands or pack: cuts a harvestable (its yield, its regrowth), picks up from a pile, withdraws from a storage container, lifts a packaged item. How much is the step's amount ([Amounts](#amounts)). A cut for a region's mark removes the source whatever it gives ([Colony orders](./colony-orders.md#region-marks-clearing-through-marks)) |
| `<put>` | puts what the step carries into the target: a storage container, a station's store, a blueprint's manifest, metered to what the target still needs and has room for |
| `<work rate direction>` | advances the work saved on the target, a blueprint's `workDone`, up or down, at the rate the named skill gives. The action is open-ended and ends when the work reaches its bound |
| `<craft>` | makes one unit of the station's current job at the end of a fixed-duration action ([Craft completion](#craft-completion)) |
| `<spawn def>` | creates a thing where the creature stood when the action started (a bio pile), or with `into="hands"` in its hands; with its hands full it goes where a crafted output does, the belt, then the pack, then stored or dropped. A spawn on the ground takes only a definition that is none of carryable, harvestable, craftable, and storage, since it builds no components for them. `unlessAt` names a capability, and nothing is spawned when the thing the chain last walked to has it (a relief at a toilet leaves no bio pile), even when that thing was removed meanwhile |
| `<install>` | puts the packaged item the creature carries down at its placement target and unpackages it |
| `<damage amount>` | lowers the target's condition by the amount; a target with no condition is a load error for the step's query |
| `<kill>` | ends the target creature (a `huntable` one) and leaves its yield where it fell, as a loose pile storage hauls, and completes its mark. With `workFrom="durability"` the action lasts the creature's durability over the skill's rate. It starts only beside the creature; `holds="target"` keeps the creature still while it runs. A target already gone takes nothing |
| `<wear>` | puts on the garment the creature holds, for the reason its change of clothes gives; what it clashes with comes off and goes where it goes ([Changing clothes](#changing-clothes)). A garment no longer held takes nothing |
| `<undress what>` | takes off the garment the creature has on, which goes where it goes. One no longer on takes nothing. With `what="gear"` it takes off every pack and piece of armour the creature has on instead, whatever the step's target, and lays them down beside it ([Gear laid by to sleep](#gear-laid-by-to-sleep)) |
| `<till squareMetersPerHour stubbleSquareMetersPerHour skill>` | tills the strip of a field the step acts on, from the end the creature was offered or from where its work there stopped, walking along with it ([The moving action](./ground-state-and-strips.md#the-moving-action)). The rates are those of level 10 in `skill`, the second for ground a crop was harvested from, which may be left out and is then the first. The action is open-ended and ends at the end of the strip |
| `<sow squareMetersPerHour skill>` | sows the strip of a field the step acts on, as `<till>` tills one, with the crop its field grows. It uses a unit of the seed the chain brought as it begins the ground that unit sows, and ends at the end of the strip or where the seed runs out ([Sowing](./crops.md#sowing)) |
| `<reap squareMetersPerHour skill>` | reaps the strip of a field the step acts on, as `<till>` tills one, of a ripe planting. When the work on it ends, however it ends, what it gave goes down there as one pile ([Harvest](./crops.md#harvest)) |

Giving a thought is not an action effect: a chain gives one with a `<think>` step, and a thought type
reacts to an action with its own `actionStarts` and `actionFinishes` sources, which name action entry
ids ([Thoughts](../design/game-systems/colonists/thoughts.md)). Effects apply in the order written.
Effect rows carry no `when`: an action whose effects differ is two actions.

The rows that can take nothing (`<consume>`, `<take>`, `<put>`, `<craft>`, `<install>`, `<kill>`, `<wear>`,
`<undress>`) are written before every `<restore>` and `<spawn>`, and an action that writes one after is a load error. A row
that takes nothing stops the rows after it, so an action that takes nothing pays nothing and does not
finish.

### An action entry

- `label` is what the player sees the running action called, in the task list's action line (`Wash`). An
  action a chain's `do` names, each member of a group included, has one; one without is a load error naming
  the chain, the step, and the action.
- Duration is one of `seconds`, a fixed time in game seconds (at 1x a game minute is one real second,
  [Game clock](../design/features/game-clock.md)); `workFrom="durability" skill="Harvesting"`, the target's
  durability over the work rate that skill gives, 10 a game minute untrained; `workFrom="job"`, the station's current job's work amount
  at the fixed rate of 100 work ticks a game minute, with no `skill`; or nothing, with an open-ended effect
  (`<work>`, `<till>`, `<sow>`, `<reap>`, a `<restore>` with `upTo`, or a `<consume>` with `upTo`), so the action runs until its bound.
  An open-ended action has one bound. A skill is named as the sim names it, case included.
- An action with no effect row is time alone (a dawdle, a linger, an argument): it lasts its `seconds`,
  changes nothing, and finishes, so a behavior that is only time spent needs no effect standing in. One with
  no `seconds` (a `workFrom` included) is a load error, and so is one that gives `pays` or `curve`; `hands`,
  `interruptable`, `asleep`, and `label` read as for any action.
- `hands="free"` means the action needs free hands, and the hands rules run when its chain is selected
  ([Hands](#hands)); `hands="any"`, the default, means the creature keeps carrying.
- `interruptable` is whether a running action yields to an option of the same or a higher rung; one
  that is not yields to nothing until it ends (requirement 4). A cut yields only to what outranks both it and
  `own_unfinished_work`, never to the need it is made for ([Interruptable crafts](./interruptable-crafts.md)).
- `pays="end"`, the default, applies the effects when the action completes, so an interrupted action
  gives nothing. `pays="along"` applies them as it goes, so an interrupted action keeps what it earned.
- `asleep="true"` marks the creature asleep while the action runs: as it starts it puts down what fills
  both hands, and its suspended record counts for no one else ([What survives an interruption](#what-survives-an-interruption)).
- `holds="target"` holds the creature the action is done to still while it runs: it drops what it was doing and
  starts nothing until the action is over (`hunt` holds its quarry). On a target that is no creature it does nothing.
- `motion` names the motion clip the creature plays while the action runs (`motion="work"`, `motion="sleep"`);
  left out, it plays none and stands. An item the action is run on may give its own with a `<usePose>`
  ([asset definitions](../public/data/asset-definitions.md)), which the drawing takes over the action's
  (`ecs::creaturePose`).
- `on` names the target an action works on (a capability, `storage`, `loose_item`, `packaged`,
  `clothes`, or `armour`), for action groups. A garment is `armour` when its definition says so and
  `clothes` when it doesn't.

### Paying out as it goes

With `pays="along"` a fixed-duration action pays its `<restore>` rows as it goes: each tick applies
the share earned since the last tick. A `curve` shapes it: by the fraction `f` of the action done the
creature has earned `total x f^curve`, so `curve="1"` (the default) pays evenly and a larger curve pays
little at first and more toward the end. A whole action earns the whole total and completion adds
nothing to the restores; its other rows apply at completion. Such an action has no row that can take
nothing.

An open-ended action pays at its rate as it goes, by definition: `pays` is left out or `along`, never
`end`, and it takes no `curve`. It has one bound, and its rows beside the bound apply once, at the end.
An open-ended action already at its bound when it starts does nothing and finishes nothing.

A long, low-value activity relies on this: enjoying nature restores a little Recreation over a long
time, and a colonist pulled away by hunger keeps what it gained. So does sleep: a night pays its energy
evenly, and a sleeper woken early keeps the share he slept.

### Action groups

```xml
<actionGroup id="take">harvest pickup withdraw</actionGroup>
```

A `do` step that names a group performs the member whose `on` matches its target. One food query over
bushes, piles, and storage containers is followed by one take step: the target the query picked is a bush, a pile,
or a storage container, and the group carries the action that goes with each. A group whose members do not cover
every target its step's query can return is a load error naming the ones left out. `clear` shares
`on` with `harvest` and is in no group with it; a site clear is its own chain.

### The shared actions

These are in `assets/config/actions/`, with the values the hand-written factories used. `clear` is the site
clear's own action.

| Action | Effects | Duration | Hands | Interruptable | Pays |
|---|---|---|---|---|---|
| harvest (`on` harvestable) | take | from the durability left, Harvesting | free | yes | end |
| clear (`on` harvestable) | take, clears | from durability, Harvesting | free | no | end |
| pickup (`on` loose_item) | take | 30 s | free | no | end |
| withdraw (`on` storage) | take | 30 s | free | no | end |
| deposit | put | 1 min | any | no | end |
| craft | craft | the job's work amount at 100 work ticks a game minute (`workFrom="job"`) | free | no | end |
| build | work, Construction, up | open-ended | free | no | along |
| deconstruct | work, Construction, down | open-ended | free | no | along |
| pickup_packaged (`on` packaged) | take | 90 s | free | no | end |
| place_packaged | install | 2 min | free | no | end |
| put_on_clothes (`on` clothes) | wear | 20 s | free | yes | end |
| put_on_armour (`on` armour) | wear | 90 s | free | yes | end |
| take_off_clothes (`on` clothes) | undress | 15 s | free | yes | end |
| take_off_armour (`on` armour) | undress | 60 s | free | yes | end |
| lay_gear_by | undress, gear | 60 s | any | yes | end |
| pause | none | 15 s | any | yes | end |

Deposit keeps the hands as they are because a delivery carries its goods in them. Pause is the beat between two
bursts of a low-mood behavior ([Bursts](#bursts)).

### Craft completion

The `<craft>` effect is one engine service with the rules the craft has:

- Repeated input lines in a recipe are summed, and the sum is what the station must hold.
- An input that takes any item of a group takes the one the job settled on, and a garment is made of it
  ([Recipes with a choice of material](./crafting-provisioning-architecture.md#6-recipes-with-a-choice-of-material)).
- Every input is checked at the start and again at completion; nothing is spent unless all are there.
- Inputs are spent from the station's store.
- Furniture is spawned packaged, through the deferred spawn queue, and placed by `place_packaged`.
- A tool is nobody's: it goes in a storage container within reach that takes it, else on the ground beside the station.
- Any other output goes to the crafter's hands, then belt, then pack, then is stored or dropped.
- The item-crafted event fires, the job's completed count goes up, a finished job is cleaned up, and
  the job's progress resets.

### Construction work

The `<work>` effect on a blueprint keeps the construction guards:

- A build needs the blueprint under construction and no demolish order; a deconstruct needs its demolish
  order standing and work done above 0. A teardown whose order is withdrawn before any work is on it
  clears at its next tick, with no work taken off.
- A builder arriving after completion is cleared.
- Completion fires exactly once, when the bound is crossed, whatever number of builders work the
  site, and not when a demolish order lands in the completing tick.
- A teardown begins at its first work, and no update runs in a pause, so one only ordered in a paused game has not begun;
  its refund is paid at completion.

---

## Queries

A query is three things: where candidates come from, what excludes a candidate, and a list of weighted
facts.

`score = sum over rows of (fact value x weight)`

The candidate with the highest score wins. A query is a weighting system, not a logic tree, and it is a
generic item query: food is one use of it, not its shape.

### Candidates

Candidates come only from what the creature knows: its memory, and the colony's shared knowledge where
that applies (the storage containers the colony knows, `ColonyStorageKnowledge`). A query never learns of a
candidate from the world. It may read the live state of a candidate the creature already knows
(whether a bush is regrowing, a pile's count, who holds a claim on it), as the decision does through its
regrowth callback, `LoosePileIndex`, and the claim index.

A `<from>` row names one source of candidates, and a query may have several:

| Row | Candidates |
|---|---|
| `<from capability="drinkable"/>` | remembered things with that capability, as asset definitions spell it |
| `<from kind="bed"/>` | what a declared kind of the condition vocabulary maps to (`<Kind>` in `assets/config/conditions`): things under its capability, or movers of its definition seen within the recent-sighting window |
| `<from item="Berry"/>` | remembered things of one asset definition |
| `<from yields="Wood"/>` or `yields="edible"` | remembered harvestables whose yield is the item, or whose yield has the capability (the registry's `harvestablesYielding`) |
| `<from pile="Wood"/>` or `pile="edible"` | remembered loose piles of the item, or of any item with the capability |
| `<from container="Wood"/>` or `container="edible"` | storage containers the colony knows that hold the item, or any item with the capability; each (storage container, item) pair is a candidate, so a storage container with two foods is two. An item somebody owns is a candidate of its own, by its id, apart from the shared ones it lies with. The creature's own pack, laid by to sleep, is listed too, for it alone ([Gear laid by to sleep](#gear-laid-by-to-sleep)) |
| `<from pile="tool"/>`, `<from container="tool"/>` | the same, of any item whose `toolType` is the one the option's source takes to cut; only in the query a tool's fetch names ([A cut whose tool he goes for](#a-cut-whose-tool-he-goes-for)) |
| `<from place="here"/>` | where the creature stands, as a place with no thing in it; for a step that sleeps, never a bed it may not use ([Ground beside a bed](#ground-beside-a-bed)) |
| any row with `fallback="true"` | its candidates are taken only when no candidate of the other rows survives, and no exclusion or prefer row removes them |
| `<from place="around" radius="r" count="n" minRadius="m"/>` | up to `n` points: for each, an angle and then a distance between `m` (default 0) and `r` drawn from the creature's own draws (`World::drawsFor`), and the point skipped where the creature's disc does not fit on walkable ground joined to it, clear of built walls too (a wanderer shut in draws short of the walls he knows: [Idle and player orders](#idle-and-player-orders)); with no generator nothing is drawn. In a decision the row draws once for the creature at its spot: the query asked again in the same decision (sibling chains whose first `go` asks it) answers from the same points and draws nothing, so the siblings tie, and each new decision draws afresh. A weighted query with no `weigh` or `prefer` row whose one `<from>` row this is, asked for no alternates, stops drawing at the first point that survives, since its candidates are alike and the first is as likely as any. A query only counted (`count_of`) may not have this row, a load error, since counting would draw |
| `<from place="slept"/>`, `"ate"`, `"worked"` | where the creature last slept, ate, or worked, as a place with no thing in it; no candidate while it has not, or when it can't get to it or stand there. `within="m"` leaves it out further than `m` from where the creature stands ([The place he idles about](#the-place-he-idles-about)) |
| any row with `weight="w"` | multiplies its candidates' chances in a weighted draw ([Picking](#picking-the-best-or-a-weighted-draw)); a load error in a query that picks the best |
| `<from goal="destination"/>` | the destination of the goal the work serves: a storage container, a station, a blueprint, a creature |
| `<from goal="spots"/>` | the places the goal is worked from: the builder spots of its foundation, each at its stand point; else the sides of a wall its builders may stand on, each at its stand point; else its destination's nearest walkable point ([Builder spots and station slots](#builder-spots-and-station-slots)) |
| `<from goal="strips"/>` | the open strips of the goal's field, each at the end of its open ground nearer the creature, or at the other when it has no way to that one ([Strips](./ground-state-and-strips.md#strips)) |

In a work entry's queries, an item argument may be `goal`, the item the option is for
([A work entry](#a-work-entry)).

A definition-scoped fact of a harvestable reads the definition of its yield, so a berry bush's
`quality` is the berry's.

Every query also passes over, without rows of its own, what the decision already passes over: a target
he knows no way to, by a route verdict or by lying past all the ground he can get to ([AI behavior](../design/game-systems/colonists/ai-behavior.md#what-a-colonist-can-get-to)),
a source that is regrowing (a goal's blocker excepted) or exhausted, a target not joined to the creature on the nav mesh, a
packaged storage container as a source or destination, a target claims take against the creature
([Claims and the query](#claims-and-the-query)), and what somebody else owns: a loose or stored item always, and a placed
thing (a bed) when the step names a `use` claim, so a behavior that is about somebody's bed without using it can still
draw it.

### Facts

A fact is one number about this candidate, for this creature, at this moment. Facts are an enumerated
set provided by the sim in C++, like the condition terms, and each declares its range and its scope:
definition when it depends only on the candidate's asset definition and the creature, item when it
depends on the one thing. A fact may take one argument, as a condition term does (`contains(meat)`).

A fact the sim declares and nothing answers has no value. A `weigh` or `scale` row on it gives every
candidate the same 0. An `exclude` or `prefer` row on it would draw its line on a value the sim does not
have, so the query walks nothing and answers that the fact is not answered, naming the row; a counted
query answers the same, and a row's `when` does not change it. The load logs each row that reads such a
fact.

The values a fact reads from tuning are in `assets/config/facts/`, never in C++:

```xml
<facts>
  <fact id="on_shore" within="1.9"/>
  <fact id="waste_nearby" within="8"/>
  <fact id="food_nearby" within="15"/>
  <fact id="sleep_quality" ground="0.5"/>
  <fact id="on_blueprint" within="0.6"/>
</facts>
```

Every fact is also a condition term of the same name taking a target (`built_by_self(target)`), so a
low-mood behavior's roll multiplier can read what its query weighed. The sim declares these terms; a fact
the conditions files declare keeps their declaration, and one the sim answers must be declared there as a
Number of one target, else the load refuses it. [Low-mood behaviors](#low-mood-behaviors) says what they read.

| Fact | Scope | Range | Meaning |
|---|---|---|---|
| `distance` | item | 0 m and up | straight-line metres from the creature |
| `held` | item | 0 or 1 | another task holds a claim on it that does not take it from this creature (food held by a less urgent eater or by work) |
| `on_shore` | item | 0 or 1 | a place within the tuned distance of water, that distance included; 0 on a thing |
| `waste_nearby` | item | 0 to 1 | at a place, how near the nearest remembered waste thing (a bio pile) is: `1 - d/r` for the nearest at distance `d` within the tuned distance `r`, so 1 right on one and 0 at `r` or beyond, however many there are; 0 on a thing |
| `food_nearby` | item | 0 to 1 | the same for the nearest remembered edible thing, within its tuned distance, at a place; 0 on a thing |
| `on_blueprint` | item | 0 or 1 | a place nearer than the tuned distance to anything planned and not built: a foundation, a wall, or an item waiting to be set up, whoever has seen it, since it's the player's order; 0 on a thing |
| `is_place` | item | 0 or 1 | the candidate is a place (`here`, `around`, `slept`, `ate`, `worked`) rather than a thing |
| `idle_place_distance` | item | 0 m and up | straight-line metres from the candidate to the place the creature idles about ([The place he idles about](#the-place-he-idles-about)); 0 while it has none |
| `sleep_quality` | item | 0 to 1 | how well the creature sleeps there: the tuned ground value on the ground, the sleepable capability's `quality` over 100 at a sleepable thing (a Straw Bed's 70 reads 0.7), 0 at a thing that is not sleepable |
| `below_destination` | item | 0 or 1 | for a storage container candidate, its priority for the goal's item is strictly below the destination's rank, which is the destination's priority, or above every priority while the work refills it to its minimum or its category's (`destinationRank`), and a rule of the destination names the item or the work refills it; for one somebody owns, 1 whatever the priorities and the rule (`ecs::mayPull`); 0 for the destination itself; 1 for any other storage container when the destination is not one (a craft's station, a build site) |
| `quality` | definition | 0 to 1 | the edible capability's `quality` normalized: the asset writes it from 0 to 100 ([Quality](../design/game-systems/world/entity-capabilities.md#quality)) and the fact is that over 100 (a berry's 50 reads 0.5); 0 for a definition with no edible capability |
| `liking` | definition | -1 to 1 | the creature's like or dislike of this kind of thing ([Thoughts](../design/game-systems/colonists/thoughts.md#recalling-old-thoughts)) |
| `against_diet` | definition | 0 or 1 | the thing holds something against the creature's diet (a vegetarian and meat), by ingredient tags on definitions; it is weighed, never excluded on |
| `contains(tag)` | definition | 0 or 1 | the definition carries the ingredient tag |
| `eaten_recently` | definition | 0 to 1 | the share of the creature's recent meals that were this kind of thing |
| `freshness` | item | 0 to 1 | 1 fresh, 0 spoiled |
| `maker_opinion` | item | -1 to 1 | the creature's opinion of who made it, 0 when nobody did or the maker is unknown |
| `fits_meal_time` | definition | 0 or 1 | the definition's `meal` tag names the meal of the hour, by the meal hours in the condition vocabulary |
| `comfort` | definition | 0 to 1 | how comfortable a thing is to sit on, the `comfort` of the definition's sittable capability over 100; 0 for a thing that is not sittable, and for a place |
| `opinion` | item | -1 to 1 | for a human candidate, the creature's opinion of them |
| `mood_source` | item | -1 to 1 | for a human candidate, how much of how the creature feels right now is about them, and which way: the held mood effects whose thought has that human as its subject, as a share of all it holds, below 0 when they have lowered its mood and above 0 when they have lifted it |
| `human_mood` | item | 0 to 1 | for a human candidate, their mood over its 100 points; 0 in a row for any other candidate or a human with no mood |
| `sleeping` | item | 0 or 1 | for a creature candidate, 1 while its action is an `asleep` one (a sleep), so a social behavior's target query passes over a sleeper with `<exclude fact="sleeping"/>`; 0 awake, and for any other candidate |
| `went_to` | item | 0 or more | for a creature candidate, the landed bursts of the asker's episode in bursts whose walk went to it, so a burst's walk leans away from whoever has had most with a negative weigh; 0 with no episode in bursts, and for any other candidate |
| `latest_target` | item | 0 or 1 | for a creature candidate, 1 when the latest landed burst of the asker's episode in bursts went to it, so a burst's walk stays with whoever he is on with a positive weigh; 0 otherwise |
| `gave_up_on` | item | 0 or 1 | for a creature candidate, 1 when the asker's episode in bursts gave up on it since its latest burst landed (a walk after it that did not close, or a spell it did not see begin); 0 otherwise |
| `owner_opinion` | item | -1 to 1 | the creature's opinion of the thing's owner, 0 when unowned |
| `has_owner` | item | 0 or 1 | the thing has an owner |
| `owned_by_self` | item | 0 or 1 | the creature owns it; weighed by how much farther its own is worth walking for |
| `owner_present` | item | 0 or 1 | the owner was seen beside it within the recent-sighting window |
| `built_by_self` | item | 0 or 1 | the creature built it |
| `flammable` | definition | 0 or 1 | the thing burns |
| `colony_stock` | definition | 0 and up | how many of this definition the colony knows it holds |
| `destination_distance` | item | 0 m and up | straight-line metres from the candidate to the destination of the goal the work serves, so `distance` and this weighed alike rank by the whole trip; 0 outside work |
| `trip_seconds` | item | 0 and up | for work that fetches the goal's item, what getting it from the candidate costs, in game seconds, walk and work together ([What a source costs](#what-a-source-costs)), and for work that tills, sows, or reaps, the walk to a strip for the ground it has open; 0 for any other asker |
| `storage_distance` | item | 0 m and up | straight-line metres from a strip of a field to the nearest shared storage container; 0 with none, and for any other candidate |
| `past_ripe` | item | 0 or 1 | whether what stands on a strip of a field is past ripe and losing its yield; 0 for any other candidate |

Context goes into facts, not branching. Eggs in the morning is a `meal` tag on the egg's definition and
one fact, `fits_meal_time`; no query asks what hour it is.

### Rows

- `<weigh fact by>` adds the fact times `by` to the score. `by` is a signed number. It may carry one
  `when` for a one-off (`<weigh fact="comfort" by="3" when="need(energy) &lt; 30"/>`).
- `<exclude fact>` removes a candidate whose fact is above 0; `above="v"` or `below="v"` moves the line
  (`<exclude fact="distance" above="15"/>`). An exclusion on a definition-scoped fact removes every item
  of that definition at once. It may carry one `when`.
- `<prefer fact>` splits the candidates in two classes by the same line an exclusion uses: a candidate
  that the row would exclude ranks below every candidate it would keep, whatever their scores, and is
  picked only when no kept candidate survives. A query's prefer rows apply together: a candidate kept by
  every one is in the upper class, and one any of them would exclude is in the lower.
- `<scale trait fact by>` multiplies that fact's weight by `by` for a creature with the trait. Several
  scale rows that match multiply together. A trait the trait registry lacks is a load error, as it is in
  a condition.

A row's `when` is asked each time the query is asked, about the creature it is asked for, by the
decision and by the chain runner alike. A query asked with no world to read reads every row's `when` as
Unknown, so a conditional row does not apply. The rows that apply are the query for that evaluation: a
row that does not apply weighs nothing, removes nothing, and bounds no search. What the evaluator keeps
between evaluations (a definition's terms, a recorded wait) is kept only while the same rows apply. An
`exclude` or `prefer` row on a fact nothing answers makes the query answer that the fact is not answered
whatever the row's `when`. A query takes at most 64 rows with a `when`; more is a load error.

A query weighs `distance` with a negative weight or excludes it above a bound, on a row with no `when`;
one that does neither is a load error, since nothing would end its search (see
[Evaluation](#evaluation)). Weighing `trip_seconds` with a negative weight does as well for a query that only
work sources name, each of work whose first action takes from its source or whose source is a strip, or that is the first
walk of the fetch work on a strip begins with (`seed_to_get`), and of nothing else: any other asker has no trip to cost, so
naming one there is a load error too. A query only counted (`count_of`), which no `go` step, work `<source>`, or
low-mood `<target>` names, ranks nothing and is exempt.

`<prefer fact="held"/>` is the food rule of [Task claims](./task-claims.md#need-chains-claims): free
food first at any distance, held food only when no free food is known, and food that is taken never.

### What a source costs

A colonist picks where to get goods as a person would, by the walk and the work together. One sum,
`queries::tripCostSeconds` (`libs/sim/queries/SupplyTrip.h`), prices every source of an item for a goal. The
source queries score their candidates by it, as the fact `trip_seconds`, and the decision compares a cut, a loose
pile, and stored goods by it ([Batching](./task-claims.md#batching)).

    gives   = min(wanted, what the source holds)
    out     = walk to the source + takes needed for `gives` * time a take takes
    seconds = (walk to the tool + out * wanted / gives + walk in) - walk straight in, when he already carries some
    cost    = seconds * (1 - lean) for goods already harvested, seconds for a cut

- `wanted` is what the goal still needs, no more than he can carry or the storage container has room for. While a
  storage container's minimum is short, every source for it is weighed for the shortfall, though what he picks of
  loose or stored goods is still a full load, or the shortfall alone while a storage container of a higher level would take
  the rest from where it lies: a cut goes for no more than the minimum, and a pile's walk spread over all the room would pass
  for the cheaper trip.
- The shortfall is net of what others are bringing, so it drops when one of them sets out. That never reaches a colonist
  already on his way to a source: the work he is on stays offered for what he has promised and has yet to lift
  (`promisedBeyondCargo`), though others cover all of it, and he weighs every source for no less than that. Where he
  promised little because his source holds little, he weighs them for what is still wanted, so one stray log does not
  hold him from a full load. For a storage container's minimum, a named item's or a category's, that is what the minimum
  still lacks; once others' promises cover the rest of it he weighs them for what he promised alone, though the container
  has room for more. He turns only for a source that can give him something and whose trip is cheaper by the
  in-progress margin, or when his own is gone or can give nothing. While he is on a haul, a cut is still weighed for the
  shortfall alone, all it would bring.
- A source with less than that is charged as if the rest took more like it, so one stray log does not pass for a
  full load.
- A pile holds what is on it, and a storage container everything in it (for a pull, what stands above its minimum),
  less what others have claimed. A loose thing he remembers that nobody has counted, a stone the world scattered, holds
  the one unit (its `<carryable quantity>`) a pickup lifts. A plant holds the mean of its pool (`totalResource`), or one
  cut's mean yield when it has none: a colonist knows what a Woody Bush gives, not what is left on this one.
- He claims of an uncounted thing no more than the one unit, so a second colonist sees the rest still wanted.
- A source whose tool he goes for first ([A cut whose tool he goes for](#a-cut-whose-tool-he-goes-for)) costs the walk to
  the tool as well, once however many sources fill the trip, and its walk out is from where the tool lies. With goods in
  hand, coming back for such a source later is priced without that walk, so he brings the goods in before he goes for a
  tool.
- A pickup or a withdraw takes its action's seconds. A cut takes the plant's durability at his own work rate, so a
  skilled woodcutter walks past a pile sooner. The work already done on a part-cut plant comes off, so of two alike the
  one with less left is the cheaper.
- Walks are straight lines, at his speed, in game seconds: 30 a metre at 2 m a second.
- With goods in hand for the same goal, the walk he makes anyway is taken off, so a source on the way costs next to
  nothing.
- With goods in hand for a storage container, a source of any item for that container joins the load only while the walking it adds
  is within `SupplyReading::mostAddedSeconds` (`queries::joinsLoad`), which comes from
  `PriorityConfig::calculateMostAddedMeters`: 100 m, and down to 23 m once his load covers all the container is short of, of
  each kind in it and of the item asked for (`coveredShare`, the largest share of them). The limit doesn't hold for food
  and tools added to a load of nothing else. The
  query ranks a source past that only when none is within it, so a far one that costs less a unit hides no near one, and with
  none near enough it is still the pick. A pile with more of a kind he has none of than he can lift beside his load
  (`SupplyReading::mostLifted`), and could lift with it down, is ranked with those past the limit, so it hides no small one on
  his way that costs less to add than the big one costs to come back for. Once one within it is found the search goes no farther out than another could be.
  `rankGatheringLegs` puts a cut and a pile in the same order and adds from neither past the limit, and coming back is priced
  from the sources within it alone (`returnTripPerUnit`): the picks, and where a pick was refused or did not fit his arms,
  the cheapest to come back for of them all, with what the player and his work favor it by and without
  (`QueryResult::cheapestBack`), which the search looks for among those it passed
  by too. The source he is on his way to may add 100 m and the in-progress
  margin whatever the container is short of by then (`keptMarginSeconds`), so neither goods others take on nor a way round
  something turns him back.
- The lean is `<HarvestedLean><share>` in `priority-tuning.xml`, 0.2: harvested goods count a fifth less than their
  time, so they win a close call and nothing more.

For a colonist with no skill, goods wanted where he stands, and a Woody Bush (one Stick a cut, 240 s, 3 to 5 on it):

| Choice | Wanted | Goods already harvested | The cut | Takes |
|---|---|---|---|---|
| a pile of 4 at 20 m, a bush at 5 m | 1 | 984 | 540 | the bush |
| the same | 4 | 984 | 1,260 | the pile |
| one Stick at 5 km, a bush at 1 m | 1 | 240,024 | 300 | the bush |
| one loose Wood at 5 m, a tree at 20 m | 4 | 696 | 12,000 | the loose Wood |
| a pile of 4 at 120 m, a bush at 50 m | 4 | 5,784 | 3,960 | the bush |

A source farther from him than the work distance limit (2 km, `ecs::kWorkDistanceLimitMeters`) is none of his,
whatever it holds. For a haul that only stocks a storage container, one more than 50 m from that container is none of his
either (`QueryRequest::sourcesNear`, from `PriorityConfig::getStockingMeters`): one that refills a minimum has no such limit,
nor have piles of what the player marked or ordered (`QueryRequest::neededFromAfar`, from `Goods::askedFor`) or of
seed a field lacks (`isAwaitedInStorage`), nor the pile he is on his way to.
The refusal is counted as too far, and it changes with the minimum, so the kept answer is stamped with it.

What else a source query weighs, and the player's [priority](../design/game-systems/colonists/priority-config.md#work-priority)
for each source's row, count between a cut, a pile, and stored goods too. Both are seconds of trip that come off the
finished cost (`queries::weighedCostPerUnit`): a marked tree is worth 9,000 against a pile as it is against another tree,
and one step of priority 360, the 12 m of walking at 2 m a second it is worth in the score. They are taken off once, never
inside the sum, where they would count again for every source the trip needs.

The cost is a unit's, so the seconds are spread over units, the same number of them for every source compared: what the
largest of the trips is for. The trips are for different amounts while he is on a haul that promised more than the minimum
still lacks, as a cut beside it brings the shortfall alone. Spread over its own units the smaller trip would gain more from
the same seconds: two rows on one number would change what he picks, and a marked tree far off, asked for two Sticks, would
turn him from the ten he is on his way to. So a crafter with Fell trees at 9 and Supply at 1 fetches stored Wood with a tree
up to 96 m nearer when each trip is for as much, and a trip for fewer units than the largest gains less than that.

It is no time he saves. The source he would come back for is picked by the same rule, and whether to add one more source
before walking in then compares what the two take him, the bare trips. Two plants of different rows giving one item inside
one query are passed over when forbidden but not weighed by priority; no item has two such sources today.

While he walks to a source, another source of the same goods for the same goal counts for no better a number than the one he
is on (`priorityPointsOf`): a cheaper trip or a mark still turns him, a priority never does. That holds for a pull between
storage containers too, which is weighed against a cut or a pile by score. So where he gets goods, a number the player
changes counts from his next trip, while a kind of work switched off stops at his next decision, and its number then holds
nothing else back.

### Picking: the best, or a weighted draw

A query picks in one of two ways, stated on the entry.

- `pick="best"`, the default: the highest score wins.
- `pick="weighted"`: every surviving candidate has a chance, and a higher score makes it likelier, not
  certain. Each candidate's chance is in proportion to its score less the lowest surviving score, plus
  1, so the worst candidate still has a small chance and the best has the largest; with no weigh rows
  every candidate is as likely. A `<from>` row's `weight` (default 1) multiplies the chance of each candidate it
  gives, so a list of rows can be a list of places with a weight each. The draw is one of the creature's own (`World::drawsFor`), so
  the same game gives the same pick.

A weighted query draws from a set, so it cannot stop at the first winner. It must exclude `distance`
above a bound, which keeps the set small, unless every one of its `<from>` rows is `place="around"`, whose radius
is the bound, or names a last place (`slept`, `ate`, `worked`), which is one candidate; and it draws from at most the 16 best candidates. One that does not bound distance is a load error.

### Creatures differ through facts, traits, and their behaviors

Per-creature differences come from the facts reading the creature (its likes, its opinions, its meals),
from traits scaling weights, and from the behaviors a creature includes: a vulture's feeding behavior
has its own food query, weighing `freshness` by 0 or below it, where a human's weighs it up.

### Evaluation

The case to design for is a creature that knows 10,000 edible items (`Memory::kMaxWorldEntities` is
10,000). A script called on each of them per decision is what this design avoids.

1. Score definitions, not items. The terms whose facts are definition-scoped are computed once per
   definition and cached per creature, query, and goal (so a source query asked for several goals keeps a
   wait for each, and what is kept for a goal goes once the goal is removed, as what is kept for a creature
   goes with it), stamped with what they read (the creature's likes, its meal record, the meal of the hour,
   its traits), and recomputed only when a stamp moves. An exclusion
   on a definition-scoped fact removes every item of that definition before any is visited, and the
   work gates that depend on a definition (room to carry its yield, the tool to cut it, a storage container's room
   for it) are answered there, before any of its items is visited. A gate may answer with a way point, the place he
   goes first for that definition's things (where the tool for them lies): their `distance`, their `trip_seconds`, and
   the request's limit then measure the whole walk by way of it, and their nearest-first walk goes out from it rather
   than from him, so a tree 50 m off by the axe costs a handful of visits and not every tree between.
2. Walk nearest first and stop early. Candidates are visited nearest first through a spatial index per
   definition over what the creature remembers, kept at the same remember and forget points as
   `Memory::worldEntitiesByDef`. Because the distance weight is declared and every other fact has a
   declared range, the engine knows for each definition the best score an item of it could reach apart
   from distance: its cached definition terms plus, for each item-scoped fact, the larger of the weight
   times the range's ends (a place fact reads 0 on a thing, so it adds nothing). That bound less the best
   score found so far, divided by the distance weight's size, is the farthest an item of that definition
   could still win from. A query that weighs `trip_seconds` is bounded the same way: the definition's yield, pool,
   and cut time give the least a trip to one of its items could cost with no walk, and the least a metre adds. What a
   part-cut thing costs less than that bound allows, so the few there are are asked before the walk. What a
   pile holds is known only once it is read, so the bound takes every pile for a full load; the walk reads what lies in
   each pile it comes to, once a decision, and passes by one whose own trip, with all that lies there his, can't beat
   the best found, before it asks about claims or reach. The walk passes over an item beyond its definition's horizon and ends when the next
   candidate is beyond every horizon. A definition with few occupied cells has them all opened at once; one
   with more is walked outward from the creature in rings of cells, until looking costs more than opening
   every occupied cell left. A prefer row's lower class is walked only until the upper class has a
   survivor.
3. Per-item facts only for survivors. An item-scoped fact other than distance is read only for a
   candidate inside its definition's horizon that no exclusion removed.
4. Keep a chosen target. A creature heading for a target a query chose keeps it while it is valid; a
   query is not run again at every decision. It is run again when the target fails (gone, a route
   verdict, claimed against it) or when the step that uses it starts again. A `meal` amount is sized
   again at every decision that keeps the task, and its source claim follows. When a query is run with
   the target the creature heads for, that target is asked first and taken alone when it survives in the
   upper prefer class, or in the lower class when nothing of the upper class survives. A work entry's sources
   are the exception. A cut's tree he heads for is asked first as if it stood nearer by the in-progress margin (the
   margin's worth in metres of the distance factor, 10 m), and the walk goes on, so another tree
   takes the cut only by beating it by more than the margin.
   A pickup's pile and a withdraw's storage container
   hold by the same margin (`turnsFor`): the query is asked afresh, and again for the one he heads for only when it
   picks another, and one that would give him nothing never takes over. Between a cut, a pile, and stored goods, the leg he is walking to has the
   same margin. A blocker and a builder spot are kept.
5. Straight-line distance for scoring. Reach is the component-label compare; a route is asked only for
   the winner, or, for a need, for the nearest few survivors at once through the nearest-of route
   request. The request names only candidates in the winner's prefer class whose score apart from distance
   equals the winner's, so a nearer but worse source never wins the race on its shorter walk. The claims move to the
   candidate the route reached, and a reached candidate taken in the meantime ends the task. A round
   whose nearest few are all sealed asks the next few at the next decision.
6. Wait when everything is passed over. A query whose every candidate was passed over (regrowing,
   verdicts, not joined, taken) records a wait, and is not walked again until something it read changes:
   the creature's memory, the earliest regrowing source ready, a storage container or what it holds, the creature's
   verdicts, the request, the colony's claims when a candidate was passed over as taken by one, the mesh's
   connectivity when a candidate was passed over as not joined, and where the creature stands (its exact
   position when the query has place rows or an `exclude` row on distance, or left something out for being past
   the work distance limit, else the connectivity component it stands on). The request it reads is the goal (its id, destination and the destination's position,
   item, priority, and spots), the claim reading's kinds, tiers, and the creature's own excluded claims, the
   traits, and the kept target. It does not read the units the step wants: a candidate is passed over for
   claims only when nothing is left once the takers' claims are counted, which reads quantities and claims,
   never the units wanted. No wait is recorded when the query has a `<from kind>` row naming a mover (a
   sighting moves no memory version), when a passed-over candidate was a pile read by its live count, when
   an exclusion on `held` removed a candidate, or when a work gate turned a definition away, since no stamp
   covers those. The room a work gate goes by is part of the request, so a wait recorded for a cut asked as with
   empty hands is not taken for the answer once his hands are full.
7. Answer once per decision. A source's reach answer is shared by every query and work entry that asks
   in the same decision; each pile is offered to one goal only per decision; the colony's storage
   containers are listed once, and listed again only when something the list reads has changed: a
   storage container built, destroyed, packaged, or placed, what one holds, its rules, where it stands,
   its room to stand, or what the colony's members remember. Every write to a storage container in
   place says so (`storageChanged`), the
   rest show in the component pools' revisions, so a read after a deposit in the same update sees it.

   The candidate memo walks each remembered definition once per decision. The queries of one decision that
   read a definition (every goal's pile query for an item, every goal's cut of the things yielding it, a need's
   query over the same food) share one walk of its things nearest first, by distance and then key, from where the
   creature stands; each query then takes from that order what its own rows, gate, claims, goal, kept target, and
   horizon let through, so it answers exactly what it would asked alone. The walk is made only as far as some
   query has asked: a cell is opened when a query needs what it can hold, so a shared walk opens at most the cells
   the longest of its queries would open alone, and a query asked alone opens the cells and visits the things its
   own horizon reaches. The memo is keyed by
   the definition and holds for one creature at one position over one memory version; the decision starts a new
   one as it starts, beside its route ends and regrowth answers, and any request from another creature, place, or
   memory version starts a new one too. What the walk shares is where things are, never what a query reads of
   them, and no walk draws: a query drawing `around` points draws them as it would alone. Its walks are kept and
   cleared, never freed.
8. No allocation in the steady state. The walk, the definition cache, and the results use scratch
   buffers the query system owns and reuses across creatures. Results are in a total order: a fallback
   candidate after every other, then the prefer class, the score, the distance, the offset from the creature,
   the definition, the item, the row, the candidate kind, and last the identity (`TargetIdentity`, whose
   alternative is the kind): a thing's place key (column, row, definition, sheet), a storage container's
   place key and entity, a mover's or a destination's entity id, a builder spot's or wall side's index, an `around`
   point's draw index. Nothing depends on hash or view order.

### Claims and the query

A query run for a step that names a claim passes over every candidate whose claims take it from this
creature, the way it passes over a route verdict, with no row of its own: a use target another task
holds, a pile or storage container with nothing left once others' source claims are taken out, a station slot or
builder spot another holds, a storage container with no room for the item once others' inbound is counted. The
creature's own claims, its task's and its suspended records', are left out of what it reads (`ClaimExclusion`), so its own
claim never reads as taken (colony work requirement 3).

For food the line between taken and held follows the holder, as [Task claims](./task-claims.md#need-chains-claims)
says. An eater is a holder whose option serves the same need on a rung no lower than this creature's
option: an eater takes the food, and anything else only holds it, which `held` reads. The holder carries
the needs its option serves: a query for an option serving a need reads a holder of food as taking it only
when that holder serves one of the same needs on a rung no lower; a query for any other option (work, idle,
an order) reads every holder of food as taking it.
Gathering food serves no need. Anything that is not food (a bed, a latrine, a tub, a pile of wood) any other
holder takes, as the first paragraph says.

A candidate passed over this way is not lost from the decision trace: the first one in score order that
ranks ahead of every candidate offered becomes the option's Reserved row, naming its holder. A pile or a storage
container's goods taken whole rank there by what they would give him were nobody else to take from them
([Task claims](./task-claims.md#reserved-rows-and-option-dedup)).

---

## Chains

A chain is a straight list of steps, each performed once. A step is one of an enumerated set of step
kinds provided in C++. A leg is a `go` step and the `do` step after it.

| Step | Does |
|---|---|
| `<go query="..."/>` or `<go to="..."/>` | walks to the target a query picks, or to a target the option already has: `target` (an order's or a low-mood behavior's), `source` (the work option's source), `destination` (the goal's destination) |
| `<do action="..."/>` | performs an action, or an action group's member for the target, where the creature stands; `on` names the thing it works on when that is not the step it walked to (`on="destination"`); `when` skips it when false as it is reached |
| `<have item="..." fetch="..."/>` or `<have capability="...">` | a goal: met when the creature carries the option's planned amount of the item beyond the cargo it was handed, or for a packaged target, carries that one thing, or the packaged thing is already at its placement target and the work is not a mark's, which carries it off; otherwise it runs the named chain, which gets it |
| `<have item="seed" fetch="..."/>` | a goal: met when he carries the seed his strip takes beyond what he held when it was offered, or it takes none, the field having enough to its credit; otherwise it runs the named chain, which gets it. Only in a chain in `work/` ([Sowing](./crops.md#sowing)) |
| `<have tool="source" fetch="..."/>` | a goal: met when he has the tool the option's source takes to cut in a hand, on the belt, or in the pack, or it takes none; otherwise it runs the named chain, which gets one. The first step of a chain a work entry names, and nowhere else ([A cut whose tool he goes for](#a-cut-whose-tool-he-goes-for)) |
| `<think thought="..." to="self"/>` | gives a thought to `self`, `target` (a creature with a mood), or `witnesses` (every other creature with a mood that sees the step; a sleeper sees nothing) |
| `<need id="..." change="..."/>` | moves one of the creature's needs by a signed amount |
| `<drop/>` | sets down what the chain's steps took, by the drop path (a storage container within reach that takes it, else a pile); `to="ground"` leaves it a pile where the creature stands, whatever storage container is within reach |
| `<run chain="..."/>` | runs another chain as this step; chains nest |
| `<leave_colony/>` | ends the creature's colony membership; the engine walks it to the edge of the simulated area and unloads it there |

A `do` names an action entry or an action group; one that does not exist is a load error. Taking a
thing and damaging one are actions, so they are `do` steps with the action's duration, hands, and
arrival rules.

A `do` may carry `when="<condition>"`, asked of the creature once, as the step is reached: false or
Unknown skips the step (Unknown with a logged warning naming the chain, the step, and the condition), which starts no action and lets go of the claims it names (they are taken with
the chain's, as any later step's are), and the chain goes on to its next step; a chain whose every step
is skipped finishes. The condition is read at load as a row's is: one that does not parse, one naming
`target` (a step's condition is asked of the creature alone), or one reading the query engine
(`count_of`, a fact) is a load error, and `when` on any other kind of step is refused. Oversleep's sleep
is one: `<do action="sleep_until_rested" when="need(energy) &lt; 100"/>`, so a rested colonist only
lies in.

A `do` that starts takes again the claims it names: two steps naming one claim on one target hold it as
one claim, which the first lets go of as it ends, so the second holds what it names as it begins (a bed
slept in, then lain in, stays the sleeper's).

A take step that starts with the goods already held completes as having lifted what is carried, and
the chain goes on to its deposit leg.

### Ending a step

A `go` ends on arrival, and a need's chain asks again there what started the trip before its next action
starts ([Re-checked on arrival](#re-checked-on-arrival)). A `do` ends when its action completes, or, for an open-ended action, when the
action's bound is reached. A step also ends on the events the engine reports for it, written as
`<ends on="..."/>`: `held_gone` (what the creature holds for the step is used up), `target_gone` (the
target no longer exists or is no longer where it was), `target_left` (a creature target walked
away), or `target_asleep` (a creature target's action is an `asleep` one, asked of a `go` alone, as the walk
begins and on the way, so a walk that would arrive at once ends as one on the way does; on any other step it is a
load error). A `do`'s `target_left` may carry `beyond`, metres above 0: the creature has left once it is
farther than that from him, out of earshot, rather than once it moves from where it stood as the step
began (Vent's and Argue's `<ends on="target_left" beyond="5"/>`); `beyond` on any other event or step is
a load error. A step never ends on a condition.

A `go` to a creature target sets off toward where it stands, not where it was drawn (a burst's walk after
its target has moved), follows it, and arrives beside it: within `kActionReachMeters` of its edge,
the two creatures' radii apart, since two creatures push each other apart and neither ever reaches the
other's own spot. The distance is a straight line, so he may arrive beside a creature with a thin wall
between them.

`<go to="target" follow="false"/>` (or `<go query="..." follow="false"/>`, its query drawing a creature) does not follow: the
walk is to where the creature stands as the walk sets off, and arrives beside that spot whatever the
creature does meanwhile. The place is then what the chain acts at, and the creature walking on is no end
of it (Spread gloom mopes where he arrived, and whoever sees him there is gloomed), so a `do`'s
`<ends on="target_left">` after such a walk in the same chain is a load error. `follow` is `true` when
left out; any value other than `true` or `false` is a load error.

A low-mood episode whose drawn target is a creature that has died or been unloaded is over unfinished, at the runner's next tick, whatever step it is on: no further step runs, so no thought is
given to nobody, and it gives no relief, but for a behavior in bursts, which gives its relief for the
bursts that landed ([Bursts](#bursts)).

### Re-checked on arrival

When a need's chain ends a walk (a `go` finishes where the creature walked to), and before the action after it
starts, the engine asks what started the trip again. It offers the options of that chain and of the chains of the needs
it serves, ranked as the decision ranks them, with the target the creature walked to kept:

- Still needed. When the chain's option is not offered, since no need it serves is below seek with a row that
  applies, the chain ends there, its action does not start, and the creature decides again at once.
- Which row fits. When another chain of a need it serves ranks first and its first `go` takes where the creature
  stands (the thing it walked to, or the place, when that `go` asks the query that drew it), that chain starts in its
  place and acts there in the same update, with no second walk. One that cannot start leaves him his own chain as it
  was, acting in that update, with no refusal on the spot he stands at.

Otherwise the action starts in the update the walk ends. Nothing else is offered at that moment, so no option takes the
creature at arrival that a decision a moment earlier would not have given it; once the action starts, the next decision's
switch gate applies to it as to any action. The chain's steps stay a straight list: the re-check is the engine's, never a
step or a `when` on one.

Relief meets both needs this way: a colonist sets out on `relieve_bladder`, Digestion crosses seek on the way, and where
the walk ends `relieve_both` ranks first, since there the sibling serving more of the needs that seek ranks ahead of the
arriving chain's in-progress bonus, and acts at the same spot. A need something else
met on the way is not acted on.

Work and idle chains are not asked again on arrival; the checks on their targets, their claims, and their action's start
answer what changes on the way ([How the runner reads a step](#how-the-runner-reads-a-step)).

### When a target is resolved

A step that needs a target runs its query when the step starts, not when the chain is chosen, because
the world may have changed in between. Two kinds of target are resolved at decision time instead: the
first step's, because the AI ranks options partly by distance and must know the chain can be started
at all, and every target a step names a claim on, because claims are taken at selection
([Claims on steps](#claims-on-steps)). For a work option that is its source and its destination. A
chain whose first step finds no target is not offered, except as below.

A chain whose query finds nothing but a `<from place="here"/>` candidate runs where the creature
stands, so a relief or a sleep with no better place falls back to the ground.

#### Ground beside a bed

A Sleeping Spot is flat, so a colonist refused there is already standing on it, and `<from place="here"/>` would have
him lie in it after all. So in a query that also looks for beds, asked for a step naming a `use` claim, "here" isn't
ground while the creature's disc touches the body or a use area of a placed bed that is somebody else's or that
somebody else is using. The candidate is then the nearest ground clear of every bed and of everyone asleep or on their way to lie down:

1. straight out from where he stands, up to 4 m, with nothing his disc can't pass in between, so not across a wall. Room
   to lie clear (0.95 m) comes first, then room to stand. The walk may end 0.4 m short, so both are measured with that added.
2. failing that, room to lie clear up to 20 m off, anywhere joined to where he stands.

It's a place like any other: it's walked to, kept while he walks, and left out once a route to it has failed. With no such
ground he has nowhere to sleep, and asks again at his next decision.

A blueprint is kept clear of the same way: a foundation, a wall, or an item waiting to be set up within 0.95 m of where he
stands, so that some of him would lie on it. He then looks for ground as above, with room for all of him clear of everything
planned, out of every doorway, and with no wall, locked door, or door he doesn't know in between. With none within 20 m he
sleeps where he stands, blueprint or not. Beside a bed he may not use, he goes to the ground he would go to with nothing
planned, and looks again in this way only when that ground is on a blueprint. Nothing is drawn at random for it. A place to
sleep or relieve himself is kept while he walks there, and a sleep is kept until it ends, so what the player plans there
meanwhile doesn't turn him away.

Furniture is kept clear of too: with the body of an installed item within 0.95 m of where he stands, he goes to the nearest
ground within 2 m, straight out and in the same room, where all of him is clear of every item, sleeper, wall, and blueprint.
With none he lies where he stands.

### Claims on steps

A `do` step names the claims it holds with `claims`, from the claim kinds of
[Task claims](./task-claims.md#claim-kinds): `use`, `source_quantity`, `slot`, `inbound`, and
`in_flight`. Each kind keys on what that document says it keys on: use and source quantity on the
step's target, a slot on the goal's destination (numbered with the builder spot when the option's
source is one), inbound on the destination, in-flight on the root goal and the item. Use is for a
target taken whole (a harvestable, a packaged item, a creature) and source quantity for a pile or a
storage container, so a step whose query can return either names both, and its target holds the one that fits it.

- Every claim a chain names, in its own steps and in the chains its unmet `have` steps would run, is
  taken when the option is selected, in the same update, through the claim index, so a creature
  deciding later in that update sees it (colony work requirement 2). A `have` met at selection takes
  none of its fetch chain's claims.
- A claim on a later step is sized at selection from the chain's planned amount. For a haul, source
  quantity is the take's amount Q, and inbound and in-flight are Q plus the cargo handed over. For a
  cut, inbound is the cargo C already carried and in-flight is C plus the cut's expected yield E.
- The option carries the cargo C handed to it and, for a cut, the expected yield E, which size these
  claims; an inbound of nothing is not taken, so a cut that has not landed claims no goods as carried.
- When a take completes, the claims that follow the goods (inbound, in-flight) are rewritten to the
  cargo plus what it lifted, capped at the root's live remaining need net of others' in-flight plus the
  cargo, and its own source claim drops; a cut that set out with no cargo takes its inbound then. A take
  that lifts nothing ends the task at the source unless it carries cargo, which is the cargo handed over
  plus what the chain's takes already lifted of the item, never a reading of its claims; carrying some, it
  goes on with its goods' claims at the amount an earlier take's rewrite left, else at the handed cargo. A
  root gone by then ends the task too. Any other claim is held until the step naming it completes. The task's last step
  completing ends the task and every claim with it.
- A craft's slot is the station's one unnumbered slot. A build takes the numbered slot of the builder
  spot its source is, and a build with no spot takes no slot.
- A task whose route failed holds only the cargo it carries: inbound less the source quantity still to
  take.
- A chain naming more claims than a task holds (four on the task, two on a suspended record) is a load
  error.
- Claims live on the task and nowhere else. A task cleared by any path, a creature taken under direct
  control, or a creature destroyed leaves no claim behind (colony work requirement 1).

### Progress is engine state

The chain's progress (which step, the targets resolved so far, when the step began, whether its
delivery was chosen) is state the engine holds on the task, so the UI can show it and it can be saved.
No script holds it.

### What survives an interruption

When another option takes over, the task's chain progress, its targets, and its claims end with it.
State survives in two places only, and both belong to the world or the goods rather than to the chain:

- On the thing worked. A blueprint's `workDone` keeps what was built, a station's job what was crafted, and
  `ActionSystem::cutWork` what was cut of a plant or a rock, by its place key, in units of its durability. That
  outlives its chunk unloading and the mark on it, and goes when the cut is finished or the plant is gone. Nothing sends
  a colonist back to a part-cut plant: his next pick finds it cheaper by the work done. A source query prices it so ([What a source costs](#what-a-source-costs)), and a marked thing, which is
  picked by distance, counts as nearer by the metres he would walk in that time. Where the work saves more than the whole
  walk, the mark that saves the most beyond it wins, but by less than a step of priority, so other work keeps its place.
- On the goods carried. A work task carrying cargo toward a root (a haul past its pickup, a cut
  carrying what earlier cuts of its gathering landed) that is interrupted by a need or a player's order, with
  the goods kept, becomes the task's suspended record: its instance id, claim sequence, root, item, and inbound
  and in-flight for the goods held ([Task claims](./task-claims.md#interruption-by-the-colonists-own-needs)).
  The records of the rest of its load stay beside it. Another need task or an order keeps them; the carry-in to a record's
  root, item, and destination, or a further cut or pile for that root and item, adopts it, taking its instance id and claims,
  and keeps the others for that destination; any other selection
  discards them; and while an `asleep` action runs, the record counts for no one else. Resuming is that
  adoption, a new task under the old identity, not a replay of the old chain from its step.

Need chains, idle chains, and player orders keep nothing: the next decision chooses afresh. A low-mood
behavior's chain never resumes: an episode that a critical need interrupts is over, and the behavior's
relief and affinity follow from how it ended (Mood).

### The runner

A chain is not a second engine. It runs on the existing `Task`, `Action`, and routing machinery,
which keeps every hard-won fix that lives there:

- A chain-run is the task. `Task` keeps its routing, claim, rung, and timing fields and gains the
  chain id, the step index, the resolved targets, and the step's start time, in place of the per-type
  fields.
- A go step sets the task's target through `ActionSystem::headTo`, which cancels the old leg's route
  ticket, invalidates the path, and leaves the AI to ask a new route.
- The running task matches an offered option by identity: the entry, the goal, the item, the source or
  the destination, and the builder slot, with a target that has no entity matched within 0.5 m. A need's
  or an idle row's option is identified by its chain alone. The step is not compared. A chain past its
  take is the `carry_in` option for its root, item, and destination, so a hauler on its deposit leg keeps
  its hysteresis and its claims.
- A do step is an ordinary `Action`, started by `ActionSystem` on arrival within `kActionReachMeters`
  through one start path that checks the target is still there and still what it was, and completed
  through `completeAction`, which reports whether its effect took.
- Selection, the switch gate, claims, and route answers are `AIDecisionSystem`'s.
- The option a chain becomes in the decision trace names its entry (the need, the work, the order, the
  low-mood behavior) and its target, with the entry's label as its reason text; the trace lists every
  option offered, and a query's early stop applies inside the query only. `current_task(...)` reads
  chain ids and the declared task groups, which list chain ids.

### How the runner reads a step

- A target is the same spot within 0.5 m. A `go` or `do` step's thing target has gone when the creature
  no longer remembers it; an entity or storage container target has gone when it no longer exists or stands more than
  0.5 m from where it stood when the step began; a creature target has gone when it no longer exists, and
  has left when it stands more than 0.5 m from there.
- An event that ends a `go` ends the chain, since the action after it cannot run on a target that is not
  there. An event that ends a `do` ends that step, releases the claims it names, and the chain goes on with
  the next step. A `go` to a creature follows it: when the creature has moved more than 0.5 m, the go
  heads to where it stands.
- `held_gone` ends only a `do`. It watches the food the creature would eat when the step began, for an
  action that consumes, and otherwise the chain's goods: the item its takes lifted, else the goal's item.
- A `drop` sets down the last item the chain's takes lifted, as much of it as they lifted and the creature
  still holds, and releases the inbound and in-flight claims for that item.
- A `have` with no planned amount is met by one unit, always beyond the cargo the chain was handed.
- A `think` step's thought is about the step's target: the thing or creature the last `go` walked to,
  else the option's target. Its witnesses are the other creatures with thoughts whose sight holds the
  creature's position when the step runs.
- A nested chain run by `run` or an unmet `have` that fails ends the whole task, and nothing of what it
  did is undone.
- A `go` runs its query when it starts, and again on the way only when its target fails, as Evaluation rule 4
  says: gone (a thing forgotten, a storage container or entity gone or moved more than 0.5 m from where it stood when the step
  began, a creature that no longer exists), under a route verdict, or claimed against it. A target the option
  named that is gone or claimed against on the way ends the chain; one under a route verdict keeps the task,
  which holds only claims on the goods it carries, and the next decision treats it as a fresh pick, as for any
  chain whose route failed (How the decision offers a chain).
- A walk to fetch or cut for a storage container ends its chain once the container takes no more of the goods (at its limit,
  full, or its rule gone), while none of them is in hand. Its minimum met on the way ends nothing, and goods in hand are
  carried on.
- A `do` start that finds its thing no longer what it was (no longer remembered as that definition, or
  with nothing a member of its group acts on) forgets it. A start that starts nothing ends the chain, and
  the creature decides again at its normal interval, not at once, so a refusal never repeats every frame.
- The runner takes the claims a step names on any target it resolves itself (a query's pick when its go
  starts or asks again) and files them with the claim index at once, so a creature whose query reads the
  index later in the same update sees them. Every release (a step done, an event ending a step, a drop, a
  take that lifted nothing, the chain ending by any path) reaches the index at once too.
- Once a take of the goal's item has completed in a chain, its inbound and in-flight follow what the take
  lifted and are not sized from the plan again by a later step. A take of another item (a tool a `have`
  fetches) leaves them to the plan. A `drop` of the goal's item releases them and returns them to the plan
  until the next take. A later step that names them while the task holds none (a deposit in a nested
  chain, which selection did not claim) takes them at the amount the last take's rewrite left, and none
  when that rewrite capped them to nothing. A take that lifts nothing leaves them at that amount too.
- The packaged thing a `place_packaged` installs is the one the creature carries, else the option's
  `target` when that is a packaged thing, else the step's own target when that is one.
- A `put` with no `amount` puts what the creature carries toward the root, capped at the goal's planned
  amount plus its handed cargo when the goal plans one; the root's need, the destination's room, and what
  was lifted are already in that, through the claims and the put's own metering. `amount="carried"` puts
  the cargo the task's inbound claim covers.

The loader refuses, besides the rules above:

- a `drop` with no take before it in its chain or the chains it runs;
- `inbound` or `in_flight` named on a take, since the goods' claims are on the step that delivers them;
- a `do` whose action acts on a target (a take, a put, a work, a craft, a restore of the target's need)
  with no `on` and no `go` before it;
- an action that names what it acts on (`on`) used after a `go` whose query can return nothing of that
  kind, such as a harvest after a query of piles;
- `held_gone` on a `go`;
- `inbound` without `in_flight` on a `do`, or `in_flight` without `inbound`;
- a `do` whose action's rows act on two kinds of target (a take, a put, a work, a craft, an install, a
  kill, a garment put on or taken off, a strip tilled), a take
  with an install on one packaged thing excepted;
- `run` and unmet `have` chains nested more than four deep.

### How the decision offers a chain

- A creature's options are one per chain its needs below seek name, one per `<idle>` row, and one per work
  entry, goal, and item. A chain several needs name is one option serving every one of them: its rung is the
  most pressing need's, and it is shown and labelled by the need that set that rung (the lowest of the needs
  on that rung), so a critical rung is always shown beside a critical need. A need's option reads the level
  the creature's need holds.
- A `<satisfiedBy>` or `<idle>` row with a `when` is offered only while its condition is true of the deciding
  creature, asked once per decision as its options are made. A need below seek names a chain only through
  a row that applies, so a chain several needs name serves the needs whose rows apply. An idle row that does
  not apply leaves the order of the other idle rows as written. A need with a `<satisfiedBy>` row is the
  chains' to meet whether or not a row applies at the decision, so its decision on critical is not delayed by
  a row's `when`. A need below seek none of whose rows applies offers nothing, and the decision's trace lists
  it as having no row that applies. A need at or above seek is listed as satisfied and asks no query.
- A work entry is offered for each available goal of its type, in goal id order; a `root` entry for each
  available goal with no parent. Work on marks of a kind is offered for the marks nearest the creature, as far out as
  one could still be the pick ([colony-orders.md, Offering and ranking](colony-orders.md#offering-and-ranking)). Work whose chain names an inbound claim (it brings goods to its goal) is offered for a
  root goal waiting on its materials too: what it brings is what the goal waits for. A child goal waiting is worked for
  by nothing, and nothing is offered for a goal whose root has nowhere to stand. Its items are the goal's accepted items, else the item its goal yields; an
  item its root has no available need for offers nothing. Its planned amount starts at the root's available
  need less the goods the creature carries toward the root (`carriedToward`), and work that fetches or cuts is not
  offered once those goods cover the need. It is capped at the source's share when the source is a pile or a storage
  container: what it has left for the creature once others' claims on it are counted, whichever claims the step names. A
  cut plans its expected yield: the harvestable's most per cut, capped at that amount. Any other take is a pickup, capped
  too at what the creature can lift and, toward a storage root, at the storage container's room net of others' inbound
  (`for_goal`'s destination bound) and, for a loose pile or a cut, of the slots his goods of other items will take there, and a pickup for a storage container with no such room is not offered, before any
  source is asked; the take asks for the planned amount and claims it. A cut toward a storage root reads that room less
  the goods the creature carries toward the root: it is not offered when none is left, and each source is cut only when
  that room takes the smaller of what the storage container's rules still ask and the source's most per cut, so a cut
  never lands more than the storage container takes. An option whose planned amount is zero shows as NoRoom. A work entry with
  `source="carried"` offers his goods toward the root (`carriedToward`), no more than the root still wants net of others'
  in-flight and, toward a storage root, than the storage container's room net of others' inbound (`carriedAmount`).
- The option's first target is the first `go` the chain reaches, through unmet `have` steps and `run` steps,
  and it is the target that `go` walks to when the chain starts. A chain that acts before it walks acts where
  the creature stands. The first target and the destination are reach-tested at selection; a destination at the very
  point of the first target is not tested again, and one any distance from it is (`destinationReachable`).
- A need option's query names a nearest-of round, kept per creature by that query: the query of the first
  `go` the chain reaches, through `run` and unmet `have` steps. Each round of it that found no known way
  doubles the next, and a round that is routed starts it over.
- An option's label is its entry's: the need's, the work's own or the row its category names, the idle row's behavior's. A need's
  option reads as its need's level and how far its target is, and names no target; any
  other option names its target by the target definition's label, and names none whose definition has no
  label.
- A creature's idle rows that apply are always offered, ranked by their order, and each is given its target only when the
  selection reaches it, after every option above it has been tested, so a higher option winning draws nothing.
- A running chain matches an option by the identity rule (The runner). A need's or an idle row's option is
  identified by its chain alone, so its target is not compared: a nearer source for the same chain does not
  displace the one chosen (Evaluation rule 4 keeps it), and the hysteresis margin works between chains.
- A need option's query asks first the remembered source the creature's running need chain heads for, another
  need's included (its step target), and takes it alone while it survives. So two needs met at one
  place keep the place the creature walks to: walking to a shore to drink, a wash goes to that shore, and the
  reverse.
- A running chain's option whose first `go` asks a query and whose target is a place keeps that place while
  the chain is at that `go` or the `do` acting after it: the query is not asked again, since a place query
  draws afresh, and the place is only reach-tested. On a later leg the option's first target is drawn again.
  A `go` whose place has no known way asks its query again and walks to the new place. The option
  is scored at its distance to that place, 0 while the creature acts there, and a draw that would find nothing
  does not take the running chain's option away. A need's option whose first `go` asks the query that drew the place a
  running need's chain walks to, or acts at, keeps that place too when the two serve a need in common, so a relief for both
  needs goes where the relief for one was going.
- A running chain no option of the decision names (a need's, an idle row's, or work's chain whose
  option is no longer offered, its need back above seek between legs, its row's `when` false, its goal
  no longer available) keeps its task against
  options on lower rungs and yields to one on its own rung or a higher one. One whose route failed is a fresh
  pick. A need's chain holds this way while the creature walks, and ends where its walk ends
  ([Re-checked on arrival](#re-checked-on-arrival)).
- A chain that finishes as it starts is done, and the creature's next decision waits for the interval, so a
  chain whose steps are already met is not started every frame. A chain that does not start, an order's
  excepted ([Idle and player orders](#idle-and-player-orders)), leaves a refusal on its chain, goal, and first
  target for 300 AI updates, which only chain options read: meanwhile that option
  is not offered on that target. Work's source query is told what is refused, and passes it over for the next source that is not,
  in the same search. Any other query's refused pick gives way to the next candidate the query already
  ranked that is not refused, with no new query; with every ranked candidate refused, the option has none and
  the decision takes the next option. A place is refused whatever the place, since a drawn place
  (`place="around"`) is another point at every decision. The decision after the failure waits for the
  interval. The refusal is no route verdict, since why a start fails (a claim on another step,
  a step with no target) need not be about that target, and the queries read verdicts.
- Two options serving needs, tied on every term of the ranking before the tie-break id, rank by the need each
  is shown by, in the order of the deciding creature's own need list as its definition loads it: the needs its
  behaviors bring, each where the creature's order first includes a behavior bringing it, then the needs only its
  own rows give, in the order written (the human's: hunger, thirst, energy, bladder, digestion, hygiene,
  recreation, temperature).
- A creature decides at once when any need it acts on crosses into critical, the needs its chains meet
  included (requirement 5).
- `current_task(...)` takes a chain id as written (`human/wash_at_water`): a name's parts are joined by `/`.

---

## Work

Colony work is chains offered for goals. The goal systems say what work exists and how much; a work
entry says which chain does it and which queries pick its source; the decision loop offers one option
per goal, item, and work entry to every colony member.

### A work entry

```xml
<colonyWork>
  <row id="hauling" label="Hauling"/>

  <work id="haul_pile" goal="haul" category="hauling" rung="opportunistic_work" gathers="true">
    <source query="pile_for_goal"/>
    <chain id="haul_from_pile"/>
  </work>
</colonyWork>
```

- `goal` names the goal type the entry serves (`haul`, `harvest`, `clear`, `craft`, `build`,
  `deconstruct`, `place_packaged`, `till`, `seed`, `sow`, `reap`, `care`, with `need` naming the need for a care goal), or `root`
  for any root goal (the carry-in). The engine offers the entry once per goal of that type and, for
  goals that take items, once per item the goal still wants; `goal` in the entry's queries is that
  item.
- `<source>` names the query that picks the option's source; an entry with none takes its target from
  the goal (a craft's station, a teardown's structure) or, with `source="carried"`, from what the
  creature carries toward the root.
- `<chain>` names the chain.
- `rung` is the entry's base rung. The engine promotes it by rules that hold for every work entry: work
  whose root goal is a craft or a build, and work carrying a packaged thing to its placement, is on the
  `committed_work` rung.
- `gathers="true"` puts the entry's legs in a gathering ([Legs](#legs)).
- `label` is what the player reads the entry's option as, whatever its status but those below, with `{}` naming the
  thing its goal works on (a packaged thing by its label, a craft's station's current job by its recipe's label, or the
  source its query picked for an entry with a source query), `{source}` the source its query picked, and `{item}` the item the goal wants (a cut's yield), each by its
  label; `carrying` is its text while the creature carries the goal's packaged thing; `card` is the colonist card's
  text while its chain runs. Left out, the option reads as the label of the row its category names and its target, and the card as any
  work chain's.
- The other statuses' texts: `noRoom` when its take has no room to carry what it lifts, `noRoomForCut` when every
  source a gathering's cut knows gives more than his carry has left while he gathers (his carry asked first), and
  `noContainerRoomForCut` when every one gives more than the storage container has room for; each of the two left out
  reads as `noRoom`, and `noRoom` as `label`. A no-room row names no source and has no Reserved row beside it. A cut's
  shows only to a colonist who knows a thing he may cut for the item and has, or could get, the tool for it.
  `regrowing` is its text while every source it knows regrows; left out, `label`. A Reserved row reads `label` with
  its holder after it, and a no-source row reads `label`. A craft's `awaiting` is its text while its station's store
  lacks an input of the job, and `unexplored` while the room to stand at the station is on ground nobody has seen; each
  left out reads as `label` ([The craft and its carry-ins](#the-craft-and-its-carry-ins)).
- `<text root="...">` rows give `label` and `noRoom` for goals whose root is a build site (`build`), a crafting
  station (`craft`), or a storage container (`storage`), one row a kind; what a row leaves out reads as the entry's,
  and the statuses that fall back to `label` or `noRoom` read the row's. A root of none of these kinds reads the
  entry's own texts. The storage row of the `source="carried"` entry may also give `twoKinds` and `moreKinds`, which any
  task bringing a load of several kinds into storage reads in place of its own text (`ecs::taskReason`): `{item}` is the
  kind he puts in first, `{other}` the other of two, and `{count}` how many more there are. Work for any root (`goal="root"`) serves these three kinds of root alone.
- `delivering` is what the task reads from the take that lifts the goal's goods on, with the same placeholders, and
  `deliveringCard` the card's text from then on; left out, the task keeps the text it was started with and the card
  reads `card`.
- A text naming a placeholder it cannot fill is a load error: `{source}` only in an entry with a source query, and none
  in a card. Each placeholder is filled once, left to right, so a name put in is never read as a placeholder.
- Work for a storage container is offered for each item its rules name and, for each of its category rules, each item
  of that category: a pickup for each item he remembers lying loose and a carry-in for each item carried; a withdraw
  from another storage container for the items it names, for what other storage holds of a category while that is short
  of its minimum, and out of one somebody owns for each shared item of the category. The goal lists the last two beside
  the items its rules name (`GoalTask::acceptedDefNameIds`). What somebody owns is offered besides, one thing at a time
  ([Hauling what somebody owns](#hauling-what-somebody-owns)). A storage goal has every item its rules name and
  every category its category rules take (`GoalTask::acceptedCategories`), so a Storage Box with the rules it starts
  with, one for raw materials and one for food, has loose goods of both hauled to it. A category's minimum and
  maximum are totals: they count everything there under the category, in any mix, taken by a rule or not. An item's own hold
  beside them, and `StorageLevel` (`StorageLevels.h`) is the one place that weighs the two: there is room for an item up to
  the nearer maximum, and it is short of the larger of what the two minimums lack. What others bring or take of any item of
  the category is counted first (`arrivingAt`, `leavingFrom`). An item ruled out by name
  while its category is taken is governed by no rule, so the root needs none of it and no work is offered for it.
  Nor is any for a category that isn't taken, but for the items of it that rules name, which the numbers it keeps
  (`StorageConfiguration::categoryValues`) still hold for.
  An item is pulled out of shared storage when a rule names it (`StorageConfiguration::seeksItem`) or while the storage
  container is short of it, by its own minimum or its category's. It is cut only while it is short of it.

The gathering and the pull, with their texts:

```xml
<colonyWork>
  <work id="cut_for_goal" goal="harvest" category="gathering" rung="opportunistic_work" gathers="true" skill="Farming"
        label="Cutting {source} for {item}" noRoom="Cutting for {item} (no room to carry it)"
        noRoomForCut="Cutting for {item} (too little room left for another cut)"
        noContainerRoomForCut="Cutting for {item} (too little room in the storage container for another cut)"
        regrowing="Cutting {source} for {item} (regrowing)" card="Harvesting"
        delivering="Delivering {item}" deliveringCard="Hauling">
    <source query="cut_for_goal"/>
    <chain id="cut_and_carry_in" withoutHauling="cut_and_leave"/>
  </work>
  <work id="haul_pile" goal="haul" category="hauling" rung="opportunistic_work" gathers="true" card="Hauling">
    <text root="build" label="Fetching {item} for a build site" noRoom="Fetching {item} for a build site (no room to carry it)"/>
    <text root="craft" label="Fetching {item} for crafting" noRoom="Fetching for crafting ({item}: no room to carry it)"/>
    <text root="storage" label="Hauling {item} to storage" noRoom="Hauling to storage ({item}: no room to carry it)"/>
    <source query="pile_for_goal"/>
    <chain id="haul_from_pile"/>
  </work>
  <work id="carry_in" goal="root" source="carried" category="hauling" rung="opportunistic_work" gathers="true" card="Hauling">
    <text root="build" label="Delivering {item} to build site"/>
    <text root="craft" label="Delivering {item} to crafting station"/>
    <text root="storage" label="Stocking {item} into storage"
          twoKinds="Stocking {item} and {other} into storage" moreKinds="Stocking {item} and {count} more into storage"/>
    <chain id="carry_in"/>
  </work>
  <work id="pull_from_container" goal="haul" category="hauling" rung="opportunistic_work" gathers="true" card="Hauling">
    <text root="build" label="Fetching {item} from storage for a build site"
          noRoom="Fetching {item} from storage for a build site (no room to carry it)"/>
    <text root="craft" label="Fetching {item} from storage for crafting"
          noRoom="Fetching from storage for crafting ({item}: no room to carry it)"/>
    <text root="storage" label="Pulling {item} from other storage"
          noRoom="Pulling from other storage ({item}: no room to carry it)"/>
    <source query="container_to_pull_from"/>
    <chain id="haul_from_container"/>
  </work>
</colonyWork>
```
- `goesFirst="true"` puts the option before the other work of its rung, whatever the scores,
  except work the player gives a better number, which it is weighed against by score, and goods in the
  colonist's hands. While he has goods to deliver, his task's or put aside for a need, it isn't offered at all. It waits
  for the action he is at. Once the thing is in his arms no number ends the carry, unless its row
  is forbidden. Left out, it ranks as any other (`EvaluatedOption::leadRank`).
  A placement whose route to the thing or its spot found no known way is not offered again until a route asked in the
  background finds one (`SourceReachMemo::waysToProve`). That route is asked by a decision that would offer it, once
  the verdict lapses, so at most every 300 AI updates unless his belief moves. One that failed only because something had
  come to stand where he asked from leaves no verdict: he asks again at a decision made where a route can start.
- `stopsWhenWithdrawn="true"` ends the work at once when its own goal or its root goal goes, an uninterruptable action
  under way included (a marked cut whose mark the player took off, or a site's mark its region let go). Left out, an uninterruptable action finishes, as a build or a
  teardown does.
- `skill` names the skill the option scores with, as the sim names it; left out, the skill of the first action its chain
  performs.
- `category` names the row its tasks fall under when no row's `<match>` fits them ([The work table's rows](#the-work-tables-rows)).
- `<chain withoutHauling>` names the chain a cut runs for a colonist forbidden to carry its goods in
  ([Cutting without hauling](#cutting-without-hauling)). The loader refuses one on work whose own chain does not
  start by harvesting, and one that does not start by harvesting itself, does not end in `<drop to="ground"/>`, or names
  an `inbound` or `in_flight` claim.

### The work table's rows

The player's table of [work priorities](../design/game-systems/colonists/work-priorities.md) is a tree of rows, as data:
`assets/config/work/tree.xml`, and any row another file adds. Every colony work option falls under exactly one row.

```xml
<colonyWork>
  <row id="hauling" label="Hauling">
    <row id="stock" label="Stock">
      <match work="haul_pile carry_in pull_from_container" root="storage"/>
      <row id="stock_food" label="Food">
        <match work="haul_pile carry_in pull_from_container" root="storage" itemCategory="Food"/>
      </row>
    </row>
  </row>
</colonyWork>
```

A `<row>` has an `id` and a `label`, may say what a colonist at it is `doing` ("felling trees", which the
[conditions](../design/game-systems/colonists/clothing/conditions.md) for clothes read as "Colonist is felling trees"; without it,
"at work: " and the label), and holds rows to any depth, shown in the order written. It says what falls under it
with any number of `<match>` elements, whether or not it holds rows. What a match names is what a task must be:

| Attribute | What it names |
|---|---|
| `work` | one or more work entries, separated by spaces; required, but for a match on a need |
| `recipe` | the recipe being made at the station the work is for |
| `station` | the definition of the station the work is for |
| `item` | the item carried, that a cut gives, or that a placing puts down |
| `skill` | that recipe's `<skill>` |
| `root` | what the work is for: a build site (`build`), a crafting station (`craft`), a storage container (`storage`), or a field (`field`) |
| `itemCategory` | the item's category |
| `cut` | the kind of cut: a mark's id, which the harvestable names with `order` |
| `chain`, `need` | a need's chain, or any chain of that need. Such a match names no work |

- **Which row.** Of the matches that fit a task the narrowest decides. Two are compared by what they name, down the table
  from `recipe`: the first thing one names and the other doesn't decides, however much else the other names. So a station's
  row wins over the row of all crafting, and a site's clear over the kind of cut. A match naming only its work is the
  widest.
- **A tie is a load error** naming both rows: two matches that name the same things with the same values for one work entry.
- **With no match** the task falls under the row its work entry's `category` names, so work a mod adds is always in the
  table.
- **A need** falls under a row only when a match names it: recreation does, eating and sleeping don't.
- `recipe` and `skill` are matched as written. The recipes load apart from the library, so a name no recipe has is no load
  error; it matches nothing.

A mod adds a row with a top-level `<row>` naming its `parent`, which shows after the ones the parent has:

```xml
<colonyWork>
  <row id="supply_kiln" parent="supply_workbenches" label="Kiln">
    <match work="haul_pile carry_in pull_from_container" station="Kiln"/>
  </row>
</colonyWork>
```

`EntryLibrary::workRows` holds the rows as one list in the order they show, each with its parent, its depth, and
`branchEnd`, so everything under a row is the range from it to there. `assets::workRowOf` (WorkRows.h) finds a task's row, and
`goalWorkRow` (libs/sim/ecs/GoalWorkRow.h) reads the task from a goal, its root, the item, and the source. The decision sets
`EvaluatedOption::row` once a source is picked, as a cut's row is by what is cut, and a task keeps the row it was picked under
(`ChainProgress::row`). A cut with no source to name (no room for any) falls under its category. The player's setting for a
row decides whether its work is offered and adds to its score
([Within-tier score](./colonist-task-arbitration.md#4-within-tier-score)).

How much of a row's work is open can't be read from the options, as a forbidden row has none. `countOpenWork`
(libs/sim/ecs/WorkRowStats.h) counts it from the goals and gives each piece its row through `goalWorkRow`, and
`WorkHistorySystem` keeps the hours put into each row, sampled from `ChainProgress::row` once a game minute. Its
`table()` is a full count, which the work table on screen asks for at most once a real second while it is open. Both name
rows by index, so both are forgotten when the library is replaced, as the player's settings are.

### Engine services

The work the old option builders did by hand is a set of services any step or query asks for by
naming it, so no chain does it again. [Task claims](./task-claims.md) is the authority for what each
service does; this section says only how chains and queries use them.

#### Claims

A step names its claim kinds ([Claims on steps](#claims-on-steps)), and a query run for it passes over
what claims take ([Claims and the query](#claims-and-the-query)). Taken at selection, visible to later
deciders in the same update, self-excluded, tier-aware for food, dying with the task, and only carried
cargo held by a task whose route failed: [Task claims, Model](./task-claims.md#model),
[Availability](./task-claims.md#availability), [Need chains' claims](./task-claims.md#need-chains-claims),
[Stale memory](./task-claims.md#stale-memory), and [The claim index](./task-claims.md#the-claim-index).

#### Amounts

A `do` step that takes or puts has an amount, given by `amount`:

- `for_goal` (the default for work): the smallest of the root's available need (remaining need, read
  from the world, less others' in-flight), the source's available quantity, the destination's room
  net of others' inbound, and what the creature can carry, less its own cargo toward the root
  ([Availability](./task-claims.md#availability), [Remaining need](./task-claims.md#remaining-need)).
  The option sizes this as its planned amount at selection; a take asks for it, and a put with no
  `amount` puts no more than it plus the handed cargo of what the creature carries, the destination
  metering the rest.
  No goal keeps a counter.
- `meal`: what takes the need to the bound of the open-ended eating its need chain does (the first open-ended
  `<consume>` of a `do` in the chain or a chain it runs; a need chain with a `meal` take and no such eating is a load
  error) at the item's nutrition, at least one unit, capped by what a pile or storage container has left for the
  creature; a bush is cut whole
  ([Need chains' claims](./task-claims.md#need-chains-claims)). A take toward a meal makes room in a full pack first.
- `carried`: what the creature carries toward the root.
- `full`: what takes the need the eating after it eats toward (the first open-ended `<consume>` of a later `do` in its
  chain; a `full` with none is a load error) to that eating's bound, at the item's nutrition, at least one unit; it
  makes room in a full pack as a meal does. A low-mood behavior's take sizes the share its drawn target claims by it.
- `pack`: what the creature's pack has room for of the item, by weight and slots, as its target is drawn. With
  `every="<capability>"` (a take of `pack` from what its walk reached, with no `on`), the take goes on through every item
  of that capability the storage container holds, the best first (an edible's quality, then its name), each to what his
  pack has room for, and ends when his pack is full or none is left (Hoard's `every="edible"`). An item gone by its turn
  (another colonist took it) is passed over for the next; with none left, what it took is the whole take and the step
  is done, so a hoard that took anything runs its course.

A `full` or `pack` take is sized again as it starts, bounded by the share its target claimed, and the surplus of that
claim released: a need that moved on the walk takes what fills it then. One that would lift nothing ends the chain
before its act, so a low-mood behavior's toast never comes and it is over with no relief. An episode that ends while he
holds what a `<drop>` of its chain would have set down sets it down where he stands, as `to="ground"` does.

A take asks for its amount and takes what is there up to it; the claims that follow the goods are
rewritten to what it lifted, and a take that lifts nothing ends the task at the source unless it carries
cargo. A put is
metered to what the destination still needs and has room for: a station takes exactly the recipe's
remaining need and the rest stays with him, no claim on it, until his next decision takes it somewhere else or sets it
down ([Cargo whose delivery ends](./task-claims.md#cargo-whose-delivery-ends)). A put takes from the carrier only what its
target has room for, and the rest never leaves the hand or slot it is in, so a put never loses goods; a deposit into a full
storage container keeps the goods and does not finish. A cut gives its whole
yield, and what the creature cannot carry drops beside the source as a pile, or where the
source stood for a site clear ([Chain claims](./task-claims.md#chain-claims)). With no room for any of it, one-hand goods
stay uncut, unless the thing is marked: a mark asks for it to go, so each cut gives all it would and what doesn't fit
lies beside it. A cut checks its tool at the start. A creature's own food is provisions and its own tools equipment,
never cargo, in every amount above
([Provisions and equipment](./task-claims.md#provisions-and-equipment)). An option whose amount is zero is not offered, and shows
as NoRoom when the creature's own load is what stands in the way.

#### Hands

An action entry's `hands="free"` is what `needsHands` was. The hands rules run when an option is
selected, where the creature stands, keyed on the first `do` the selected chain will perform, counting the fetch chain of a `have` that is not met: a one-hand
item to the belt, else the pack; a two-hand armful, or one-hand goods with no room, into a storage container within
reach that takes them, else onto the ground; a packaged item set down still packaged. A carry-in
delivers what the creature holds and needs no free hands. Any option on a strictly higher rung, of the needs only a critical one,
interrupts a task carrying a two-hand armful its root still wants, and nothing else does, nor a cut of
the same item. An armful for storage goes along on any leg toward storage while something still takes it. A creature about to idle with a two-hand armful no root wants puts it down first, and so
does one starting work that does not move the armful, wanted or not: a chopper with more marked trees
sets each tree's wood down at the stump and hauls it once no mark is left. An armful no task
of his is carrying also goes down when he sets out to search for a need's source, and before a critical need
whose chain needs free hands; any other need, an order, or an episode leaves it to him. A
take toward a meal makes room in a full pack, never at the cost of a tool or food
([Interruption](./task-claims.md#interruption-by-the-colonists-own-needs),
[Carry-in from possession](./task-claims.md#carry-in-from-possession-carry_in),
[`place_packaged`](./task-claims.md#place-a-packaged-item-place_packaged), [Need chains' claims](./task-claims.md#need-chains-claims),
[Task chains](../design/game-systems/colonists/task-chains.md)).

#### Legs

- A chain's next leg is the same task: a step completing advances the chain in place, so a pickup
  becomes its deposit leg and a landed cut its carry-in.
- A gathering moves its cargo from task to task: a landed cut or a gathering pickup goes on as its own
  delivery leg and asks for a decision at once (a first pickup only when it leaves him short with room for more), and the next leg's option, when the decision selects
  one, adopts the cargo under the same instance id, its claims sized from that cargo: a cut adds use and
  raises in-flight by its expected yield; a pile adds source quantity Q and raises inbound and in-flight
  to the cargo plus Q. The option counts the cargo from the decision that offers it, so a `have` is met
  only by goods beyond it and beyond whatever else of the item the creature held when the work was offered (his own
  food and tools, another work's goods), so a fetch always goes for its plan; the take at its source finds already held
  only goods beyond them too. A leg is the entry's shape: the carry-in is `source="carried"`, a cut a take
  of its source that works on harvestables, a pile pickup any other take of a source its query finds
  loose. A take whose source query reads storage containers, alone or beside piles, is a pile pickup's
  leg toward a craft and no leg toward any other root, and
  `gathers` on a site clear is a load error. The runner keys its gathering rules on the same leg, so a
  take the decision ranks as no leg is an ordinary take where it lands.
- Which leg a chain is on is decided by what the creature carries, not by where it stands, through the
  `have` step and the take that finds its goods already held
  ([Chain claims](./task-claims.md#fetch-from-stock-haul_from_pile-haul_from_container)).
- The destination of a work option is reach-tested at selection with its source: a label compare and
  the creature's verdicts, so a haul whose deposit has no known way is not picked
  ([Reserved rows](./task-claims.md#reserved-rows-and-option-dedup)).
- A delivery the decision keeps or selects is chosen, and nothing on its rung turns it back until the
  deposit ([Batching](./task-claims.md#batching)).
- Entries with `gathers="true"` (the cut, the pile pickup, and the carry-in toward one root and item, or toward one
  storage container whatever the item: [A load of several kinds](#a-load-of-several-kinds)) form a gathering: the creature fills its trip before walking, the source whose trip costs least comes first
  ([What a source costs](#what-a-source-costs)),
  a top-up cut is taken only when its yield fits, a top-up pile only when all it gives him fits (one
  that does not is passed over for the next, in its query's rank order, that does), and the cargo
  moves from task to task under one instance id ([Batching](./task-claims.md#batching)).
- A need between legs leaves the suspended record ([What survives an interruption](#what-survives-an-interruption)).

#### A cut whose tool he goes for

A plant may name the tool a cut of it takes (`requiresTool` on its `<harvestable>`). A cut's chain that begins with
`<have tool="source" fetch="get_tool"/>` is offered to a colonist without it when there is one he could get, and he gets
it on the way. A chain with no such line is offered only to one who holds it. The shipped cuts begin with it: `cut_and_carry_in`, `cut_and_leave`, and `cut_marked`.

    <chain id="get_tool">
      <go query="tool_to_get"/>
      <do action="take" claims="source_quantity"/>
    </chain>
    <query id="tool_to_get">
      <from pile="tool"/>
      <from container="tool"/>
      <weigh fact="distance" by="-1"/>
    </query>

- It is one option, and one task, from the walk for the tool on: the work's own row, rung, skill, and label, which names
  the source and not the tool. Hauling forbidden does not stop it; the cut's own row does.
- The source is picked before the chain's first step is worked out, since the tool depends on it. For each tool type the
  sources he remembers would take, the decision asks the fetch's query once (`AIDecisionSystem::lookForTool`), once
  more for every tool there is when the nearest won't do, and the same for the shared ones when he owns such a tool and has
  to give up on it, and keeps the answers. The one a definition's cut goes for
  (`AIDecisionSystem::chooseTool`) is both what the source query's gate says of those sources and what the option's first target is.
- He goes for his own tool, or when he owns none or can't get it, a shared one: of either the nearest him by way of which
  there is something to cut, and the source is the best one by way of it. The best tool and source together is not searched
  for.
- The option is as far as the whole walk: to the tool, to the source, and on to the destination where the entry ranks by
  the trip. The 2 km limit on work holds for the tool and for the walk by way of it to the source. A mark's score ceiling
  and the order marks are read in go by the same walk.
- It wants one tool, whatever amount the work is for, and takes it from a storage container whatever minimum that keeps,
  as work does.
- One who owns a tool of the type ([Owner and material](./physical-stack-inventory.md#owner-and-material)) goes for that,
  on the ground or in storage, however near a shared one is, until he gives up on it. The request says which it asks for
  (`QueryRequest::ownToolOnly`): his own, or the shared ones without his own. One that is somebody else's is never a
  candidate. A two-hand one of his bars him from nothing, as none is ever fetched.
- He gives up on his own when that first look finds nothing or nothing he could cut now is within the 2 km limit by way of
  any of them (`worksWithin`: for marked work, no mark). What he could cut now (`canCut`) is what the source query would
  pass: a thing he remembers, with no verdict and joined to him, ripe, and with nobody else at it. The look fails for the three reasons there are: it is past the limit; it has a
  route verdict or isn't joined to him; or he knows of no place it is. Then he looks for a shared one. With none he keeps
  what he has: his own by way of which nothing is near enough, or no tool, and the cut is not offered.
  One of his that somebody has claimed, to haul it or set it aside, is not given up on: he waits the moment that takes. Nor is one
  about to be set down (`ownToolToBeSetDown`): somebody else has it and is between actions, or they have let go of it and
  its pile isn't made yet.
- One the player gave him (`Owner::given`) that a fellow colonist has, he takes from them. While they are at an action,
  asleep included, it is a row of `<from container="tool"/>` for him alone (`listGivenTools`), at the colonist, or at the
  pack they laid by, so it is held to the distance, the verdict, and the way there of any other tool, and claimed by its id.
  He takes it from beside them as he would come up to a creature. They aren't followed: between actions they set it down
  (`setDownWhatIsNotHisToKeep`), and should they move, or it leave them, the walk's query is asked again. The
  take asks once more that it is still his to take from them and that they are where he came up to them, and otherwise
  fails, so one shared again or given on stays put. The take ends their cut
  when they have no other tool for it, and a haul that was of nothing else (`ActionSystem::takenFrom`). A sleeper sleeps on.
- Where he knows it is: in storage, by the colony's list. Loose, where he remembers a pile and it lies there, or the
  place he last knew it at (`Memory::ownToolPlaces`) with nothing lying there now, which he can't know. That place is
  noted whenever he is told where one of his is (`rememberOwnTool`: given him, set down, or set aside, seen or not), and
  goes when he forgets the pile, as he does on seeing the ground bare. So one moved behind his back costs him the walk.
- On his way to a shared one he keeps to it (`ChainProgress::afterSharedTool`, and `givenUpOnTools`, those he has given up on): his own coming back within the limit, or its
  route verdict running out, doesn't turn him. One given him since does, in the same task; given the very one he is on his
  way to, he walks on. A verdict that has run out by a fresh decision has him try his own once more: one route, and with
  no way still, a new verdict and the shared one again.
- One he is only hauling is no use to him while he can get his own: he sets that down and goes for his own. With his own
  given up on he keeps it for the cut (`heldToolOf`). A shared one already his equipment, or in the pack he laid by to
  sleep, he uses either way.
- Any other tool on another colonist is no candidate, whatever he is doing and whether or not it has an owner. One given to
  the colonist himself is his however he carries it, and one he carries that is somebody else's is not. A shared one he only
  carries as goods for a goal isn't his (`holdsOwnTool`, ChainClaims.h). It is the nearest there is, though: turning to the
  cut he lets the haul go and keeps that one, with no step to walk for it. Carrying several, he keeps one and the rest are
  set down ([Cargo whose delivery ends](./task-claims.md#cargo-whose-delivery-ends)).
- A haul to storage of the tool the cut would fetch, from that same pile, ranks after the cut
  (`AIDecisionSystem::rankToolHauls`), or he would carry it to a far Shelf and come back for it. Where the player's
  numbers put the haul's row first, they decide, and a haul of a tool no cut open to him wants is as any other.
- He is offered it only with somewhere to put the tool: a free hand, a free belt slot, or room in the pack, or, short of
  those, a spare to part with for its slot: a one-hand tool of his with another of its type on him (`toolToPartWith`,
  Ownership.h), but never one the player gave him or the one in use, in his hand. The take puts the spare in a storage container within reach that takes it, or at his feet, still his. A
  two-hand tool has nowhere to go while he works, so none is fetched.
- The task's claims from the start are the source's use, the tool's one unit, and the goods' inbound and in-flight: four,
  all a task holds. A second colonist finds the tool taken, and is offered no source that takes it unless there is
  another.
- Should the tool be gone when he gets there, or on the way, the step asks the query again as any walk does, and he goes for
  the next in the same task, unless the walk by way of it is past the limit; with none left the chain ends and he decides
  again.
- A tool a start of the cut failed on gives way to the next one for a while, as a refused source does.
- A shared tool he takes becomes his, the same thing with the same id, and at that moment those he had given up on for it
  become shared (`letGoFor`, Ownership.h, which a replaced garment goes by too), and no other: one given him since stays his,
  and the one he took stays shared. So with a shared one he holds as he starts a cut that needs it, if it is none of his
  goods (`ownToolEquipped`). Going to take one of his own, he lets go
  of any other of his that he can't get as he has it (`ObtainableTools::lostTools`, its ways asked afresh), and keeps one he
  could have got. Starting a cut with one that is his already lets go of nothing. One in the pack he laid by is lost only with no way to the pack. One he takes out of his laid-by pack, or
  holds, while he could still get his own stays shared. Hauling one or having made one doesn't make it his.
- What the player is told of a missing tool (Tasks, sites, marks, and the crafting and storage dialogs) is
  `ObtainableTools`, which counts his own and shared ones within the limit, with no verdict and joined to him, by the
  decision's own tests (`AIDecisionSystem::inReach`), and holds the walk by way of one to the limit as the decision does
  (`couldCut`, and `ToolWays::lacksFor` for a mark). One he was given counts where its holder is. While one of his is about to be set down, or claimed to
  be hauled or set aside, a shared one doesn't count, nor one he hauls. A thing he couldn't get to with a tool in his hand lacks no tool. It leaves out whether the thing is ripe or
  somebody is at it. The work table tells one that is there but out of reach as "unreachable".
- What he takes is his equipment, and none of the chain's goods: the goods' claims stay as planned, no put or drop of the
  chain touches it, and he keeps it when the cut is called off. It goes in the pack whatever that is laden with; only
  with every belt slot and pack slot taken, and no counted stack or spare tool to go instead, does an armful push it out
  of his hands onto the ground
  ([Provisions and equipment](./task-claims.md#provisions-and-equipment)).
- An entry's chain and the one its `withoutHauling` names make the same cut, so both begin with the same line or neither
  does. Only that line names a chain that gets a tool; the loader refuses any other use of one.

#### Builder spots and station slots

A station has one unnumbered slot, held by the creature whose craft step names `slot`. A foundation's
builder spots are candidates of `<from goal="spots"/>`: the query passes over a spot another holds before
anything else is asked of it, then a spot whose stand point does not serve
(`construction::standServesBuilderSpot`, given the foundation's outline as `QueryGoal::outline`, the
test a running build is held to), and then one with a route
verdict on its stand point or not joined to the creature there; a builder deciding again keeps its own spot
by the chosen target rule ([Evaluation](#evaluation), rule 4), asked first and taken alone while it serves.
The spot is walked to at its stand point, and the query ranks the spots by each one's distance to the spot
itself; the build option's own distance is the structure's ([The build](#the-build)). A step naming `slot` holds
the numbered slot of the spot its option's source is, so the source query reads slot claims whatever the
step acts on. The spots read Reserved only while others hold every one of them, naming the holder of the
first; with one free that does not serve him there is no source.

A wall's goal has no builder spots: its candidates are the sides its builders may stand on, each at the
mesh's stand point for that side (with no mesh, the side's own stand point), nearest first, none a slot. A
goal with neither (an opening, or a site with no construction world) has one candidate, its destination's
nearest walkable point, and no slot. The stand points depend on the place and the builder's radius, not on
who asks, so they are worked out once per goal, spot or side, and radius in an update and shared by every
creature deciding in it (`queries::BuilderStands`). No wait is recorded for the query: where the mesh lets a
builder stand changes with nothing a wait stamps. The spots, their stand points, and their spacing are
[Task claims, Build and Deconstruct](./task-claims.md#build-and-deconstruct).

### The haul

```xml
<colonyWork>
  <work id="haul_pile" goal="haul" category="hauling" rung="opportunistic_work" gathers="true">
    <source query="pile_for_goal"/>
    <chain id="haul_from_pile"/>
  </work>
  <work id="pull_from_container" goal="haul" category="hauling" rung="opportunistic_work" gathers="true">
    <source query="container_to_pull_from"/>
    <chain id="haul_from_container"/>
  </work>
  <work id="carry_in" goal="root" source="carried" category="hauling" rung="opportunistic_work" gathers="true">
    <chain id="carry_in"/>
  </work>

  <chain id="haul_from_pile">
    <have item="goal" fetch="pick_up_for_goal"/>
    <go to="destination"/>
    <do action="deposit" claims="inbound in_flight" amount="carried"/>
  </chain>
  <chain id="pick_up_for_goal">
    <go to="source"/>
    <do action="pickup" claims="source_quantity"/>
  </chain>
  <chain id="haul_from_container">
    <have item="goal" fetch="withdraw_for_goal"/>
    <go to="destination"/>
    <do action="deposit" claims="inbound in_flight" amount="carried"/>
  </chain>
  <chain id="withdraw_for_goal">
    <go to="source"/>
    <do action="withdraw" claims="source_quantity"/>
  </chain>
  <chain id="carry_in">
    <go to="destination"/>
    <do action="deposit" claims="inbound in_flight" amount="carried"/>
  </chain>

  <query id="pile_for_goal">
    <from pile="goal"/>
    <weigh fact="trip_seconds" by="-1"/>
  </query>
  <query id="container_to_pull_from">
    <from container="goal"/>
    <exclude fact="below_destination" below="1"/>
    <weigh fact="trip_seconds" by="-1"/>
  </query>
</colonyWork>
```

The haul goal's destination is a storage container for a storage root, a station's store for a craft
fetch, and a blueprint for a site delivery. A pull between storage containers only ever moves goods to one of strictly higher
priority, or of any priority while the destination is short of its minimum, never past the destination's maximum, never below the source's minimum, and only from a storage container
the colony knows. Pulls never form a cycle: an equal or lower storage container takes only to end its own shortage, and
since the source keeps its minimum no pull starts one. When two destinations want one source, the higher one
wins.

A craft and a build site take their materials from a storage container by the same entry. Neither has a
priority to compare, so a source of any priority serves, still only one the colony knows, and
everything it holds, its minimum included. That fetch is a leg of the gathering as a loose pile's pickup is: loose goods, stored
goods, and a cut are weighed against each other by what the whole trip costs, and any of them tops a trip up. Nothing
is ever taken out of a station's store or a site, so what was fetched is not hauled back.

A minimum is the level a storage container is filled up to, and it holds back only goods bound for another
storage container. `ecs::leavesMinimum`, asked of the goal the goods are for, is the one rule: a pull's query
reads what each storage container holds of an item above both the item's own minimum and its category's total
(`StorageLevel::spare`; an item it doesn't take is held by neither), one holding no more
being no source, and its withdraw takes no more than stands above them as it starts and again as it
lands, so one raised since the pull was planned holds. A fetch for a craft or a build site, and a hungry
colonist's, reads and takes everything held, and so does any pull out of a container somebody owns, all but what is
somebody's own, and a haul of an owned thing from a shared container to its owner's. Others' source claims count against the stock either way,
and against a category's total those on its other items too (`heldBackByOthers`), so two
pulls never drain a storage container below its minimum together. A withdraw left with nothing lifts nothing,
and he goes on with what he already carries.

Work toward a storage container is scored by the storage container's priority for the item, and by how much it lacks of its
minimum, the item's or its category's total, while it is short of one
([Hauling priority](../design/game-systems/colonists/hauling-priority.md)). What may be pulled goes by
`ecs::destinationRank`, where one short of its minimum ranks above every one that isn't, whatever their levels:
`below_destination` at the decision and again as he walks, and the storage container dialog's problem icon,
read it.
Goods others are bringing or cutting toward it count as there; his own do not. The reason is kept with the
work (`ChainGoal::refills`) until it ends, so the storage container reaching its minimum is no reason to turn back; only a pile he would add to his load
loses its bonus for being cut for it then (below). A need that
puts the work down ends it, and the goods he still holds are ranked afresh.

A refilling load is an ordinary full one, so a craft drawing a few at a time doesn't cost a trip for each few. Out of a storage
container of a higher priority it is the shortage alone (`mostForRefill`). How much of it goes in is settled at the put
(`AIDecisionSystem::mostToPutIn`), for any load for storage, whether its container is short or not: the shortage, and of the rest what would not score better elsewhere, as far as there is
room beside what others bring. `unitsElsewhere` counts what would: the room of each storage container where storing it wins,
and of one where only its fill does, the shortage. A container no decision would offer him (switched off, somebody's own, a start
there refused, no way there by `chainRouteEnd`) counts for nothing, or he would keep goods for it that he can only offer this one again. It compares what a carry-in to each other storage container would score from where he stands,
its level, the walk, and the below-minimum worth, with this one's level alone; a tie stays. Goods pulled out of storage count
only those that may pull them (`mayPull`), and never the one they came from. The chain ends there, or before the put when it
comes to nothing; what he still holds is noted as abandoned and his next decision brings it in by the same scores, pulled goods
to one that may pull them while any takes them. Food and
tools of his own can't be told from what he would keep, so by the same comparison their load is cut to the shortage as it is
offered. Work begun keeps the size it set out with. To a gathered load he may add from a loose pile for all the room there
is, as to any load; to a pulled one he adds nothing.

A pile remembers the storage container its goods were cut or fetched for (`ResourceStack::boundFor`, from `Goods::boundFor`),
and a haul from it to that one, while it is short of more than the load the hauler has in hand for it, scores `boundGoodsBonus`,
whoever hauls (`fillsShortage`). One who set out with no such load keeps the bonus though others cover the shortage on his way. The haul's source query asks the
nearest such pile that is not all spoken for or known to be out of reach first and takes the bonus off its trip as the walk
of so many metres (`boundGoodsSeconds`, 300 m for 1500), once however little lies there, so the best other pile wins only by
beating it by more, and the same counts for it against a cut for the same goods. A source that tops a load up
is only the cheapest. Of goods for two that land in one
pile the last named wins. The id of one since gone matches nothing.

#### A load of several kinds

A load for storage may hold several items, all for one storage container. A chain works on one item. The other items are
records in `Task::load`, one an item, each with its own instance id, Inbound, and In-flight, the same records a need
leaves ([Interruption](./task-claims.md#interruption-by-the-colonists-own-needs)).

- `readGathered` reads the load's root and items once a decision, none once he has chosen to deliver and none for pulled
  goods, and `addsToLoad` says whether an offer is for that root. Such an offer is priced as a detour on his way in, for an
  item he has as for one he hasn't.
- Another item's source joins (rank 1) when it is worth adding, by the added walk and against coming back for it with the
  whole load down (`returnTripPerUnit`), and he can lift as much of it now as he could with his load down. One that doesn't join is offered at rank 0,
  so a better score sends him in first. More of an item he has ranks last instead when it isn't worth adding. While he walks
  to a pile of something else, it is worth adding only if it would be with its source farther off by the in-progress margin:
  the walk to the one pile changes what the other costs, and a hair's difference must not turn him.
- What he fetches is held to the room left beside the slots his other carried goods will fill
  (`StorageContainerRoomCache::slotsForOtherCargo`). A carry-in and a put aren't, or two kinds and one last slot would each
  wait for the other.
- When a leg for another item is selected, the chain's goods become a record (`goodsRideAlong`, `suspendGoods`), and an
  armful stays in his arms. Going back to an item he has adopts its record.
- After a pickup for storage he decides again while he has a free slot and can bear more weight, or has room for more of the
  same item.
- Choosing a carry-in chooses the delivery for every record (`Task::chooseDelivery`). Each put ends its chain, the next
  decision picks the next item's carry-in, and nothing on its rung comes between.
- With several items gathered, a carry-in to another storage container than the load's ranks last while the load's own takes
  the item.
- At each put `mostToPutIn` splits that item between this storage container and any where it would score better, as for a
  load of one kind.
- An armful for storage waits in his arms while the other items go in, whichever goes first. Between two puts an urgent need
  waits for it, and a critical one doesn't.

Loads for a craft or a build site stay one item.

#### A trip that ends for other work

The gathering rank puts the source a hauler adds to his goods from ahead of everything on its rung, so toward storage that
source has to earn it (`AIDecisionSystem::weighTopUps`, once every option is scored). The best of those sources, of whatever
item, is weighed without its rank, by what
goes first and then by score, 150 of it for an item he already has some of, against every other option on the rung that he could do,
the carry-ins aside. While he holds goods he could bring in, a stocking option is as far as the walk it adds to that: its
whole trip and the way on from its container to the one his load goes to, less the straight walk to that one (`LoadWalk`). While the source wins he takes it. When another wins, or no source is worth adding from (each adds too much to the walk in, or costs less to come back for), the source ranks last and the carry-ins of those goods take
its place (`kGatheringRankBringsIn`): he brings in what he holds, and his next decision takes the other. An armful he gathers
for one storage container goes to the best that takes it, past the guard that otherwise keeps an armful to its own delivery.
Goods cut or picked up while it was short of its minimum (`Task::boundFor`) go to that
one alone while it takes them and is still short, and by score after that.
The delivery is chosen from then on, so nothing on its rung turns him from it, and he never puts his goods down to go sooner.
A load for storage (`boundForStorage`) whose claims ended with it still on him (the player took him over; `Task::abandoned`),
or whose storage container takes no more of it, is brought in the same way, with nothing added to it. What is left of a craft
or a site has no rank and competes by score.
A gathering for a craft or a build site is left alone: it goes on while its next source is worth adding from.

The other work has to be some he could do (`workOnceDelivered`): offered to him, so with a source he knows, a way there and on
to where it goes, and his row for it on. One his load leaves him no room for counts if there is room without it, all kinds of it. It is shown
as no room with no source asked, and its source and the way there are looked for only while his trip could end for it, he is
bringing his goods in to go for it, or it is a refill and he is at other work (`roomIfHisTripEnds`), and only once it could be what he does. The most it could score is
its score with all that goes by the source at its best: the trip no longer than the straight way to its container, the longest
any pile of it he knows has waited, and the highest number he has for a row it may fall under (`mostWithRoom`). The most
promising is asked about first, until none left could beat the source he adds from, or the best he could go for next
(`unaskedMostFirst`). The pick is the one asking about them all would make.
Somebody's thing he couldn't lift is not offered, so it doesn't count, nor does work whose thing another holds.

Two haulers don't both end their trips for one thing. Each who walks goods in to storage notes the work he goes for next in
`DecisionTrace::next`: its root, item, source, and how much he would bring (no more than he can lift with the goods down).
Another hauler counts that as arriving, and as gone from its source. A haul is covered once the storage container has no room
beyond it, or for a refill nothing short, or its source nothing left. A refill may be met from another source, so with the one
he would pick spoken for its query is asked once more for the first that is free, in reach, and not refused him, looking no more than eight past those spoken for. That is no claim: a colonist with free hands takes the work first.

A pull between storage containers is no leg of a gathering: it takes no gathering rank. Its delivery is chosen at its take
(`Task::pulledFrom`, kept on the record a need leaves and on the note of goods whose claims ended), so no pile tops it up and no other storage container gets its goods while
the one they were pulled for takes them. The one they came from may be nearer and score better, and he would pull them out again, so it gets them back only when no other takes them. A pull's withdraw commits what it lifted, no more than its claims named, without reading the destination's need again, as the pull was sized to
it. A source storage container another holds, ranking ahead of the one picked, is its own Reserved
row naming the holder. A need that interrupts a pull keeps its goods as a chain's suspended record,
which the carry-in takes on.

### Hauling what somebody owns

A thing somebody owns goes to storage by its id (`ChainGoal::uniqueItem`), one a trip, whoever hauls it. The entries and
chains are `haul_pile`'s, off the ground, and `pull_from_container`'s, out of storage, but no query picks its source or
its destination.

- `StorageGoalSystem::ownedHauls` lists what there is to haul, made at each poll and at once when an owner changes: each
  owned thing lying loose or in a storage container, with the containers within 50 m of it that it could go in, 2 km for one short of its minimum, the best
  first (`storageFor`). What is on somebody, a pack laid by, and what a step of its owner's change of clothes names are left out, and so is
  one already in its best container: its owner's own of the highest level that accepts it, or, with none of theirs, the
  shared one that ranks highest.
- A container takes it (`containerTakes`) when it accepts the kind, has room under its maximum, and is shared or the
  owner's own. One nobody can stand at is left out.
- `mayPull` with the thing says which moves are allowed, and they only go up: from the ground, a container that doesn't
  accept it, or somebody else's, to any that takes it; between shared ones as shared goods go, the giver's minimums and
  the rule that names the item, or the taker's shortage, included; from a shared one of any level, down past its minimum, to the owner's own when that is worth
  more; between two of the owner's own to a higher level alone. Nothing goes from the owner's own to a shared one
  while theirs accepts it.
- `storageWorth` is the level times the StoragePriority weight, the distance factor from the thing to the container, and
  the OwnContainer weight (1000) for the owner's own. `rankStorage` puts the shared ones short of their minimum before
  the other shared ones, and weighs the owner's own by worth against the shared one whose turn it is.
- `OpenStorage::waysFor` (ColonyStock.h) says which of them it may still go to, the best first, counting what others are
  bringing as there: room, maximum, shortage, and `mayPull`. The pick, the turn to another container on the way, and the
  work table all ask it.
- That picks the place alone. Which job he does next goes by the same score as for shared goods, and only a shared
  container gains by being short of its minimum.
- He is offered a loose one only if he remembers it, and one in storage if the colony knows the container. He takes it to
  the first container he has a way to. On the walk `keepsHaulBound` asks again, and turns to the next best when the
  first no longer takes it, can't be stood at, or has no way to it. With none left, he sets it down.
- A container he finds no way to on such a trip is kept in `SourceReachMemo::waysToProve`. It is one failed trip, and then
  he is offered none there until a route, asked in the background, finds a way. He takes the thing to the next best meanwhile.
- He holds a Use on the thing until it is put, and Inbound and In-flight as any haul does, so shared hauls and refills
  count it as coming. Another's claim on it, its owner's own walk to it included, keeps it from being offered.
- It is never his to use, wear, or keep, and his own no more than another's. Called away, or with no container left for it, he
  sets it down where he is (`Task::abandonedThing`, `setDownWhatIsNotHisToKeep`), to be hauled again. Of his own he keeps
  the tool that the work he turns to takes, when he has no other of his own on him (`isToolFor`), and what a step of his change
  of clothes names. Given to him on the way, it is his and the haul ends.
- Its owner waits while a hauler has it or is on the way to it (`isMovingThing`), for a garment only if they could fetch
  it from where it lies, or, once it is carried, from the container it is going to. A haul that hasn't lifted a garment ends when its owner's
  change of clothes names it. A tool's owner knows where it was put (`rememberOwnTool`).

### The harvest for a goal

```xml
<colonyWork>
  <work id="cut_for_goal" goal="harvest" category="gathering" rung="opportunistic_work" gathers="true" skill="Farming">
    <source query="cut_for_goal"/>
    <chain id="cut_and_carry_in" withoutHauling="cut_and_leave"/>
  </work>
  <chain id="cut_and_carry_in">
    <go to="source"/>
    <do action="harvest" claims="use"/>
    <go to="destination"/>
    <do action="deposit" claims="inbound in_flight" amount="carried"/>
  </chain>
  <query id="cut_for_goal">
    <from yields="goal"/>
    <weigh fact="trip_seconds" by="-1"/>
    <weigh fact="marked" by="9000"/>
  </query>
</colonyWork>
```

The sources of the cut, the pile pickup, and the pull rank by [what the whole trip costs](#what-a-source-costs). A
marked plant wins over an unmarked one up to 9,000 s dearer, which is 300 m of walk.

The inbound and in-flight on the deposit are sized at selection from the cut's expected yield, and
rewritten when the cut lands to what it landed, capped at the root's need: the in-flight is what keeps
a second colonist from cutting what this one's cut covers. The site clear is the same shape with the
`clear` action and no deposit: it brings nothing toward a need and is never a leg of a gathering.

### Cutting without hauling

```xml
<chain id="cut_and_leave">
  <go to="source"/>
  <do action="harvest" claims="use"/>
  <drop to="ground"/>
</chain>
```

A colonist the player forbids carrying a cut's goods in sets them down where he cut them, and goes on to the next plant.
Whoever may haul carries them from there. The whole yield lands beside the plant as it is cut, none of it by way of his
hands or pack (`TakeSource::leavesGoods`), so a full pack neither stops the cut nor keeps part of it.

- **When.** A cut for a goal is left when the row its carry-in falls under, for that item and that root, is off for him:
  with Supply off and Stock on he carries what he cut for a storage container and leaves what he cut for a bench. Work whose
  own `<chain>` ends in `<drop to="ground"/>` leaves its goods whoever does it, as `gather_seed` does, whose field nothing is
  brought to ([Gathering the first seed](./crops.md#gathering-the-first-seed)). A mark
  has no root to carry to, so a marked cut is left when he may carry its goods nowhere. A delivery he is on he finishes first.
- **When the player changes it in mid-cut** the cut under way goes on, as other work never puts a cut down; still walking to the
  plant, he takes the other chain at his next decision. Switched on in mid-cut, he sets the goods down there and may then
  carry them in; switched off, he ends with goods nothing claims, and sets them down.
- **What it claims.** Use of the plant, and nothing toward the goal. An in-flight would take the units off the root's need
  while nobody is bringing them, and a crafter with the same goods in a box beside him would wait for the tree.
- **How much is cut.** With nothing in flight the root goes on reading short, so a cut to be left is offered only against
  what is short past the goods at hand (`AIDecisionSystem::cutShortfallOf`, worked out once an item a decision): what every
  goal near him wants, less what is stored that those goals may take or is on its way to storage, less the unclaimed units
  lying loose that anyone in the colony remembers, less the most the other cuts under way to be left can give. An armful
  someone holds counts as lying for what he is not on his way to deliver. Crafts and sites have the goods first, storage
  containers what is over. So two choppers together never pass the need by more than one plant. A colonist who carries his
  own cuts in counts only the cuts under way to be left. What lies loose is counted only for a cut to be left
  (`countLying`), and only until it covers the need. What is short by a category's total is met by a cut of any of its
  items, so whatever there is of the others counts there too, cut, lying, or stored, whether or not any cut is still open for
  it (`AIDecisionSystem::stillToCut`). Goods there are of an item count once against the own minimums of all the storage
  containers near him together, so what covers one leaves the other's to be cut. Goods another storage container wants by name are that one's first. Each item is
  counted once a decision (`GoodsAbout`), however many storage containers are short.
- **Beside an item short of its own minimum**, what is cut or pulled for the category alone leaves room for what of that
  item is on its way or being cut to be left, and not for all it lacks: he who has claimed some may never get there.
- **Stored goods count for whoever may take them**, by the rules a fetch follows (`ecs::leavesMinimum`,
  `ecs::destinationRank`). A bench or a site may take the last unit, so one beside a box at its minimum is never his to
  cut for; the box is once goods have gone out of it. A storage container short of its minimum may draw on any other,
  whatever the two's levels, for what that one holds past its own, which is why one that takes any wood and asks for none
  doesn't keep the cutting going: the hauler fills the short one first, and what lies in the other is there for it. What
  is stored is summed once an item a decision, so a colony with many storage containers short of the item reads them all
  once and not once for each.
- **Only goods someone can get to count** (`AIDecisionSystem::someoneCanFetch`). Storage containers and piles past
  `kWorkDistanceLimitMeters` of him are out, as the goals there are. So are goods nobody can get to, or a room walled shut
  round a full box would stop the cutting for good. The question is put first to whoever the player lets carry the item in,
  not to the chopper, who never goes for it and so never finds out: one of them has to be connected to a place to stand
  beside the goods, the test every option passes. The mesh has no split at a wall, so a walled-off pile is out once one of them has
  looked for a way and found none (his `SourceReachMemo`), and in again if another who knows of it hasn't. With nobody to
  carry it the chopper's own reach is asked. No route is asked for.
- **A pile no hauler can get to still counts when the chopper can** (`countLying`): he knows of it, his ground joins a place
  to stand beside it, and nobody in the colony has looked for a way to it and found none. One who has may be on
  the other side of a wall from both, so then his own way is worked out at once, by the doors he knows, past the walls he knows
  and again past those each of them knows (`WayLook`, at most 2000 steps for all the piles of a count; a pile they don't settle isn't counted that
  time, and nothing is recorded against it). The piles he had a way to at the last count are asked about first, then those
  asked about longest ago, the nearest of them first, so piles he can't get to never keep one beside him out for good. Else, with the only hauler on other
  ground, he would cut for ever, as nothing he left there would count. Stored goods count only by who can fetch them.
- **The place to stand is searched for once.** A colonist at his plant may decide time and again, with as many piles to ask about
  as lie short of the need. Whether someone on a given piece of ground can stand to work a spot
  (`NavigationSystem::hasStandPointOn`) turns on the mesh, the placed obstacles in it, and the built walls, not on where on
  that ground he is, so the answer is kept across decisions and colonists. All of them are dropped when any of the three
  changes (the mesh's `epoch`, which every patch moves; the count of changes to the obstacles' keys; the construction
  world's `version`). The mesh's `connectivityEpoch` would not do, as it stays put when an obstacle lands in open ground.
  What else decides (memos, memories, claims, what a pile holds, who may carry) is read each time, and so is the room
  beside a storage container with a use area, which placed items change with no patch.
- **He finishes the plant.** Goods left are for whoever wants them, so the goal he cut for being met, or another being
  shorter, does not turn him from a plant he has set out for.
- **The pile is known as it lands.** Sight looks at a colonist one update in five; until it did the goods would be neither
  claimed nor known, and he would set out to cut the same again. `rememberLandedPile` files a landed pile in the memory of
  each colonist standing where it was let go.

Goods he already has when the player forbids him to carry them (one-hand goods in the pack too) are set down at his next
decision, once every row they could be carried in under is off (`setDownForbiddenGoods`). What a delivery under way claims
goes on, and his food, his tools, and anything he owns stay on him. With some row still on he keeps them for it, and they count toward no root
he may not bring them to, or a spare stick in his pack would meet the bench's need for good and leave him idle.

### The craft and its carry-ins

The craft ships in `assets/config/work/crafting.xml`, category `crafting`:

```xml
<colonyWork>
  <work id="craft" goal="craft" category="crafting" rung="committed_work" skill="Crafting"
        label="Crafting {}" awaiting="Crafting {} (awaiting materials)" unexplored="Crafting {} (use area unexplored)"
        card="Crafting">
    <chain id="craft_at_station"/>
  </work>
  <chain id="craft_at_station">
    <go to="destination"/>
    <do action="craft" claims="slot"/>
  </chain>
</colonyWork>
```

The craft's inputs come through the craft goal's children, a haul goal and a harvest goal per input,
which `haul_pile`, `pull_from_container`, `cut_for_goal`, and `carry_in` serve with the station's store as their destination
and the craft as their root, so any number of colonists provision one order in parallel through their
in-flight claims and none over-delivers. For an input that takes any one cloth there are goals for each cloth there is enough
of, and the first chain that starts on one settles it for the job; the goals for the others close at the next poll. The craft step holds the station's slot from selection, and
the craft option is offered only for a station the creature can reach.

Work whose acting action crafts is offered for its goal whether the goal waits on its materials or not, and its row
reads the station as it stands at the decision, since the goal is kept up only at its system's poll: a station that is
no working station (in its crate) or whose current job names no known recipe gives no row; one whose use area has no
room on seen ground is a NoSource row reading `unexplored`; one whose store lacks an input of the job, the inputs
summed, or whose job has not settled on a cloth, a NoSource row reading `awaiting`; any other is the option, Reserved while another holds the station's slot,
its holder read as "station in use by" them. `{}` in a craft's text names the station's current job by its recipe's
label. A craft whose station no longer holds the job's inputs when it starts ends with no refusal, so the crafter
decides again at once.

### The build

The build ships in `assets/config/work/building.xml`, category `construction`:

```xml
<colonyWork>
  <work id="build" goal="build" category="construction" rung="committed_work"
        label="Building structure" card="Building">
    <source query="builder_spot"/>
    <chain id="build"/>
  </work>
  <chain id="build">
    <go to="source"/>
    <do action="build" on="destination" claims="slot"/>
  </chain>
  <query id="builder_spot">
    <from goal="spots"/>
    <weigh fact="distance" by="-1"/>
  </query>
</colonyWork>
```

`on="destination"` makes the do step work on the blueprint while standing at the spot. A build goal
with no spots (an opening) has the blueprint's nearest walkable point as its one candidate, its route
ending beside the wall when that point is inside a built one ([task claims](task-claims.md#build-and-deconstruct)), and
takes no claim; a wall's builders stand on a side its goal allows ([task claims](task-claims.md#build-and-deconstruct)). A site ordered demolished is not offered as build work, and a build step on it ends
before it adds work, the build action's open-ended work checking its site each tick
([Construction work](#construction-work)). Materials reach the site as a craft's inputs reach
its station, through the same children of the build goal and the same haul, pull, cut, and carry-in entries.

The option's distance is the structure's own place's, wherever the builder stands to work it, as is any work
option's whose `<work>` acts on a structure. A destination no step of the chain walks to is not reach-tested
at selection, so the blueprint itself is never asked a route. A work chain whose `<work>` its guards would
refuse on the structure it acts on (built, ordered demolished, back to its clearing or its materials, or
gone) is not held against lower rungs by the rule that keeps a running chain no option names: no work is
left to hold it to. The chain's id is the work entry's, `build`, the name the `work` task group gives it.

### The other work

| Work | Goal | Rung | Chain |
|---|---|---|---|
| `deconstruct` | deconstruct | `committed_work` | go to the structure's nearest walkable point; `deconstruct`; no claim |
| `place_packaged` | place_packaged | `committed_work`, `goesFirst` | `have item` the packaged thing, fetched by go to it and `pickup_packaged` with `claims="use"`; go to its placement target; `place_packaged`. A carrier who selects anything else sets it down still packaged, off any site but one he stands on that is still being cleared |

The placement ships in `assets/config/work/placing.xml`, category `construction`:

```xml
<colonyWork>
  <work id="place_packaged" goal="place_packaged" category="construction" rung="committed_work"
        label="Placing {}" carrying="Delivering {}" card="Placing" goesFirst="true">
    <chain id="place_packaged"/>
  </work>
  <chain id="place_packaged">
    <have item="goal" fetch="lift_packaged"/>
    <go to="destination"/>
    <do action="place_packaged" on="target" claims="use"/>
  </chain>
  <chain id="lift_packaged">
    <go to="target"/>
    <do action="pickup_packaged" claims="use"/>
  </chain>
</colonyWork>
```

The teardown ships in `assets/config/work/deconstructing.xml`, category `construction`:

```xml
<colonyWork>
  <work id="deconstruct" goal="deconstruct" category="construction" rung="committed_work"
        label="Deconstructing structure" card="Deconstructing">
    <chain id="deconstruct"/>
  </work>
  <chain id="deconstruct">
    <go to="destination"/>
    <do action="deconstruct"/>
  </chain>
</colonyWork>
```

A foundation's site is cleared by marks ([Colony orders](./colony-orders.md#region-marks-clearing-through-marks)): the
site marks what stands on its footprint, and the marked entries in `assets/config/work/orders.xml` cut each, under the
Clear site row by its `<match root="build">`. Their `marked_thing` query weighs
`destination_distance`, and a region's mark's goal stands inside its footprint, so the site's things rank by the whole
trip, to the thing and on to the site; a work option whose source query weighs `destination_distance` and whose chain
walks first to that source is as far as that whole trip. A source a take cuts is gated on the tool its cut names (the
query request's definition gate), so a colonist without the axe is offered no cut of a tree, and a work entry whose take
draws from its source (a cut, a pickup from a pile, a withdraw from a storage container), and whose source query knows of
no source, none remembered or every one gated out, offers no option and leaves no row; a source known but passed over (no
way to it, nothing left) leaves the option's no-source row, and work that takes nothing from a source keeps its rows. A
remembered thing another holds that ranks ahead of the pick shows beside the option as a Reserved row of its own; a
builder spot does not. The label's `{source}` names the source the query picked, for an entry with a source query. Work
whose entry has `stopsWhenWithdrawn` ends at once when its goal goes, as when its root goal does: a site's mark let go
(the site cut smaller, cancelled, or ordered demolished) leaves nothing to clear there. A walk to a thing the creature
has forgotten ends at once, as any walk to a remembered thing does.

A structure the chain walks to is worked from the nearest point a creature stands on: its own place where that is walkable
(a built wall's line reads as clear ground, and the route asked for it ends beside the wall, a built door's in its doorway),
else the nearest walkable point; with none it is no source. A work option scores with the colonist's level in the skill of
the first action its chain performs, so the teardown scores with Construction. A `<work>` is offered only on a target its
guards let it start on (Construction work), so a structure with no work left to undo, or whose demolish order was
withdrawn, offers nothing, and a `<work>` its
guards refuse at its start ends the chain with no refusal, the creature deciding again at once, as a builder arriving after
completion is cleared.

A goal whose destination is a packaged thing is offered with the thing as its option's `target`, where it lies, and the
spot and turn the player gave it, as they stand at that decision, as its `destination`; a thing another colonist
carries, one with no spot, or one whose spot something lies on (its goal is `Blocked`), offers nothing (for a crate marked to be carried off, whose work is `carry_off_crate`, the
spot is the ground its mark names, with no turn, and nothing is offered to a creature that hasn't seen it there), and for a thing the creature carries the option
reads its entry's `carrying` text, on the entry's rung as before he lifted it. The install puts it down at that destination, position and turn together. A work
chain on a packaged thing whose spot the player took away is not held by the rule that keeps a running chain no option
names. The target an option of work names itself, with no query to pass over what claims take, shows Reserved while
another colonist holds the use a step of its chain would take on it; a use on a thing the creature carries is not taken,
since it is his.

---

## Rungs

The ladder is a list of named rungs, in order, declared once in `assets/config/arbitration/`:

```xml
<arbitration>
  <ladder>
    <rung name="survival"/>
    <rung name="critical_need"/>
    <rung name="low_mood" bumps="true"/>
    <rung name="player_order"/>
    <rung name="urgent_need"/>
    <rung name="own_unfinished_work"/>
    <rung name="committed_work"/>
    <rung name="ordinary_need"/>
    <rung name="opportunistic_work"/>
    <rung name="idle"/>
  </ladder>
</arbitration>
```

No entry writes a tier number; it names a rung, and the rung's position is its tier. The rung for
assigned colony work is `committed_work`, since "order" means only a player's order, and the mood rung
is `low_mood`. This document is
the authority for the ladder's rungs and their order; [Colonist task arbitration](./colonist-task-arbitration.md)
is the authority for the (rung, score) key and the switch gate.

A rung with `bumps="true"` is a bumping rung: a chain selected on it takes a claimed target's use or source share from
a holder on a lower rung who has not reached it, and that holder's task ends ([Task claims,
Bumping](./task-claims.md#bumping)). `low_mood` is the one rung marked, and by the owner's 2026-12-11 decision (below)
it is the only rung that does this. The mark is the ladder's data, so no entry and no engine code names a rung for it.

| Chain | Rung |
|---|---|
| a need's chain | `critical_need`, `urgent_need`, or `ordinary_need`, by the need's level |
| a low-mood behavior | `low_mood` |
| a player's order | `player_order` |
| a step of a change of clothes | the `rung` its `<changeClothes>` names, `own_unfinished_work` for a human |
| work whose root is a craft or a build, a craft, a build, a teardown, a site clear, a placement being carried | `committed_work` |
| other colony work | `opportunistic_work` |
| an idle chain | `idle`, but one that looks for a need's source is on that need's rung ([The place he idles about](#the-place-he-idles-about)) |

`own_unfinished_work` is where a craft under way ranks against a switch: no other work order takes a crafter off his
running Craft action, only a rung above it. The held-craft options [Interruptable crafts](#interruptable-crafts) gives
it are not built yet. `survival` is reserved for
the threats of [Interruptable crafts](./interruptable-crafts.md#the-ladder), and no entry names it.
Within a rung an option serving a need ranks before one serving none, and among options tied on score the one serving
more of the creature's needs ranks first. The score is arbitration's, after the gathering rank and what goes first: distance, skill, the hysteresis
margin, a mark, the colony member's priority for the work's row, and for stocking the storage container's level, what it
lacks of its minimum, more of the same goods, and how long they have waited.

---

## Idle and player orders

An idle chain is a behavior's `<idle>` row, offered on the idle rung, except one with `searchesFor`, which is offered on
the rung of the need it looks for a source of, and only then ([The place he idles about](#the-place-he-idles-about)). A
creature's idle rows rank in its order ([Creatures](#creatures)), ahead of any score, so a human gathers food before it
wanders.

- With no option at all, the creature holds where it stands, with no task, and decides again at the interval; its
  reason reads "Waiting for the area to settle", or the search's own label while a search has no point to walk to. The idle hands rule runs then as at any idle outcome: a two-hand
  armful no root wants is put down.
- A wander is an idle row whose chain walks first to a place its query draws around the creature. With a nav system
  but no mesh it is not offered; with no nav system at all every point counts as walkable. It scores 0, since the
  draw and not the point's distance chose it, and when no drawn point fits it is no option at all. A search in that case
  ends the decision instead, for a few decisions.
- A walking wander decides once a second of play. Each decision keeps the
  point it walks to, draws none, and asks nav nothing, since its route exists. A wander whose route failed, or waits
  on ground still to be meshed, takes a fresh point at its next decision: a drawn point is worth no more than the
  next draw, so the hold requirement 17 gives a target while ground is pending is not kept for it, and a failed point
  leaves no verdict. Ground is labelled as if every wall were open, so only a route tells him he is shut in: once a
  wander's finds no known way, his next points are drawn short of the built walls he knows
  (`SourceReachMemo::recordShutIn`), until his belief or the mesh's connectivity moves, or a wall he knows is
  between him and where it failed, and as long as the ground walked over below says he is shut in. Each is an angle, then a distance up to where his disc would be against the first
  such wall that way (`NavigationSystem::clearWalkFrom`), and an angle with less than `minRadius` clear gives none; he draws until `count`
  points fit, in 16 tries at the most (`kInsideWallsTries`), or `count` when that is more. A door he doesn't know is wall,
  as it is to his routes; one he knows is read as people pass it, open unless locked, for an animal too, though its
  routes pass only one that is always open or held open. With none that fits, as in a room too small for `minRadius`, he
  stands. A wall he doesn't know changes neither whether he is shut in nor how far he draws, only drops a point his disc
  would touch it at: he sets off, meets or sees it, and his route goes round. A walk a chain ends with
  ends where the movement does, not within reach of its point.
- What he is after can lie outside the walls too, and there may be more of it than he keeps verdicts for. So once three
  routes in a row to such things (a point drawn for a walk is none) found no known way, the ground he can get to is walked
  over from his side, by a route's own rules: his width, the walls and doors he knows, the doors locked to him
  (`NavigationSystem::extentWalkedFrom`). When that comes to its end, how far the ground reaches from where he stood in each
  of 16 directions is kept (`SourceReachMemo::recordGround`), and he knows no way to a thing or a storage container
  past it in any of them, just as with a verdict on it: `knowsNoWayTo` is the one question for both, asked by the queries, by
  the work he is offered and who could fetch for it, by the waits of the marks, and by the work rows' stalls. Past it means by
  more than the stand point beside it lies from it, his own width, and an arm's length. A point he would stand at himself, a
  builder spot or a drawn one, is held against it too. Things nearer, work sites, and creatures are asked about one by one as
  ever. When the ground hasn't come to its end in 2000 steps, or runs to the edge of the mesh, he counts as free. It is not
  walked over again for as long as a verdict lasts at the least; after that three refusals in a row have it done afresh, as a
  door locked on him since tells nobody. The refusals only say when to look, never that he is shut in, and one that came
  without a search, as for a mover held fast, doesn't count. The record goes when a verdict of its age would, or when a route
  takes him past it. Nobody else goes by it: the 16 directions bound the ground, and the corner outside an L-shaped room lies
  within them too. A colonist with no record of his own who stands within another's has his own ground walked over
  (`AIDecisionSystem::walkOverSharedGround`), so one who never looks for a way himself, as he may not carry, learns that he is
  shut in too. What others are told is only a route's own verdict.
- `gather_food`'s row carries `when="carried_food &lt; 1"`, so it is offered only while he carries
  no food, and its take shows NoRoom when the pack has no room for a unit of the yield.

### The place he idles about

A point drawn round where a creature stands, stroll after stroll, is a random walk with no end to it: a colonist with
little to do was once 172 m from home. So an idle row may name a place to idle about: `about`, a query that picks it,
and `keepHours`, the game hours it is kept, one never without the other. The query is asked only when the row is
offered and there is no place, or the hours are up, and the row's own chain then reads how far a candidate is from it
as the fact `idle_place_distance`. A chain whose query reads that fact without an `about` reads 0 for every
candidate.

A human's `idle_place` draws from three places, each with a weight: where he last slept (20, a bed or the bare
ground), where he last ate (3), and where he last worked (2). Sleep wins four times in five against the other two
together, so home is where he beds down, and now and then he hangs about the table or the bench instead. The places
are the engine's to note (`LastPlaces`, on the creature's `Memory`) as an action starts, so they cost nothing on any
other frame:

- `slept` when a sleep starts (an `asleep` action), wherever it is;
- `ate` when an action that consumes an edible starts, a berry from his pack out in the woods as much as a meal at a
  table;
- `worked` when an action starts that falls under any row of the work table, so a meal, a wash, and an hour with
  nature are not work, and neither is a chain the player's order or a low mood runs.

A place he has not got yet is no candidate, and one he can't get to or stand at falls out of the draw as any place
does. `ate` and `worked` carry `within="40"`, since having eaten or worked somewhere is no reason to cross the map;
where he slept has no limit. When what named the place moves, the place moves with it, so a feller whose work goes
from tree to tree idles by his latest one, if work is what was drawn.

With nothing to draw he idles about where his idling began. That spot is no place in the list: the query is asked again
at every stroll, and the spot is forgotten once anything else, a chain or the player's direct control, takes him.

`stroll_point` keeps the stroll itself as it was, 2.4 to 8 m from where he stands. A point within 10 m of the place
goes before any further off, and of the points the nearer to it the likelier. So he is mostly within 5 m of the place,
rarely beyond 15, and from far off he drifts back a stroll at a time rather than in one march.

That distance is a straight line, not the way he'd walk. With a river or a wall between him and the place, and the only
way to it a long way round, he paces the near side: he can get there, so it is in every draw, and the hours running out
don't end it. A need, a job, or a sleep that takes him elsewhere does.

A walk with no end to it is also how a colonist finds what he has never seen, so one who comes to harm for want of a
source is not held to a place, nor to his work. That is the human's other idle row, `common/wander`, which asks for no
place, and its `searchesFor` lists the needs its walk looks for a source of. At each decision the needs it lists that are
urgent, and that he knows no source of he can get to, are missing one. With any missing the row is offered, on the rung
of the most pressing of them: an urgent hunger sends him looking before his work, and a critical one before the player's
order and out of his sleep. With none missing it isn't offered at all, and it is never on the idle rung. So a source he
knows of but has to wait for, held by another, regrowing, or refused him a moment ago, is no reason to look, and he works
or strolls in the meantime. The search meets no need itself, so on its own rung any option that does comes first, and
water he sees on the way is drunk at once.

While what he is doing serves another need that is still urgent, no search is offered. Worn out and dying of thirst, he
sleeps until his energy is no longer urgent, looks for water until he is worn out again, and so on by turns of hours;
without the rule the search took him out of bed at every decision and the bed took him back at the next. A sleeper who is
no longer that tired is still woken by a critical thirst.

Of two needs on one rung, the one he has set out to meet comes first while the chain that meets it runs, however near the
other is met (`orderRank`). Sleep is met where he stands, so without this one tired on his way to far water would lie down, get up
a little less tired, and turn to the water again, every few steps. A need on a higher rung still takes him off it, and it
ends if no source is left to him or his way is lost. A search meets no need, so it holds nothing this way.

A try of the search can come to nothing two ways: none of the points it draws will do, or no known way leads to the one
that did, as when he is walled in (the draw takes walls as open, and only a route knows better). When no point will do he
goes on with what he was at, if it is still his to do, and draws others at the next decision, half a second or so;
otherwise he stands until then, rather than start on work he would leave again. The order he holds and the work he put
down stay his meanwhile. After four tries in a row that came to nothing (`Task::searchMisses`) he gives the search up for
15 seconds and does whatever ranks below it, taking down the wall that shuts him in included. Then he tries again, and one
more try for nothing gives it up again; a way found starts the count over. Without the wait he would swap between his work
and the search wherever only the odd draw finds a point, and a walled-in colonist, whose every draw finds one, would never
get to the wall.

What fills both his arms is set down as he sets out, and what is left of
the work he left stays his to go back to but holds no goods meanwhile, as when he sleeps
([Task claims](./task-claims.md#interruption-by-the-colonists-own-needs)).

Hygiene and recreation are left out of `searchesFor` on purpose, since nobody is harmed by going without. No need says
so in its own data, so the row names the two; a mod whose need is as pressing names it there too.

The missing needs are on his trace (`DecisionTrace::needsWithNoSource`, a bit per slot of his need list), for whatever
tells the player so. They are about the needs and not about what he is doing: they are settled at every decision, so they
read the same while he follows an order or sleeps. One the player controls makes no decisions and reads none. One who has
left the colony still decides, and reads as anyone does.

The row, the weights, the hours, and the distances are all data. A mod can idle its people about a
bed they have seen (`<from kind="bed"/>` in `idle_place`, with a distance bound of its own), change what he leans to, or
leave `about` out: `common/wandering`, which a creature with no place of its own includes, is the plain walk.
`human/wander_off`, the low mood one, asks for no place either.

A player's order is a chain run on the player-order rung, with the target the player clicked as the
chain's target:

```xml
<orders>
  <order id="harvest" label="Harvest" on="harvestable" chain="harvest_target"/>
  <order id="relieve_here" label="Relieve self" on="ground" chain="relieve_at_target"/>
  <chain id="harvest_target">
    <go to="target"/>
    <do action="harvest" claims="use"/>
  </chain>
  <chain id="relieve_at_target">
    <go to="target"/>
    <do action="human/urinate"/>
  </chain>
</orders>
```

`on` says what the context menu offers the order on. An order takes the claims its chain names by the
same rules as anything else, and takes nothing from anyone. A mood episode takes the thing a colonist carrying out an
order is on his way to, and the order is cancelled, not delayed (the 2026-12-11 decision below; [Task claims,
Bumping](./task-claims.md#bumping)). There is no "move here"
order. Moving a
colonist is direct control: direct control suspends the AI, snaps the click to walkable ground, and returns the creature's
work to the pool ([Player control](../design/features/player-control.md)). Direct control and player
orders are unavailable to a colonist in a low-mood episode.

An order given is held on the colonist and offered at each of his decisions on the `player_order` rung, its
target the one given, so it waits behind anything the ladder ranks above it and runs once nothing does. Once an
interruptable action of its chain has begun its work is under way, and from then it is offered on
`own_unfinished_work`, below an urgent need ([Interruptable Crafts](./interruptable-crafts.md), WOR-1407). Its
option is its running chain by the order and the target, so an order's chain walks first to that target: a chain
whose first `go`, through `run` and `have` steps, asks a query is a load error. An order takes the target its `on`
names: a place for an order on the ground, a remembered thing with the capability for one on a capability. Only a
colony member is given an order. There is no queue of orders: a second order replaces the first, and a running
order's chain whose order the colonist no longer holds (replaced or dropped) is held against nothing, so it is
taken off at his next decision once a non-interruptable action finishes, whether or not the second order can be
done. An order keeps the colonist's suspended work as a need's chain does, so he goes back to that work after it.
A need's option that takes him off his order's chain puts the order down (`OrderStage::PutDown`): kept on him and
offered on its rung, so he takes it up once the need is seen to. A need already urgent when the order's work went
under way does not put it down, until it is critical (`PlayerOrder::urgentAtWork`). The order is dropped when:

- its chain ends, finished or refused as it starts; a refused order leaves no refusal on its target;
- running, its option cannot be done at a decision (no known way to its target, no target), or its route fails;
- waiting (given or put down), its option cannot be done at a decision where nothing on a higher rung is selectable, so it is
  what he would do; behind a higher rung it waits, since what keeps it from him may pass first;
- another option than a need's takes the colonist from its chain, or a need's takes him from a task bumped from its
  target;
- a mood episode begins while the order is put down (an order given and never begun waits behind the episode);
- the colonist leaves the colony, at his next decision; a running order's chain is then taken off as above;
- the player takes direct control, which wins over an order; a colonist under direct control is given none.

---

## Changing clothes

A colonist is told what to put on and take off, and does it between jobs. Which garments, and why, is chosen elsewhere
([When they choose](outfits.md#when-they-choose)): `ecs::changeClothes(world, colonist, steps)` is the one entrance, and takes the garments in order, each
one to put on with the condition it goes on for, or one to take off. The condition stays with the garment while it is
on (`UniqueItem::putOnFor`) and is cleared as it comes off. A garment that is on already only has its condition
changed, and is theirs again if nobody owned it. What is no garment, somebody else's, on another colonist who isn't hauling it, or a shared one in a place they have never seen is
refused and returned. The steps replace the ones given before that aren't done; what is still to be put away, taken
back, or put on again after a night is kept.

```xml
<changeClothes putOn="put_on" takeOff="take_off" putAway="put_away" takeBack="take_back" rung="own_unfinished_work"
               putAwayWithin="30" stretchHours="4" stretchWithin="50" idleHours="1" replacesWithin="0.15" lookAgainHours="1"/>
```

A behavior holds at most one `<changeClothes>`, and a creature's behaviors bring at most one between them. It names
the chain that does each kind of step, the rung they are offered on, and how far, in metres, what came off is carried
to be put away. `stretchHours`, `stretchWithin`, and `idleHours` say what work is worth dressing for
([A stretch of work](outfits.md#a-stretch-of-work)), `replacesWithin` how alike a garment and what it replaces must be
([Letting go](outfits.md#letting-go)), and `lookAgainHours` how often somebody short of one looks round for it
([Something turns up](outfits.md#something-turns-up)). The human's is `assets/config/behaviors/human/dressing.xml`. A creature with a chain that takes its gear
off to sleep and no behavior with a `<changeClothes>` to put it on again is a load error.

The steps not yet done are the colonist's `ClothesChange`. Each decision offers the first one that can be done, as an
option whose target is the garment itself, wherever it lies or on them. It is offered while they are at nothing, idle,
at a change of clothes already, or in a chain on its way to a sleep, never in the middle of another need's chain, work,
an order, or an episode. Putting one of those but work down for work is the end of it: they stand still where they are,
and what they laid by goes back on before the work begins. With a crate in their arms, or goods still on them that they
would bring in next, it is offered on the idle rung, so that is finished first; what they laid by to sleep is the
exception, and goes on before any work.
Because the rung is above ordinary needs and work, a change once begun is gone through with, and an urgent need or a
player's order cuts in: they go as they are, the garment they had fetched stays with them, and the steps left are
offered again after.

Somebody who would only go back to bed isn't dressed first. While a sleep is on offer, or is what they are at, no step
is offered unless there is work they can take that ranks above it, and that work is held for them while they dress
([A job held while its colonist dresses](task-claims.md#a-job-held-while-its-colonist-dresses)). A step chosen for bed (`ClothesStep::beforeBed`) is the
other way round: it is offered only when that sleep is what they would do next, on its rung and ahead of it, whatever work
the sleep takes them from, and not once they are about to drop.

- A step whose garment is gone, given to somebody else, on somebody else who isn't hauling it, or needs both hands to
  carry is over, with a line in the log.
- One whose garment there is surely no way to is over too, and haulers may take the garment. While that isn't known
  (`knowsNoWay`) the step waits: they have no nav label, the ground there isn't meshed, or the route is still being asked.
  One laid by to sleep always waits. What they were told to wear is chosen again once there is a way.
- One whose garment another colonist has claimed, or is on its way between two places, waits, and the next step is taken
  meanwhile. One a hauler has waits only while they could fetch it from where it lies, or, once it is carried, from
  where it is going.
- An owner knows where their own things are, wherever those were moved to. A shared garment is only fetched from where
  they remember a pile or a storage container; once they remember neither, the step is over.
- With no hand, belt, or pack slot free for the garment, a spare tool goes for good (`toolToPartWith`), not one the player gave them or the one in use. Without one they set
  one thing of their own down, fetch it, and pick that up
  again right after (`TakeBack`). With nothing they can set down, the step is over once it is the last.
- One dropped from the list after they had taken it up, or while they are taking it, is put away like anything that came
  off, and is shared again if it was shared when they took it. So is one that was on its way to be put away or taken
  back when it was asked for.

Putting on a shared garment makes it theirs, from the moment they pick it up.

### Where what came off goes

`ecs::whereItGoes` is the one answer to where a colonist's own thing goes, the first of these that takes it:

1. on them, in the pack, while it is theirs and nothing else they carry, wear, or are about to put on fills the same slot;
2. the best storage container within the distance that takes it, their own or a shared one they know of, by the same
   worth a hauler goes by ([Hauling what somebody owns](#hauling-what-somebody-owns));
3. on them after all, while it is theirs and the pack has room;
4. the ground where they stand.

It stays theirs in every one. Two moments have rules of their own: a garment in a hand that is needed for something else
stays with them, on the belt or in the pack, and gear laid by to sleep lies beside the bed. For a storage container they carry it there as a step of its own (`put_away`), filed as
the garment comes off, so an interruption leaves it with them and the step for later.

### Gear laid by to sleep

The chains that sleep in a bed or on the ground run `lay_gear_by` before the sleep, `when="wears_gear"`: every pack and
piece of armour, by the garment's own definition (`onBack`, `armour`), comes off and lands beside them as a pile of
its own, as near as there is free ground for it ([where a drop lands](bulk-materials-carry-and-felling.md)). For each one a step to put it on again is filed ahead of the rest of their change, with the condition it
was on for, so it is offered as soon as they are up to stay up, and before any work. A night broken by a need leaves it
lying: they go as they are, and tired still, they go back to bed.

- Until then the pack is a place its owner takes things from, food and tools alike, as from a storage container: a
  `<from container>` row lists it for them and for nobody else (but for a tool in it the player gives to somebody:
  [A cut whose tool he goes for](#a-cut-whose-tool-he-goes-for)), however they are asked for, and the walk, the claim, and
  the take are the ones of any container. Hungry at night they walk to it, eat, and go back to bed. An axe in it is one
  they have, so they don't fetch another. Nothing is ever put in it.
- It stays theirs, so nobody else takes or hauls it, however long it lies. Only its going on, or its being theirs no
  longer, ends the step. While there is no way to it the step waits.
- What is in the pack stays in it, as the `LaidByPack` on the pack's own item, and is back among their things once they
  wear the pack again. Only the goods of work set aside stay on them, so that work is still theirs.
- Room for work, slots and weight both, is judged as if what is in the pack were on them (`ChainDecision::forWork`),
  since they put it on before any work. One there is no way to, by the verdict its step waits on, is left out: they go to
  work without it. Were a pack beside the bed left out too, a haul they have room for only without it would get them up, and
  dressed they would have no room and go back to bed, all night long.
- When the pack is theirs no longer (they died, left the colony, or it was given to somebody else), what was in it is
  put down beside it.

---

## Requirements on the chain runner

Each comes from what the existing multi-step task code had to solve, and names the test that encodes
the lesson.

1. When a task or a step changes or is cancelled, the `Action` in progress is cleared with it
   (`WokenSleeperCarriesOutTheNewTask`, `EnterControlClearsInProgressAction`).
2. Same-task detection compares identity as [The runner](#the-runner) states, not the step, and a task
   whose route failed is always a fresh pick (`HysteresisHoldsThenYieldsThroughUpdate`,
   `StoppedWanderRepicksFreshTarget`).
3. The hysteresis margin is applied at scoring, as the in-progress option's bonus, and not again at the
   switch gate (`HysteresisResistsThrashButYieldsToClearlyCloser`).
4. The rung gate holds: a non-interruptable action blocks every switch, and an interruptable one yields
   to the same or a higher rung (`ActionCompletesWithoutReEvaluationInterrupt`,
   `WokenSleeperCarriesOutTheNewTask`).
5. A creature decides at once on no task, on arrival, as an action starts, on losing its work, on a need newly critical, on the first route
   failure, on a landed cut or gathering pickup, or on a requested decision (`requestDecision`),
   otherwise on the 0.5 s interval, 1 s while he strolls and not while he acts, and never every frame while a failure persists
   (`CrossingIntoCriticalDecidesAtOnce`, `AColonistWhoseEveryRouteFailsDecidesOnTheInterval`).
6. A step start that starts nothing ends the task, the target is checked on arrival, and stale memory of
   it is forgotten (`ACutWhoseTreeIsGoneEndsAndTheArmfulIsCarriedIn`,
   `AGonePileIsForgottenAndOtherFoodFound`).
7. A step is reported finished, and the next one begun, only when its effect took
   (`EatWhoseFoodVanishedFinishesNothing`).
8. Reach is tested at selection by connectivity without a path search, an unreachable option is
   skipped rather than frozen on, and a failed route leaves a verdict so its target is not picked again
   (`FoodSkipsEveryUnreachableNearerSource`, `WanderingColonistDoesNotRepickAFailedRoute`).
9. A target inside an obstacle gets a stand point beside it, and the step's work finds the target by its
   memory key, not by nearness to the stand point (`WideTreeIsHarvestedFromItsStandPoint`,
   `VanishedTargetIdClearsActionWithoutGrabbingDecoy`).
10. A new leg cancels the old route ticket, invalidates the path, and lets the AI ask a new route, and a
    route answer is applied only to the goal it was asked for
    (`AnAnswerForATargetLeftBehindIsNotApplied`, `OrderReplacedWhileAwaitingLeavesNoTicketBehind`).
11. A do step's action starts within 0.4 m of its target, because creatures bound for one point push
    each other apart (`ThreeThirstyColonistsAllDrinkAtOneShorePoint`).
12. When a selected chain's first action needs free hands, held goods are stowed or set down by the
    existing rules, a two-hand armful is never stranded, and a packaged item is set down still packaged
    (`ASwitchToBuildFreesTheHands`, `InterruptedTwoHandArmfulDropsOnceWithWholeQuantity`,
    `FurnitureWhosePlacementIsCancelledIsSetDownPackaged`).
13. Only what the creature remembers is targeted, and a regrowing or exhausted source is passed over at
    selection (`CannotFindUnknownEntities`, `RegrowingSourceIsPassedOverForAReadyOne`).
14. Every order the runner makes is total with a final tie-break, nothing depends on unordered
    iteration, and the only randomness is each creature's own draws (`EqualKeyBreaksTiesOnTiebreakId`,
    `WanderSequenceFollowsSeed`).
15. A decision scans no creature's whole memory and reuses its scratch buffers; name lookups, cache
    sizes, and route requests stay bounded as memory and time grow
    (`NameLookupsPerDecisionDoNotGrowWithMemory`, `StorageContainerRoomCacheStaysSizedToOneUpdate`,
    `RouteRequestsStayFewOverTenSecondsOfChurn`).
16. Every field the runner adds to `Task` says whether it survives `Task::clear()`; the chain, the step,
    its targets, and its start time are all reset by it, so an interrupted chain never resumes from its
    step. The suspended record survives `clear()` and is discarded only by the selection rules
    ([What survives an interruption](#what-survives-an-interruption)).
17. A creature off the nav mesh is snapped to the nearest floor, else not moved,
    and while the snap or the first mesh is pending its target holds and it asks again once, when the
    ground lands (`OffMeshColonistSnappedOntoMesh`, `AColonistInOpenWaterIsCarriedNowhere`,
    `AColonistTheSnapHoldsAsksAgainOnlyOnceReleased`,
    `AColonistTheSnapNeverFreesLeavesTheWaitAfterAFewDecisions`,
    `ADecisionWhileTheSnapHoldsHimKeepsHisTask`, `TargetHoldsWhileGroundLandsElsewhere`,
    `IdleHoldTakesLiveWanderOnceMeshLands`, `HeldGatherFoodRouteRequestedOnceMeshLands`).
18. A nearest-of route request widens round by round and reaches a source while the route epoch moves
    (`NinthWaterIsReachedWhileTheEpochKeepsMoving`, `WhenTheNearestFewAreSealedTheNextDecisionAsksTheNext`).
19. A query whose every candidate was passed over is not walked again until something changes
    (`RegrowingFoodIsNotProbedAgainUntilSomethingChanges`, `AStorageContainerThatGainsFoodEndsTheWaitOnRegrowingBushes`).
20. An idle creature gathers food before it wanders, and a wander point fits the creature's disc
    (`GatherFoodRanksAboveWanderInIdleTier`, `WanderPointsFitHisDisc`).
21. A relief or a sleep with no better place happens on the ground where the creature stands
    (`EnergyNeedUsesGroundFallback`, `NoSpotFallsBackToWhereTheColonistStands`,
    `UnreachableBedAndToiletFallBackToGround`).
22. Two needs met at one place are met one after the other, the critical one first
    (`ThirstyAndGrubbyColonistDrinksThenWashes`,
    `CriticalHygieneOnTheWayToDrinkWashesFirstAtTheSameShore`,
    `EquallyLowThirstAndHygieneAtOneShoreTieBreakToThirst`).

## Requirements for colony work

The services meet these, and each names the test that encodes it. These tests keep their assertions
whatever code they drive.

1. Claims live on the task and die with it: clearing a task, taking direct control, and destroying a
   creature each leave none (`PlayerControlAndDestructionLeaveNoClaims`,
   `ASourceIsFreedWhenItsHolderTakesControlOrDies`).
2. Claims are taken at selection and seen by creatures deciding later in the same update
   (`TwoColonistsOneTreeOneCutsTheOtherWorksElsewhere`, `EachBuilderOfAFoundationHoldsItsOwnSpot`,
   `TheLastUnitOfAnIngredientIsFetchedOnce`).
3. A claimant never reads its own claim as taken (`AClaimantKeepsItsTargetAcrossReevaluations`).
4. Food claims follow the eater: a more urgent eater takes food a routine one claimed first, equal
   urgency is first-come, work never holds food from a hungry creature, and free food is taken before
   held food (`AStarvingColonistBeatsARoutineEaterThatClaimedFirst`,
   `AStarvingColonistTakesBerriesAHaulerClaimed`, `FoodNobodyHoldsIsPreferredToFoodAWorkerHolds`,
   `OnlyAnotherEaterHoldsAHungryColonistsFood`).
5. A task whose route failed holds only claims on goods it carries
   (`AFailedRouteHoldsNothingItHasNotReached`, `AFailedRoutePastThePickupKeepsItsCargoClaimed`,
   `AFailedRouteThatSucceedsTakesItsClaimsBack`).
6. Supply is read from the world with no counters, so every unit of a multi-unit craft is provisioned
   and made (`MultiUnitCraftWithFetchedAndHarvestedInputsCompletes`), and each remaining need is worked
   out once per update (`EachRemainingNeedIsWorkedOutOncePerUpdate`).
7. In-flight claims keep creatures serving one root from over-gathering
   (`TwoColonistsServingOneGoalNeverOverDeliver`, `TwoColonistsDoNotBothCutWhatOneCutCovers`,
   `ASecondColonistDoesNotCutWhatTheFirstCarriesAndHasAccepted`, `TwoGatherersMeetANeedExactly`).
8. Inbound claims protect a storage container's room, item by item and slot by slot
   (`ThreeHaulsOfThreeItemsShareOneFreeSlot`).
9. Source claims split a pile up to its quantity and never past it
   (`TwoHaulersSplitAPileUpToItsQuantity`, `AHaulClaimsWhatHeCanLiftNow`).
10. A station takes exactly the recipe's remaining need and the carrier keeps the surplus
    (`CraftDepositMetersToRecipeNeedAndKeepsSurplus`, `CraftFetchFromPileTakesOnlyRemainingNeedLeavesRest`).
11. A pickup that lifts nothing ends the haul at the source (`PickupFromAGoneSourceEndsTheHaul`,
    `AHaulerArrivingAfterAHungryColonistAteEndsItsHaul`).
12. A carrier interrupted by a need keeps a suspended record that only the matching carry-in or a
    further cut adopts, and any other selection discards it
    (`ColonistInterruptedByANeedMidHaulResumesWithTheGoods`,
    `AnySelectionButANeedOrTheCarryInDiscardsTheRecord`, `AdoptionMatchesTheRecordsDestination`,
    `ARecordKeptByEatingStillHolds`, `CriticalHungerLeavesWorkForAStorageContainerAndReturns`).
13. A sleeping creature's record counts for no one else, another is offered what it carries, and on
    waking it delivers what is still wanted or drops a record another delivered
    (`AWokenSleeperWhoseGoodsWereFetchedByAnotherDropsHisRecord`,
    `AnotherColonistIsOfferedWhatASleeperCarries`, `AWokenColonistDeliversWhatIsStillWanted`).
14. A creature's own food and tools are never cargo (`AColonistsOwnFoodIsNeverDelivered`,
    `FoodFetchedForACraftIsDeliveredAndTheMealKept`, `ALooseToolIsHauledInAndTheHaulersOwnKept`). A
    tool lifted for a root is set down when its delivery ends, never kept as the creature's own
    (`ACancelledToolDeliveryIsSetDownAndHauledAgain`, `AToolDeliveryItsContainerNoLongerWantsIsSetDown`,
    `WorkThatNeedsFreeHandsDoesNotLoseAToolDelivery`, `AChainThatEndsHoldingAToolItLiftedForARootSetsItDown`);
    food whose delivery ends is kept, as provisions (`FoodWhoseDeliveryEndsIsKeptAsProvisions`).
15. Nothing is offered when nothing would fit: no cut for a creature that cannot carry its yield, and no
    leg for less room than it brings (`OverweightColonistOffersNoHarvest`,
    `NoCutForAStorageContainerWithRoomForLessThanItLands`, `APileIsNoLegForTheLastUnitOfRoom`,
    `AColonistWithNoRoomDeliversInsteadOfCutting`).
16. An armful bound for a storage container goes to a site that wants it without being dropped
    (`AnArmfulBoundForAStorageContainerGoesToASiteWithoutBeingDropped`).
17. An interrupted two-hand armful is dropped once, whole (`InterruptedTwoHandArmfulDropsOnceWithWholeQuantity`).
18. A two-hand delivery holds against fresh work of its own rung and yields to a higher one
    (`TwoHandPullHoldsAgainstFreshSamePriorityPullMidCarry`, `TwoHandPullYieldsToCriticalNeedMidCarry`).
19. An armful nobody wants is put down before idling, and an armful whose root is lost is put down,
    while another site's pick does not drop it (`AnArmfulNobodyWantsIsPutDown`,
    `AnArmfulNobodyWantsIsPutDownToGatherFood`, `ALostRootPutsTheArmfulDown`,
    `AnotherSitesPickDoesNotDropTheArmful`).
20. Furniture whose placement is cancelled is set down packaged, off any site
    (`FurnitureWhosePlacementIsCancelledIsSetDownPackaged`, `FurnitureSetDownOnASiteGoesToGroundOffIt`).
21. A full pack still eats, giving up goods and never a tool (`AFullPackStillEatsFromABush`,
    `AFullPackGivesUpGoodsNotItsTool`, `ClaimedCargoGoesLast`).
22. The leg is decided by what is carried, not by where the creature stands: a take that finds its
    goods already held goes on to the deposit
    (`LooseFetchPicksUpWhenSourceOverlapsStation`, `CarryingAtSourceRedirectsToDepositInsteadOfDeadlock`).
23. A chosen delivery is not turned back by a source that becomes ready
    (`AChosenCarryInIsNotTurnedBackByAReadySource`).
24. The deposit leg is reach-tested at selection, and a hauler walled off from its deposit lets the
    delivery go, puts its armful down, and takes it up once the way opens
    (`HaulWhoseDepositIsNotConnectedIsNotPicked`,
    `AWalledOffHaulerLetsTheDeliveryGoAndTakesItUpOnceTheWayOpens`, `AWalledOffHaulerPutsHisArmfulDown`).
25. A gatherer fills its trip before walking, takes the source whose trip costs least, walks his goods in first when
    coming back costs less than a detour, and delivers when no other source is free (`AColonistFillsItsTripBeforeWalking`,
    `AFellsOverflowIsFetchedBeforeAnotherTreeFalls`, `TheDearerSourceOfTheSameRootAndItemRanksLast`,
    `HeWalksHisGoodsInFirstWhenComingBackCostsLessThanADetour`, `APartlyFullTripIsDeliveredWhenNoOtherSourceIsFree`,
    `ABuildSiteClearIsNeverTheNextLegOfAGathering`).
26. A builder keeps its spot across decisions, and a need that replaces a build frees the spot
    (`ABuilderDecidingAgainKeepsItsSpot`, `ANeedReplacingABuildFreesItsSpotForAnother`,
    `AStoredSpotTheGoalNoLongerHasIsAFreshPick`).
27. The crafter that selected a station holds its slot (`AStationsSlotIsHeldByTheCrafterThatSelectedIt`).
28. A site ordered demolished offers no build, and a builder on it stops
    (`ABuilderIsNotOfferedASiteOrderedDemolished`, `BuilderMidActionStopsWhenSiteOrderedDemolished`,
    `WalkingBuilderDoesNotStartOnDemolishedSite`).
29. Pulls between storage containers go only to one of strictly higher priority, or of any while it is short of its minimum, from a storage container the colony knows, never past the
    destination's maximum and never below the source's minimum, the higher destination winning a
    conflict (`NoPullBetweenSamePriorityStorageContainers`, `NoPullFromHigherPriorityStorageContainer`,
    `PullDoesNotDrainSourceBelowItsMin`, `PullDoesNotOverfillDestinationMax`,
    `PullConflictHigherDestinationWins`, `PullRequiresColonyToKnowSourceStorageContainer`,
    `StockingFillsToTheMinimumAndHaulingNeverPassesTheMaximum`, `LooseStockGoesToTheHigherPriorityStorageContainerFirst`).
    A craft's fetch takes from one of any priority that the colony knows, down to nothing, and the storage container
    is filled up again (`CraftFromStorageTest`). Filling one up to its minimum goes before ordinary stocking of
    any level and never before a craft (`AStorageContainerShortOfItsMinimumIsFilledBeforeANearerHigherOne`,
    `AShortStorageContainerDrawsItsShortageAloneFromAHigherOne`, `TwoShortStorageContainersTakeNothingFromEachOther`,
    `HeKeepsFillingAStorageContainerThatReachesItsMinimumOnTheWay`, `AStorageContainerShortOfItsMinimumIsFilledFromOneOfItsLevel`,
    `HisOwnLoadDoesNotFillTheMinimumAndAnothersDoes`, `ACategorysMinimumIsATotalOverItsItems`,
    `ACategoryShortOfItsMinimumPullsFromAnyLevel`, `ACategoryWithNoMinimumOrAtItPullsNothingWhateverItsLevel`,
    `TwoPullsOfDifferentItemsStopAtTheGiversTotal`,
    `ARefillingLoadIsTheShortageAloneWhileAHigherStorageContainerTakesTheRest`,
    `ARefillKeepsItsSizeOnTheWayAndIsNotAddedToOnceTaken`, `AStorageContainerIsNeverItsOwnSource`,
    `WhatLiesPastAMinimumGoesToAHigherContainerThatTakesTheCategory`,
    `ARefillOutOfStorageIsAFullLoadBesideAHigherContainerThatTakesTheCategory`,
    `APullHeIsOnKeepsItsSourceWhenAnotherCoversTheWholeShortage`, `WhatARefillMayBringIsAskedOfNoMark`,
    `FillingAStorageContainerToItsMinimumNeverGoesBeforeACraft`).
30. A goal visits only the remembered entries of the definitions that give its item, answering the
    per-definition gates first (`WorkGatesComeBeforeTheSources`, `HaulGoalsOfferEachPileOnce`,
    `HarvestGoalSeesEveryDefThatYieldsItsItem`, `FindsANeedSourceInALargeMemory`).
31. The development-build claim validator (`ClaimIndex::findViolation`) runs after every AI update that
    built the index and aborts on a violation, for claims named on steps
    ([Task claims, Testing](./task-claims.md#testing)).
32. A meal is sized again at each decision that keeps it (`AMealGrowsWhenHungerTurnsCriticalOnTheWay`).
33. A gathering that ends early delivers what it has (`ARouteFailureMidGatheringDeliversWhatHeHas`,
    `ARootRemovedBetweenCutsEndsTheGathering`, `ATreeGoneOnTheWayToATopUpCutSendsTheArmfulIn`).
34. A cut gives its yield once, whole, and drops what cannot be carried
    (`WhatACutCannotCarryDropsAsAPile`, `HandsFullStillDropsWholeYieldAndRemovesTree`,
    `TwoFinishersOnOneBushShareASingleYield`, `RegrowingBushPaysNoYield`).
35. A deposit takes what fits and the rest goes back to the carrier
    (`DepositFromHandsBouncesStorageFullRemainderToBothHands`,
    `DepositIntoAFullStorageKeepsTheGoodsAndDoesNotFinish`,
    `DepositToBuildSiteRecordsOnManifestAndBouncesOverDelivery`).
36. A pile is found by the pile index and drained in order (`ArmfulDrainsPileAcrossTwoPickupsThenRemoves`,
    `TwoPilesInOneCellDrainOneAfterTheOther`, `TwoPilesInOneCellResolveToTheLowestEntity`,
    `PileIndexMissTakesNothingFromANeighbour`).
37. A craft keeps its completion rules ([Craft completion](#craft-completion))
    (`CraftWhoseRecipeListsAnItemTwiceNeedsTheTotal`, `CraftWhoseInputsLeftTheStationMakesNothing`,
    `CraftFurnitureOutputLeavesHandsEmptyAndFiresSpawnPackaged`, `CraftedToolsAreSetDownByTheStation`).
38. A placement fetches only what it lacks and keeps a held tool
    (`PlacePackagedWithoutPickupKeepsHeldTool`, `PickupPackagedOfAStorageContainerAlreadyCarriedTakesNothing`,
    `ReselectingAPlacementWhileCarryingGoesStraightToTheSpot`,
    `CarryingOnePackagedItemDoesNotMakeAnotherOneDelivering`).
39. Construction completes once and pays its refund ([Construction work](#construction-work))
    (`CompletionCallbackFiresOnceWithTwoConcurrentBuilders`, `DemolishOrderInCompletingTickPreventsCompletion`,
    `FreshDeconstructOfHalfBuiltSiteStartsOnce`, `DeconstructSalvagesRefundPercentAtCompletion`), and a teardown
    whose demolish order is withdrawn takes nothing down and lets its colonist go
    (`ATeardownStartedWhilePausedCanBeWithdrawnAndTakesNothingDown`, `ATeardownBeginsAtItsFirstWork`,
    `AColonistOnHisWayToAWithdrawnTeardownLetsItGoAndTakesOtherWork`).
40. A storage container of food is a source item by item, and stops being one when it is packaged or has no
    appearance (`AStorageContainerWithTwoFoodsHandsOutTheLowerItemId`, `AStorageContainerPackagedOnTheWaySendsHimToOtherFood`,
    `AStorageContainerWithNoAppearanceIsNoFoodSource`).
41. The task panel shows work for a goal while a colonist is offered some
    (`AStorageGoalHasWorkOnlyWhileAColonistIsOfferedSome`), and for a storage container short of a minimum, what each
    item, and each category as a whole, that nobody is offered any of waits on
    (`AShortStorageContainerNobodyIsOfferedReadsWhatItWaitsOn`, `AContainerShortOfACategoryWaitsOnTheCategoryAsOne`,
    `AContainerOfferedOneOfItsItemsStillSaysWhyTheOthersWait`, `AShortContainersWaitsAreThoseOfWhatWouldBringItsGoods`).

---

## Low-mood behaviors

A low-mood behavior is a behavior whose `<lowMood>` entry joins the roll of a mood episode
([Mood](../design/game-systems/colonists/mood.md#data)). It keeps its flat facts and weights in XML
(ramp, base, cooldown, `<requires>` and `<weight>` rows, relief, the baseline shifts). Its target is a
query and its effect is a chain, in the same behavior:

```xml
<!-- assets/config/behaviors/human/soil_bed.xml: human/soil_bed -->
<behavior id="soil_bed" label="Soiling the {target}">
  <lowMood rampStart="25" rampFull="15" base="4" cooldownHours="12" announce="soiling_a_bed" toast="warn" tendency="Soils beds" card="Soiling a bed">
    <target query="bed_to_soil"/>
    <weight when="dislikes(owner(target))" multiply="4"/>
    <weight when="not observed" multiply="2"/>
    <effect chain="soil_bed"/>
    <ends after="task"/>
    <relief amount="medium" thought="got_even"/>
    <affinity attribute="civility" from="10" to="0" add="0.5"/>
    <affinity trait="volatile"/>
  </lowMood>

  <query id="bed_to_soil" pick="weighted">
    <from kind="bed"/>
    <exclude fact="distance" above="15"/>
    <exclude fact="has_owner" below="1"/>
    <exclude fact="owned_by_self"/>
    <exclude fact="owner_present"/>
    <weigh fact="distance" by="-0.2"/>
    <weigh fact="owner_opinion" by="-5"/>
  </query>

  <chain id="soil_bed">
    <go to="target"/>
    <do action="urinate"/>
    <think thought="soiled_a_bed" to="self"/>
  </chain>
</behavior>
```

A low-mood behavior has one target, picked by its query's weighted draw before the roll; the behavior
takes part in the roll once, with its weights evaluated against that target. `<requires>` rows are
rows of the roll, each one test like a `<weight>` row: one that fails sets the behavior's weight to 0.
Leaving out both `rampStart` and `rampFull` makes a ramp full at every mood (Hold it together's "any");
giving one without the other is a load error.

Every `<lowMood>` says four things of itself, each required:

- `announce`, a thought type, checked at load: the thought the colonist is given at the pick, its subject
  the drawn target, with his mood cause of that moment kept on it by its words ("Hunger"), so the Log shows
  what he did and what set it off. Announcements merged by pruning keep the newest cause one was given with.
- `toast`, `none`, `warn`, or `crit`: the toast its act raises, by Mood's table (Toasts and alerts). It is
  raised once an episode, as the act begins (the runner tells the scene through
  `ActionSystem::setEpisodeActCallback`, and the scene reads `AIDecisionSystem::episodeToastOf`): his
  name over the label with its target named ("Bob" / "Venting to Rin"), pressing it selecting him and
  moving the camera to him. An episode that never reaches its act raises none, and a band toast's quiet
  hours hold none of these back.
- `tendency`: what the player reads the behavior as once it is a tendency of his ("Soils beds").
- `card`: what the colonist's roster card reads during the episode ("Soiling a bed"), with no placeholder, a
  load error, as a work entry's `card`: the card's meter is narrow, and the label names the target, which may have
  any name. The info panel's task line, the toast, and the Log read the whole label.

The behavior's `label` may name its target with `{target}`, and only in a behavior with a `<target>`
whose query draws things or movers, since a drawn place has no name (a goal's spots and destination are
drawn only by work's queries); any other placeholder is a load error. A colonist reads as his name, a
storage container as the label of the item it holds, any other thing as its definition's label ("Soiling
the Bed", "Eating the last Berry"). The name is read once, at the pick, so the label holds for the whole
episode whatever becomes of the target. The info panel's task line and the toast read it so; the card reads
the behavior's `card`.
No episode wakes a sleeper: while his action is an `asleep` one, his hourly look records his mood and
drifts his affinities, and rolls nothing.

`cooldownHours` is the behavior's own rest: game hours, required and above 0, from the end of one of its
episodes, however it ended, to the colonist's next roll. Each kind of episode lasts as long as its act
would in the world, so each rests him for a time of its own; no cooldown is shared by every behavior.

Every episode has an end. A `<lowMood>` takes at least one `<ends>` row, a load error without, and its
chain finishing ends it whatever its other rows say; every step of a chain ends (an action has a duration
or an open-ended effect's bound, a load error without, and a walk arrives or fails), so no episode can run
without end. Its own `<ends>` bound the whole run, each row one end, and a run stops at the first:

- `<ends after="task"/>`: the end of its chain, which ends every run whatever its other rows say.
- `<ends hours="6"/>`: the run ends that many game hours after its act begins: the first action its chain
  starts, in its own steps or a chain it runs, never under a `have`'s fetch, which only readies the act. The
  walk to the target and a fetch count none of them, so a far target does not use up a short act. At most
  one row, its hours above 0, and an `<effect>` chain with no `<do>` outside a fetch is a load error, since
  its hours could never begin.
- `<ends when="mood &gt; 40"/>`: a condition asked of the colonist alone, at his decisions once the act
  has begun and at most once a game minute, so a condition already true at the pick, or come true on the
  walk, does not end a behavior with relief for nothing done, and a `count_of` or `observed` in it costs one asking a game minute, not
  one a decision. It names no `target`, a load error. `any_need_urgent`, any need of his below its urgent
  level, is the engine's term for "an urgent need". A need the player's work table forbids him every way of meeting
  is left out (`ecs::needsForbiddenTo`, worked out at each decision and roll), and only while the table is as it was
  then; one with any chain the table doesn't list, as eating, drinking, and sleep are, always counts.

A run that ends by `hours` or `when` ran its course: it gives its relief, as a chain run to its last step
does, and his task leaves the chain at that decision. When an action that cannot be interrupted is
running, the episode is over at once (its relief given), the action runs to its end, and no further step
of the chain starts. Only an interruption gives no relief: a higher rung taking him, the chain failing,
leaving the colony, or the start limit below. A behavior in bursts gives relief for the bursts that
landed however it ends ([Bursts](#bursts)).

The `low_mood` rung sits directly below critical needs and above the player's orders, because the
player cannot draft, direct, or order a colonist during an episode. A critical need still interrupts a
low-mood behavior. For that, a low-mood behavior's do steps use interruptable actions, or short ones
that complete before the gate is asked again, since a non-interruptable action blocks every switch.
A colonist in an episode bumps another colonist's claim on its target when a lower rung holds it and its holder has not
reached it ([Task claims, Bumping](./task-claims.md#bumping)): the target query draws such a target as held, not taken,
and the episode's selection takes it as its chain's claims are taken.

A low-mood behavior may have a chain whose only step gives a thought, the log-only rule in Mood: the
episode is announced and logged, and nothing in the world changes. A chain of `<think>` steps alone is given
at the roll and the episode is over there, run its course: no option is offered, so his task, his sleep, and
the player's control of him stay as they were, and its cooldown begins. Leaving the colony is a chain ending in `<leave_colony/>`.

### Bursts

A behavior that takes its mood out on someone over and over, rather than once, says so with
`<bursts count="6"/>` in its `<lowMood>`: its `<effect>` chain is one burst, and the runner runs it
again from its first step, in the one task, while fewer than `count` bursts have landed; the episode is
over once `count` have, or at one of its `<ends>`. A burst lands when its run gives its thought to another: a `<think to="target">` given, or a
`<think to="witnesses">` given to at least one colonist, in the effect chain or a chain it runs, never
under a fetch. One run lands once, however many of its steps give a thought and however many they reach,
and each receiver hears a run once. At most one `<bursts>` row, `count` a whole number from 1 to 100,
and the `<lowMood>` has an `<ends hours>` row beside it, since only its hours end a run of bursts that
never land; each is a load error without, as is an effect chain that gives no such thought.

A burst begins at its run's first action outside a fetch, which starts at most once an update, so no
two bursts share an update; a run that starts no action (every `do` skipped by its `when`) ends the
chain, as a burst with no act has no flash, no clock, and no end, and so does a run that acted and landed on
nobody, as nobody is about to take the next; the episode ends with what landed. A run whose `<think
to="witnesses">` comes before its first action and reaches nobody (a spell of moping nobody sees begin)
is no burst: when the effect chain's first step is a `go` that asks a query, the runner gives up on the
creature it walked to and runs the chain again at once, drawing again, with no time spent on the act. After
three such draws in one update he stands where he is for a game minute, then draws afresh with those he gave
up on for not seeing him counted as any others, so a creature in range who cannot see him costs a few draws a
minute and holds him only until the episode's limit on an act's start. The `<ends hours>` count from the first burst's act and are not
started again by a later run.

```xml
<lowMood rampStart="40" rampFull="30" base="6" cooldownHours="4" announce="vented" toast="none" tendency="Vents" card="Venting">
  <target query="who_to_vent_at"/>
  <effect chain="vent_at"/>
  <bursts count="6"/>
  <ends hours="1"/>
  <relief amount="medium" thought="got_it_off_my_chest"/>
</lowMood>

<chain id="vent_at">
  <go to="target"/>
  <do action="vent"/>
  <think thought="vented_at" to="target"/>
</chain>
```

The thought a burst gives grows with the bursts its receiver has had. Each is given at the share
`heard / count` of its type's whole mood, rounded half away from zero and at least 1 either way: a -6
thought over six bursts is -1, -2, up to -6. It is given through the repeat path, so it stays one held
thought and one Log entry, raised in place, its hours started again and its line drawn again (never the
last one it read); the Log reads the bursts behind it ("Vented at by Bob x4"). A smaller share never
lowers it: a receiver who holds more from an earlier episode keeps what he holds, its hours started
again, and the Log's count stays the bursts of the episode that gave that amount, so Rin holding -6
"x6" from the morning still reads -6 "x6" after the afternoon's first burst. A burst's thought is no
stack, so a stacking type counts the bursts, not its stack.

The episode keeps the bursts landed and, for each colonist given a burst's thought, how many he has
had. Its relief is given for the bursts that landed, however it ended: the relief table's mood times
`landed / count`, rounded as a burst's share is, with the table's hours, and none at all (no thought,
and no end of the stack it ends) when that rounds to 0. Three of six landed before the listener died
gives half. A behavior without `<bursts>` keeps the finished-run rule above.

A burst may go to someone else. A burst's `go` that asks a query (`<go query="who_to_vent_to">`, no `to`)
walks the first run to the target the pick drew, and each later run to the one its query draws then, from
where he stands, so the query's rows decide who each burst goes to: a range as an `<exclude fact="distance"
above>`, a lean as `latest_target`, `went_to`, and `gave_up_on` weights beside a distance weight. A creature
candidate is measured where it stands at the draw, not where it was last seen; the sighting window only
decides who is known. The weighted pick gives each candidate its score less the lowest, plus one, over
the total, so two candidates whose scores differ by `d` are drawn `(1 + d) : 1`. The shipped four, with
the odds for two colonists neither of whom is the cause of his mood (a whole cause moves Vent's by its
`mood_source` +3, Snipe's and Argue's by -6, as [Mood](../design/game-systems/colonists/mood.md) ruling 34
tables):

| Behavior | Range | Distance | `latest_target` | `went_to` | `gave_up_on` | Effect |
|---|---|---|---|---|---|---|
| Vent | 30 m | -1 a metre | +9 | | -20 | stays with whom he is on 10 in 11 beside another as near, turns to one 13 m nearer 5 in 6 |
| Snipe | 20 m | -1 a metre | +9 | | -20 | as Vent |
| Argue | 30 m | -1 a metre | +9 | | -20 | as Vent |
| Spread gloom | 30 m | -0.5 a metre | | -12 | -20 | each spell a colonist has had counts as 24 m farther: one with none 12 m off over one with a spell 2 m off 8 in 9 |

The walk to a burst's creature is looked at once a game minute (`checkBurstWalk`). One standing out of the
query's range then (its live position beyond the query's `<exclude fact="distance" above>`, however many
others are in range) is drawn again; one in range whose distance has not closed by 1 m over that minute is given up
on (`gave_up_on` for the rest of the walk and the draws until a burst lands) and drawn again, so a talker does
not trail a walker round the map. A draw that keeps him on the same creature walks on; one that draws
nobody ends the chain. A creature who dies or is unloaded before his burst lands sends the run back to its
first step, so the next draw is among who is left; one who dies after it leaves the run's pause to finish.

A query that draws nobody ends the chain with what landed, so with nobody in range before a later burst or
on the walk to it the episode is over, with its relief by bursts landed; at the pick, a `<target>` query
that draws nobody leaves the behavior out of the roll. While the episode runs, the decision offers its
chain at the target the latest burst's walk was drawn to and asks no query of its own, which would draw
another at each decision. A burst's walk drawn to another creature names him in the episode's label from
then on (`AIDecisionSystem::renameEpisodeTarget`), so the task line names whoever he is on; the toast
names whoever the first burst's act is on. Each receiver's thought is sized by the bursts he received,
the relief by all that landed. A relief whose label or lines name `{subject}` names the colonist who
received the most bursts, the one who received the latest of them on a tie; one that names nobody is
about nobody.

The info panel's task line reads the label alone before the first burst lands, then the bursts landed of
the count beside it ("Venting to Rin, 2 of 6"); the card keeps its `card` text. The marker over his
head flashes, drawn larger, for 0.4 real seconds from the first frame that draws each burst begun (its
run's first action), the same at every game speed and over while paused, so a burst reads as it starts. `what=colonists` reads them as the episode's `bursts` and `receivers`.

### The target need not be the source

Who a colonist takes a mood out on and who put them in it are separate. One person angers them and
another gets the sharp word. The target query weighs toward the source of the mood without requiring
it:

```xml
<query id="who_to_snipe_at" pick="weighted">
  <from kind="colonist"/>
  <exclude fact="distance" above="20"/>
  <exclude fact="sleeping"/>
  <weigh fact="distance" by="-1"/>
  <weigh fact="latest_target" by="9"/>
  <weigh fact="gave_up_on" by="-20"/>
  <weigh fact="mood_source" by="-6"/>
</query>
```

The colonist who is the source of the mood is likelier when they are near, and not the certain one: the
pick is a weighted draw. When they are out of reach the weights pick whoever else is nearby. A lean
toward someone he dislikes waits on the `opinion` fact being answered.

The fact is the source of a feeling, not blame for it, so it reads both ways. A colonist lifted by
seeing someone they love is inclined to be kind to someone, and generally to that person: a kind act's
target query weighs `mood_source` upward where a snipe's weighs it down.

### Entries plain conditions could not express

| Table entry | Expressed as |
|---|---|
| x0.8 per consecutive hold | a weight row that applies once per count of a number term: `<weight per="in_a_row(human/hold_it_together)" multiply="0.8"/>` |
| a food type with 1 or 2 left | the low-mood behavior's target query: `<from capability="edible"/>` with `<exclude fact="colony_stock" above="2"/>` |
| no liked colonists, liked colonist near | a query `<from kind="colonist"/>` excluding `opinion` below the like line (and `distance` above the radius for "near"), read by the condition term `count_of(query)`: `<weight when="count_of(human/liked_colonist_near) > 0" multiply="1.5"/>` |
| built it themselves | the fact `built_by_self`, read as `built_by_self(target)` in the weight row |
| flammable structure near | `count_of` over a query `<from kind="structure"/>` excluding `flammable` below 1 and `distance` above 5 |
| confined indoors | the self term `hours_indoors`, game hours since the colonist was last outside: `<weight when="hours_indoors > 6" multiply="2"/>` |
| just failed a task | recent events about self, the declared `recent_event(self, event, within)`, with the event `task_failed` |
| has a sleep spot | `count_of(human/sleep_spot) > 0`, a query over `<from kind="bed"/>` and `<from place="here"/>` |
| no bed | `count_of(human/own_bed) < 1`, a query over `<from kind="bed"/>` excluding `owned_by_self` below 1 |

`per` on a weight row names one term that answers a Number, with its arguments, and raises the multiplier
to its value; anything else in `per` is a load error. `count_of(query)` counts the candidates that survive
a query's exclusions, scoring none of them. A condition names a behavior or a query by its full id
(`in_a_row(human/hold_it_together)`), as `current_task` names a chain.

The terms a low-mood row reads of the query engine:

- `count_of(query)`, for the colonist where he stands. One count walks the remembered things its
  `<from>` rows read (at most `Memory::kMaxWorldEntities`), with its movers and storage containers, and
  draws nothing; the same query asked again within one roll, or one asking of the end rows, is counted
  once. A query whose exclusion reads a fact nothing answers gives no count: Unknown.
- A fact as a term, `distance(target)`: the fact of the candidate the behavior's `<target>` drew, as its
  query weighed it at the draw, one evaluation's setup and the fact, with what the fact reads (the
  colony's storage containers for `colony_stock`) listed for it whatever the target query reads. Each fact
  describes some kinds of candidate (things, storage containers, movers, places): `quality` and
  `colony_stock` items, `mood_source`, `human_mood`, `sleeping`, `went_to`, `latest_target`, and `gave_up_on` movers, `on_shore` and the other place facts places,
  `distance` any. Read on a target of a kind it does not describe, it is Unknown, and one describing no
  kind the target query's `<from>` rows draw is a load error (a `<Kind>` mapped to a capability draws
  things, one mapped to a mover, or the colonist kind, movers). A fact reading a work option's goal
  (`below_destination`, `destination_distance`) on a target is a load error, since an episode serves
  none. A fact nothing answers stays unanswered.
- `observed`: another colony member saw him at vision's last pass, one lookup a member.

They are answered only by a row that names them, so a behavior with none costs nothing more. The
conditions code reaches the engine through `conditions::QueryAccess`, which the decision implements with
its evaluator and hands a `<lowMood>`'s weight, `per`, requirement, and end rows in their
context; the queries depend on the conditions (a row's `when`), so the conditions never include them.
Every condition is checked at load for these terms: in any row of a `<lowMood>`, a fact applied to
anything but `target` is a load error, since a fact is of the candidate the behavior drew (in a behavior
with no `<target>` it can only be an error); in a row asked with no engine (an idle row, a query's
`when`, a `<satisfiedBy>`, a thought's line), `count_of` or any fact is a load error.

The roll and its weights, the episode, relief, and affinity:

- Each colony member with a mood and a low-mood behavior is looked at once a game hour on his own clock,
  his first look a drawn fraction of an hour after the roll first sees him, so a colony never rolls in one
  frame. A look records his mood (`time_below` reads that record), drifts every affinity but the last
  picked behavior's toward his baseline, and, with no episode held and the cooldown of the behavior whose
  episode last ended over, rolls at the curve's chance. The numbers are the creature's `<Episodes>` in its
  `mood.xml`: the roll's line, span, exponent, and most chance; the longest a pick waits to start; the
  shift rows personality slides the curve by (an attribute's level against a point, a trait's points),
  held within a most; the relief sizes and the thought type any relief ends; the affinity's start, rise,
  cap, drift, trait shift, baseline cap, and where a tendency begins; and what the player is told when he would take over a
  colonist in an episode, or an episode takes one from him.
- A colonist under the player's direct control rolls as any other. When his roll picks a behavior, the
  episode takes him from the player: direct control is released as the player's own release does (his
  walk order, its route, and his movement dropped), the scene is told through the decision's
  control-taken callback and lets go of him with the refusal's toast under his name, and the episode
  proceeds.
- The roll, its target draws, and its pick draw from the colonist's own numbers for the roll
  (`DrawPurpose::EpisodeRoll`), never from the decision's.
- A behavior's weight is `base x ramp(mood) x affinity`, times each `<weight when>` multiplier whose
  condition is true, times each `per` multiplier raised to its term's value; 0 when a `<requires>` is false
  or Unknown. One with a `<target>` draws it first, and takes no part when none is drawn. One behavior is
  drawn in proportion to its weight.
- The pick is held on the colonist and offered at each of his decisions on the `low_mood` rung, its chain
  the `<effect>` and its target the drawn one. Orders and direct control are refused while it is held. A
  critical need takes him from it, before it starts or after; an episode left is over, never resumed. Its
  act must begin within `<Start withinGameHours>` (above 0) of the pick, since orders and direct control
  are refused while it is held: whatever holds the act off, a non-interruptable action (a sleep may last
  hours) or a walk that neither arrives nor fails, past it the episode is over, with no relief. A walk that
  finds no way ends it at the decision its failure asks for, with no relief.
- An episode whose chain runs to its last step, or that reaches one of its own `<ends>`, gives its relief: a timed thought of the `<relief thought>`
  type, sized by the relief table, and it ends every held thought of the type `<Episodes>` names. One in
  bursts gives the table's mood times the bursts landed over its count, however it ends ([Bursts](#bursts)). A
  `<relief wanted>` thought goes, about him, to each colonist whose claim for a need on the target his chain took
  (Eat the last of something's "{subject} ate the last of it"), once he has eaten any of what his chain took, relief or
  not: an episode cut short after a bite tells them, one that ate nothing tells no one. `wanted` is a load error
  with amount `none`. The
  behavior's `cooldownHours` start when its episode ends, however it ends.
- A colonist's affinity for a behavior is his baseline with what his episodes taught him. The baseline is
  the tuning's start with the behavior's `<affinity>` shifts his attributes and traits give, and lasts as
  long as the attribute or trait does:
  - `<affinity attribute="civility" from="10" to="0" add="0.5"/>`: none at `from` and on its far side,
    `add` (above 0) at `to` and beyond, linearly between, so Civility 4 shifts by 0.3. `from` and `to`
    differ.
  - `<affinity trait="volatile"/>`: the tuning's `traitShift` (0.5) while he has the trait; `from`, `to`,
    and `add` are refused on it. The behavior names the traits that shift it, which is how Mood's "the
    behaviors it names" is read, so a behavior's rows are all in its own file.
  - The shifts add, and the baseline is held at the tuning's `baselineMost` (1.5). Exactly one of
    `attribute` and `trait`; each names an attribute or a trait, checked at load. A shift reads a level or
    a trait, never a condition, so nothing but the attributes and traits moves a baseline.
  The baseline is worked out whenever the affinity is read (the roll's weight and the `affinity(behavior)`
  term, which reads the baseline before the roll first sees him), never kept, so an attribute or trait
  gained, lost, or changed after creation moves it at the next look with nothing to migrate. `MoodTendencies` keeps the learned part alone,
  one record per behavior he has picked: it rises by the tuning's rise at a pick, to the cap on the whole
  affinity, and every behavior but the last picked drifts back toward 0 by the tuning's drift a game hour,
  so the affinity returns to the baseline, not to the start. The whole is held between 0 and the cap.
  A behavior library wired again ends a held episode as interrupted, resting him for its behavior's
  cooldown taken at the pick, and keeps his roll's clock, his mood's record, and his cooldown; the learned
  parts name the replaced library's behaviors by index, so they go. `in_a_row(behavior)` is how many
  episodes in a row picked it; a roll that misses does not break the run.
- A whole affinity at the tuning's `tendencyAt` (2.0) or above is a tendency: above `baselineMost`, so it is
  always learned, and below the cap, so an affinity can rise past it. The dossier's Bio tab lists each under a Tendencies divider by its
  behavior's `tendency` name, strongest first (equal ones in the behavior list's order), with his picks of it in the last 15 days beside it ("4
  times in the last 15 days", "once in the last 15 days", nothing with none); a colonist with none reads "None".
  The record keeps when each pick of a behavior came within `kTendencyCountDays` (15 24-hour days), the roll's
  and the dev verb's alike, and a pick drops out of the count 15 days after it.
  `what=colonists` shows each affinity's `tendency` (the name, or null) and `recentPicks`.

---

## Changes to behavior

What some human behaviors become, and the human behaviors with no hand-written predecessor. Each
section is the end state of that behavior; the entries under [The human behaviors](#the-human-behaviors)
are what it is before it.

### Relief decided on arrival

Which relief a colonist takes (bladder, bowels, or both) is settled where its walk ends, as the
hand-written code settles it: a need that crosses seek on the way is relieved with the one it set out
for ([Re-checked on arrival](#re-checked-on-arrival)). The one difference: the hand-written code always
relieves the need it set out for, and the chains relieve a need only while it is below seek when the
colonist arrives.

### Enjoying nature

Recreation is acted on. A bored colonist walks to a pleasant spot near it and
restores a little Recreation over a long time, keeping what it gained when something pulls it away:

```xml
<!-- human/enjoying_nature.xml: human/enjoying_nature -->
<behavior id="enjoying_nature" label="Enjoying nature">
  <need id="recreation" label="Recreation" seek="30" urgent="20" critical="10">
    <drains perGameMinute="0.01"><rate when="asleep" multiply="0"/></drains>
    <satisfiedBy chain="enjoy_nature"/>
  </need>
  <chain id="enjoy_nature">
    <go query="pleasant_spot"/>
    <do action="enjoy_nature"/>
  </chain>
  <query id="pleasant_spot" pick="weighted">
    <from place="around" radius="30" count="8"/>
    <weigh fact="distance" by="-0.1"/>
  </query>
  <action id="enjoy_nature" label="Enjoy nature" seconds="7200" hands="any" interruptable="true" pays="along">
    <restore need="recreation" amount="10"/>
  </action>
</behavior>
```

`pleasant_spot` has no outdoors term, so a colonist inside a walled room may pick a spot inside it; an
outdoors term needs a fact that tells a place inside a room from one outside.

Recreation drains at a constant rate and only `enjoy_nature` restores it. The action lasts two game hours
(7200 game seconds, two real minutes at 1x) and pays as it goes, 5 Recreation a game hour, so a whole run is worth
10; it is the poor baseline later recreation improves on. Below seek its option is on the `ordinary_need`
rung, above opportunistic work, and below the need's critical level on the `critical_need` rung. While it
runs, its option keeps the spot the colonist walks to or stands on, so a rival on the same rung takes him
only when it outscores the kept spot.

Recreation passing its seek level partway does not end it against lower rungs: the chain is then a running
chain no option names, which keeps its task against them, and anything on its own rung or a higher one takes
him from then on ([How the decision offers a chain](#how-the-decision-offers-a-chain)).

Anything on its own rung or a higher one that wins the decision takes the colonist away, and the action is
interruptable, so what it has paid stays and nothing more is paid. A need is met by one owner; a need two
owners meet is a load error.

### An urgent-need rung

Below `urgent`, a need's option is on the `urgent_need` rung, which ranks above work, and a creature
decides at once when a need crosses into urgent. Every need with a `<satisfiedBy>` acts at all three
levels, the ones that cannot kill included, so a colonist leaves a long job to wash or to rest before a
low-mood behavior over it starts ([Needs](../design/game-systems/colonists/needs.md#what-a-need-costs-mood)).
Tuning a need's `urgent` level against the mood its cost takes off is how meeting the need is kept
ahead of the behavior.

Two things an urgent need waits for. A sleeper is not woken by one: an urgent need waits for him to wake,
and a critical one wakes him, so a colonist sleeps a whole night through a waiting work order and a need
turning urgent in the night. (A need above its own seek level, wanted only for its number in the work table, is not
offered to a sleeper at all.) And a colonist carrying a two-hand armful its work still wants delivers it
first ([Interruptable crafts](./interruptable-crafts.md#what-interrupts-what), decision 12). Work put down
keeps what was done: a build's on its blueprint, a craft's on the station's job (`CraftingJob::workDone`),
which the craft action adds to as it runs, so he or another colonist carries on from it, across any number of
interruptions, nights, and days. Built in WOR-1385.

### Sleep paying as it goes

The action `human/sleep` pays along, evenly (`curve` left at 1), so its energy rises through the
night and a woken sleeper keeps the share he slept
([Interruptable crafts](./interruptable-crafts.md#sleep-pays-out-as-it-goes)), and the factors of that
section multiply into `sleep_quality`.

### Interruptable crafts

The craft's progress is saved on the job, and `craft` is an open-ended `<work>` action on the
station's current job, interruptable and paying along, with the crafter's hold bringing it back on the
`own_unfinished_work` rung ([Interruptable crafts](./interruptable-crafts.md#the-crafters-hold)); the
`<craft>` effect's completion rules run when the job's work reaches its bound. `build` and
`deconstruct` are interruptable. A held part-done unit puts its craft on `own_unfinished_work` by an
engine rule like the other promotions.

### Eating to full, at a place to eat

The action `human/eat` is open-ended, consuming held food until hunger reaches 95
(`<consume capability="edible" count="1" seconds="120" upTo="95" need="hunger"/>`), and the meal chain
walks to a place to eat first:

```xml
<chain id="eat_a_meal">
  <have capability="edible" fetch="fetch_food"/>
  <go query="place_to_eat"/>
  <do action="eat" claims="use"/>
</chain>
<query id="place_to_eat">
  <from kind="dining_table"/>
  <from kind="chair"/>
  <from place="here"/>
  <weigh fact="distance" by="-0.2"/>
  <weigh fact="comfort" by="5"/>
</query>
```

Hunger's `<satisfiedBy>` rows are the one `eat_a_meal`. The kinds `dining_table` and `chair` are
`<Kind>` declarations in `conditions/kinds.xml`: a chair is a thing with the sittable capability, which the Wooden Chair has, and nothing is a dining table yet. With neither known the query's only candidate is where the colonist stands, and it eats there; with a chair known he walks to it and eats seated (its `<usePose>`).
`comfort` is a chair's sittable comfort over 100. The eat holds a use claim on the chair, as a sleep does on its
bed, so two colonists never share one; a place has nothing to claim.

Carried food is eaten first: the `have` is met by any edible unit in the pack, so a colonist carrying food walks to
no food at all, and he eats what he carries until hunger reaches 95 or it runs out. With none, `fetch_food` takes a
meal sized to 95 (`amount="meal"`), so one fetch is enough from any hunger. Carried food that runs out short of 95
ends the eat there; the need's next decision fetches more if hunger is still below seek.

A meal of several units is one action, so it is one `started` and one `finished` event, and the finished event
is about the best unit eaten (by the quality of the consumed capability, the first such unit on a tie). A thought
source with `qualityAtLeast`, Ate a good meal among them, so fires once for the meal, when any unit of it was at or
above the bar.

`count` on a `<consume>` beside a `from="nutrition"` restore stays 1, and the resolver goes on refusing more: a
nutrition restore credits one unit's nutrition, and a bigger meal is more rounds of the open-ended eating, not a
bigger count. Built in WOR-1085.

### Food preference

The query `human/food_to_eat` weighs what the colonist likes as well as distance:

```xml
<query id="food_to_eat">
  <from yields="edible"/>
  <from pile="edible"/>
  <from container="edible"/>
  <prefer fact="held"/>
  <weigh fact="against_diet" by="-20"/>
  <weigh fact="distance" by="-0.1"/>
  <weigh fact="liking" by="8"/>
  <weigh fact="eaten_recently" by="-3"/>
  <weigh fact="quality" by="4"/>
  <weigh fact="freshness" by="3"/>
  <weigh fact="maker_opinion" by="6"/>
  <weigh fact="fits_meal_time" by="2"/>
  <scale trait="gourmand" fact="quality" by="2"/>
</query>
```

A colonist knows berries 5 m away and a stew their best friend made, their favourite dish, 100 m away.

| Term | Berries, 5 m | Stew, 100 m | Stew, 300 m |
|---|---|---|---|
| distance x -0.1 | -0.5 | -10 | -30 |
| liking x 8 | 0 (no feeling) | 8 (favourite) | 8 |
| quality x 4 | 2 (Normal) | 3 (Good) | 3 |
| freshness x 3 | 3 | 3 | 3 |
| maker_opinion x 6 | 0 (nobody made them) | 6 (best friend) | 6 |
| Score | 4.5 | 10 | -10 |

At 100 m the stew wins; at 300 m the berries do. Its other terms come to 20 against the berries' 5, so
the stew wins out to 155 m, where `20 - 0.1 x 155 = 4.5`. A gourmand weighs quality by 8: the stew's
other terms come to 23 against the berries' 7 less 0.5, and the walk stretches to 165 m.

Diet weighs against food and never excludes it. Meat costs a vegetarian 20 points, so they walk a long
way for food without it, but a starving vegetarian who knows only meat eats the meat, unhappily.

Built in WOR-1086, with `quality` the one food fact answered: `liking`, `against_diet`, `eaten_recently`,
`freshness`, `maker_opinion`, and `fits_meal_time` read 0 for every candidate until a system answers each,
and the load logs each of their rows. On quality alone a quality point is worth 0.4 m, so Good stew (75) is
worth 10 m more walk than Normal berries (50): stew 12 m off beats berries 5 m off (1.8 against 1.5), and
stew 20 m off loses to them (1 against 1.5). A gourmand's stew is worth 20 m more. A fact nothing answers
adds nothing to the best a remembered thing could score, so its row widens no search. The nearest-of route
request races only sources as good as the pick apart from distance (see [Evaluation](#evaluation)), else the
berries' shorter walk would win the race the stew won in the query.

### Relief spots sampled

`human/place_to_relieve` ([The human behaviors](#the-human-behaviors)) draws its spots on the ground with
`<from place="around" radius="20" count="16"/>`: 16 points within 20 m, each an angle and a distance from
the colonist's own draws, a point skipped where the colonist's disc does not fit. `waste_nearby` and
`food_nearby` read how near the nearest known bio pile and the nearest known food are, 0 to 1, so a spot
by one pile scores the same as a spot by five. The three relief chains ask the query once a decision
between them (the row draws once a decision), so they tie and `relieve_both` wins when both needs seek.
The weights are unchanged: a metre of walking is -1, a spot right on a pile +10 (fading to 0 at 8 m), and
a spot right on food -20 (fading to 0 at 15 m). Since the distance a point is drawn at is even across the
20 m, most points lie near the colonist, so with nothing known nearby he walks a metre or so and relieves
himself there; with a pile a few metres off, the spot he picks is usually nearer the pile than he was.
The latrine, the stand-where-you-are fallback, the shore exclusion, and the latrine-before-ground prefer
row stay as they were. The hand-written toilet finder's grid (every 3 m out to 25 m) and its proximity
sums are gone, and with them `place="grid"`.

---

## Related documents

- [Mood](../design/game-systems/colonists/mood.md): the low-mood behaviors, their data, and the conditions
- [Thoughts](../design/game-systems/colonists/thoughts.md): what a think step gives, and the action and need triggers
- [Needs](../design/game-systems/colonists/needs.md): what each need is to the player, and the mood cost rule
- [AI behavior](../design/game-systems/colonists/ai-behavior.md): when a colonist decides, and what it can get to
- [Memory](../design/game-systems/colonists/memory.md): where candidates come from
- [Task chains](../design/game-systems/colonists/task-chains.md): the hands rules
- [Work priorities](../design/game-systems/colonists/work-priorities.md): the table's rows and the player's work settings
- [Player control](../design/features/player-control.md): orders and direct control
- [Colonist task arbitration](./colonist-task-arbitration.md): the (rung, score) key and the switch gate
- [Task claims](./task-claims.md): claims, amounts, interruption, and the suspended record, the authority for every service under Work
- [Interruptable crafts](./interruptable-crafts.md): the urgent level, work saved on the thing worked, the sleep curve
- [Config loading](./config-loading.md)
- [Behavior data migration](../development-log/plans/2026-12-14-behavior-data-migration.md): the order the hand-written code moves in

---

## Addendum: decisions

A supplement, not part of the spec. Kevin, 2026-11-17:

- 2026-11-17: XML always, with optional Lua: "its not XML OR LUA, its xml always, with optional lua".
- 2026-11-17: No logic in XML: "I don't want logic in the XML. linear non branching chains fine, but no
  logic." One `when=` test on a row is allowed; a step performs once, repetition is a bound on an
  action, work rungs are one base rung with engine promotions, an action's effects never depend on a
  condition, and no `when` sits on a whole entry.
- 2026-11-17: A query is weighted facts, a weighting system and not a logic tree, and "a very generic
  item query", not specific to food.
- 2026-11-17: No Lua in the first build; the `script` attribute is reserved.
- 2026-11-17: How to migrate: "we've done a lot of bug fixing in task chains. understand the complexity
  there. we just finally got that stable". The rule for moving that code is one path at a time with its
  tests as the contract, so every shipped entry reproduces the hand-written behavior and values, and
  each intended change lands afterwards as its own change with his sign-off.
- 2026-11-17: The hand-written behavior code is retired: "no more C++ that system is going to be
  retired. we need to plan out the migration to the system we just designed." So the AI and action
  parts of interruptable crafts are built on this engine, not on the old code.
- 2026-11-17: The player cannot step in during an episode, so direct control and orders are unavailable
  to a colonist in one.
- 2026-11-17: One target per low-mood behavior, by a weighted pick: "it should be weighted, not a
  guarantee".
- 2026-11-17: The target of a low-mood behavior and the source of the mood need not be the same
  colonist: "one person pisses you off, but you take it out on another." The target is weighted toward
  the source.
- 2026-11-17: The source of a feeling is not blame, and works for good moods too: "you saw someone you
  love, so you're going to be nice to someone, and it generally should be that person."
- 2026-11-17: Needs are data: "the needs become data. different entities will have different needs.
  cows need to be milked for instance." Needs can interrupt work in extreme cases.
- 2026-11-17: A very basic "enjoy nature" restores Recreation: "a very basic 'enjoy nature' for the
  really baseline. takes a long amount of time for little gain".
- 2026-11-17: Creatures are understood through humans: "colonists and other humans need to be
  understood here. colonists are kinda their own thing, but still should be structured in a modable way
  if possible." and "all the needs in the spec Wash, Drink, Sleep, etc. are all human behaviors (and
  therefore colonist behaviors) and other creatures will have needs by the same name, but operate very
  differently."
- 2026-11-17: Shared behaviors, composed by creatures: "well, there can be shared needs. we don't want a
  bunch of copy/paste for animals who eat grass. we'll need a structure that has a general behavior
  library and some sort of mixin or inheritance I'm afraid. isn't this what an entity behavior system is
  exactly for?"
- 2026-11-17: How the norm does it. RimWorld gives each race a ThinkTreeDef built from reusable subtrees
  and shares def values through XML `ParentName` and `Abstract` inheritance; Unreal shares behavior tree
  subtrees across pawns; Godot composes a character from child nodes. This design takes the composition
  of reusable parts that all three share, without RimWorld's parent chain.
- 2026-11-17: Ids are folder paths: a behavior's id is its path under the library, `human/eating`,
  `herbivore/eating`. He suggested a namespace ("perhaps they can have a namespace? human:: eating
  herbivore::eating"), then settled it as the path: "human/eating and human::eating are semantically
  identical". This follows Minecraft's resource locations and Godot's `res://` paths.

- 2026-11-17: `have` is his: he described eating as a chain of "1) get food if you dont have it 2) find
  a place that you want to eat and go there ... 3) do the eating". `have` is the one step with a
  precondition, a skip and not a branch.

The following he settled with "Yes to all" when they were put to him:

- 2026-11-17: A creature lists its behaviors flat; there are no parent creatures and no inheritance.
- 2026-11-17: A colonist is a human with colony membership, a role a human gains and loses.
- 2026-11-17: Non-colony humans have mood, thoughts, and traits; only what the player sees depends on
  membership.
- 2026-11-17: The colonist's asset folder is renamed to `assets/world/creatures/Human/`, its
  definitions to `Human`, `Human_up`, and the rest, and its mood, traits, attributes, and memory config
  move into it (`mood.xml`, `memory.xml`, `traits.xml`, `attributes.xml`); `needs/needs.xml` is
  replaced by the need entries, and `assets/config/thoughts/` and `assets/config/conditions/` stay
  shared.
- 2026-11-17: Diet weighs against food and does not exclude it: a starving vegetarian eats meat,
  unhappily.
- 2026-11-17: Food already carried is eaten first: `eat_from_pack` while food is carried, `fetch_food`
  only while none is.
- 2026-11-17: A mod only adds its own behaviors; it cannot replace a shipped one, so a duplicate full
  id within an entry type is a load error everywhere.
- 2026-11-17: The "move here" order is dropped; moving a colonist is direct control.
- 2026-11-17: The rung for assigned colony work is `committed_work`; "order" means only a player's
  order. The mood rung is `low_mood`.
- 2026-11-17: Ids are unique per entry type, the referring attribute naming the type, so a chain and an
  action may share an id.
- 2026-11-17: Temperature's mood cost is 60, up from 40.
- 2026-11-20: A mood episode bumps another colonist's claim on its target held on a lower rung (the `low_mood` rung is a bumping rung).
- 2026-11-20: A player's order bumps another colonist's claim on its target held on a lower rung (the `player_order` rung is a bumping rung).
- 2026-12-11: Only a mood episode takes a target from another colonist, and the 2026-11-20 player's-order line is
  withdrawn: "AI decisions should not "bump". not even starving. nor should player orders. its an extremely rare case.",
  mood episodes the one exception. An order whose target an episode takes is "cancelled, not delayed", and the
  colonist who loses it is told nothing: "no, "bumped" is not a game concept to the player".

Corrections from the first build of the loaders (WOR-1067, Entry loaders for actions, queries, chains, and
behaviors):

- 2026-11-21: The relieving examples spawn `Misc_BioPile`, the bio pile's definition name.
- 2026-11-21: A need is not among the entry types whose ids are unique; it is keyed by its behavior and its
  id and settled per creature, as the human's and the deer's `hunger` require.
- 2026-11-21: A creature naming its own behavior file in a `<behavior id>` row places it in the order and
  is not the included-twice error, as the cow example requires.

Rules from the first build of the loaders:

- 2026-11-21: Every declared id, and every file and folder name an id is made from, is letters, digits, and
  underscores, case as written.
- 2026-11-21: A subfolder under `actions/`, `work/`, `orders/`, or `facts/` is a load error, since their
  entries take top-level ids.

Rules from the first build of queries (WOR-1070, Facts and queries):

- 2026-11-21: A query used only to count (`count_of`) is exempt from the rule that a query bounds distance: a
  count ranks nothing and walks nothing nearest first. The loader tells a counted query by its references: a
  query no `go` step, work entry `<source>`, or low-mood `<target>` names can only be counted, and is not held
  to the rule; any query one of them names is. A weighted query still excludes distance above a bound.
- 2026-11-21: `on_shore` counts a place exactly the tuned distance from water (1.5 m) as on the shore, as the
  toilet finder does: a relief spot is kept only when its distance to water is strictly greater.
- 2026-11-21: The total order in full: a fallback candidate after every other, then the prefer class, the
  score, the distance, and the key (the memory key for a thing, the storage container's key then the item for a storage container, the
  scan index for a grid point, the draw index for an `around` point, the index for a spot).
- 2026-11-21: A wait ends when anything it read changes: the memory, the earliest regrowing source, the
  storage containers, the verdicts, the request (the goal with its destination's position, the claim kinds and tiers and
  the creature's own excluded claims, the traits, the kept target, and not the units wanted, which no
  pass-over reads), the claims only when one took a candidate, the connectivity only when a candidate was
  passed over as not joined, and the creature's position when the query has place rows or an `exclude` row
  on distance, else its connectivity component. A mover row, a passed-over live-counted pile, an exclusion
  on `held` that removed a candidate, or a work gate that turned a definition away records no wait.
- 2026-11-21: The kept target is asked first among the rows that are not fallback rows, as a remembered thing
  when such a row takes it, else as a storage container the colony knows under that key, and is taken alone when it
  survives in the upper prefer class, or when it survives in the lower class and nothing of the upper class
  does, so a creature heading for held food keeps it over other held food.
- 2026-11-21: A fact nothing answers gives a `weigh` or `scale` row the same 0 for every candidate; an
  `exclude` or `prefer` row on it makes the query, and a count of it, answer that the fact is not answered,
  naming the row.
- 2026-11-21: `quality` reads 0 for a definition with no edible capability, and `sleep_quality` 0 at a thing
  that is not sleepable.
- 2026-11-21: `place="around"` draws an angle and then a distance for each point from the sim's seeded
  generator, skips a point whose disc does not fit, and draws nothing without a generator.
- 2026-11-21: A prefer row's lower class is walked only until the upper class has a survivor.
- 2026-11-21: `on_shore`, `waste_nearby`, and `food_nearby` are place facts and read 0 on a thing, so a known
  latrine is taken by distance alone, as the hand-written decision takes the nearest it can reach.
- 2026-11-21: A query only counted may not have a `place="around"` row, a load error, since counting would
  draw from the generator.
- 2026-11-21: "Relief spots sampled" is a later change to the grid query The human behaviors defines.

Forms added by the first build of the action entries (WOR-1069, Action entries as the one source of action values):

- 2026-11-21: `workFrom="job"`, the station's current job's work amount at the fixed rate of 100 work ticks a
  second, with no `skill`, so the `craft` entry reproduces the shipped fixed-duration craft. The crafter's
  skill setting that rate, and the open-ended craft of [Interruptable crafts](#interruptable-crafts), belong
  to the later interruptable-crafts change.
- 2026-11-21: Skill names (`skill`, `<work rate>`) are the sim's skill names as written, case included
  (`Harvesting`, `Construction`).

Rules from the first build of the primitive effects (WOR-1071, Primitive effects):

- 2026-11-21: Every action entry is resolved at load, and what the engine cannot do is a load error.
- 2026-11-21: The rows that can take nothing (`<consume>`, `<take>`, `<put>`, `<craft>`, `<install>`) are
  written before every `<restore>` and `<spawn>`; an action that takes nothing pays nothing and does not
  finish.
- 2026-11-21: A fixed-duration action paying along pays its restores by the curve and applies its other
  rows at completion, and has no row that can take nothing.
- 2026-11-21: An open-ended action pays as it goes: `pays` left out or `along`, no `curve`, one bound, and
  its rows beside the bound apply once at the end.
- 2026-11-21: An open-ended action already at its bound when it starts does nothing and finishes nothing.
- 2026-11-21: `<restore seconds upTo>` stops exactly at `upTo`.
- 2026-11-21: An open-ended `<consume>` runs one round of every row each `seconds`, the first after
  `seconds`, and ends when its need reaches `upTo` or a round takes nothing; the last unit may pass `upTo`,
  and the need stops at 100.
- 2026-11-21: A `<consume>` chooses its unit among the units in the pack with its capability each time it applies,
  and a `from="nutrition"` restore credits that unit's nutrition. The capability is `edible`.
- 2026-11-21: A `<consume>` in an action with a `from="nutrition"` restore takes `count="1"`; any other count
  is refused.
- 2026-11-21: `scaleBy` names `sleep_quality`.
- 2026-11-21: `<spawn>` puts its thing where the creature stood when the action started; on the ground it takes a definition that
  is none of carryable, harvestable, craftable, and storage. `into="hands"` with full hands follows the
  craft output's order: hands, belt, pack, then stored or dropped.
- 2026-11-21: `clears` belongs to the site clear's own entry; the shared `harvest` refuses it.
- 2026-11-21: `<damage>` is refused, since nothing in the sim has a condition for it to lower.

Rules from the first build of the chain runner:

- 2026-11-21: A target is the same spot within 0.5 m.
- 2026-11-21: target_gone and target_left measure from where the target stood when the step began.
- 2026-11-21: A creature target has gone when it no longer exists.
- 2026-11-21: An event ending a `go` ends the chain.
- 2026-11-21: An event ending a `do` ends that step, releases its claims, and the chain goes on.
- 2026-11-21: A `go` to a creature follows it once it has moved more than 0.5 m.
- 2026-11-21: `held_gone` ends only a `do`.
- 2026-11-21: `held_gone` watches the food an action that consumes would eat, else the chain's goods.
- 2026-11-21: `drop` sets down the last item taken.
- 2026-11-21: `drop` releases the inbound and in-flight of what it sets down.
- 2026-11-21: A `have` with no planned amount is met by one unit beyond the handed cargo.
- 2026-11-21: A `think` is about the step's target.
- 2026-11-21: A `think`'s witnesses are the other creatures with thoughts whose sight holds the step's position.
- 2026-11-21: A nested chain's failure ends the whole task, and nothing it did is undone.
- 2026-11-29: A `go` asks its query again when its target fails: gone, under a route verdict, or claimed against.
- 2026-11-29: An option target gone or claimed against on the way ends the chain.
- 2026-11-21: A start that finds its thing no longer what it was forgets it.
- 2026-11-21: A start that starts nothing ends the chain.
- 2026-11-21: After a start that started nothing the creature decides again at its interval, not at once.
- 2026-11-21: Claims the runner takes on targets it resolves itself reach the claim index in the same update.
- 2026-11-21: Every claim the runner releases leaves the claim index in the same update.
- 2026-11-21: Claims are sized at the start with the handed cargo and a cut's expected yield.
- 2026-11-21: After a take, the goods' claims are rewritten to the cargo plus what it lifted.
- 2026-11-21: That rewrite is capped at the root's live need net of others' in-flight, plus the cargo.
- 2026-11-21: Once a take of the goal's item has completed, the goods' claims are not sized from the plan again.
- 2026-11-21: A take of another item leaves the goods' claims to the plan.
- 2026-11-21: A `drop` of the goal's item returns the goods' claims to the plan until the next take.
- 2026-11-21: A step naming the goods' claims after a take, with none held, takes them at the amount the last take's rewrite left.
- 2026-11-21: The cargo a take reads is the handed cargo plus what the chain took of the item, never its claims.
- 2026-11-21: A take that lifts nothing while carrying no cargo ends the task at the source.
- 2026-11-21: A take that lifts nothing while carrying cargo goes on with its goods' claims at the last rewrite's amount, else the handed cargo.
- 2026-11-21: A build with no builder spot takes no slot.
- 2026-11-21: `place_packaged` installs the package carried, else the option's `target`, else the step's own target.
- 2026-11-21: A `put` with no `amount` puts what is carried, capped at the goal's planned amount plus the handed cargo.
- 2026-11-21: `amount="carried"` puts the cargo its inbound claim covers.
- 2026-11-21: The loader refuses a `drop` with no take before it.
- 2026-11-21: The loader refuses inbound or in-flight named on a take.
- 2026-11-21: The loader refuses a `do` acting on a target with no `on` and no `go` before it.
- 2026-11-21: The loader refuses an action used on a kind its `go`'s query never returns.
- 2026-11-21: The loader refuses `held_gone` on a `go`.

Rules from the first build of chains in the decision:

- 2026-11-29: A chain several needs name is one option, on the most pressing need's rung.
- 2026-11-29: That option is shown and labelled by the need that set its rung.
- 2026-11-29: A need's chain option reads the level the creature's need holds.
- 2026-11-29: A need's or an idle row's option is identified by its chain alone; its target is not compared, so a nearer source for the same chain does not displace the chosen one.
- 2026-11-29: A running chain no option names (an order, or a chain whose option is no longer offered) keeps its task against lower rungs; a need's chain holds while the creature walks and ends where the walk ends (2026-11-30).
- 2026-11-29: A running chain no option names yields to an option on its own rung or a higher one.
- 2026-11-29: The claim holder carries the needs its option serves, which the food rule reads.
- 2026-11-29: For food, an option serving a need reads only holders of the same needs on a rung no lower as taking.
- 2026-11-29: For food, any other option (work, idle, an order) reads every holder as taking.
- 2026-11-29: Anything that is not food any other holder takes, whatever the option.
- 2026-11-29: A work entry is offered per available goal of its type, in goal id order.
- 2026-11-29: A work entry's items are the goal's accepted items, else the goal's yield.
- 2026-11-29: A `root` work entry is offered per available goal with no parent.
- 2026-11-29: A work option's planned amount is the root's available need, capped at the source's share when the source is a pile or a storage container.
- 2026-11-29: A cut's expected yield is the harvestable's most per cut, capped at that planned amount, and is what the cut plans.
- 2026-11-29: Only a pickup's planned amount is capped at what the creature can lift.
- 2026-11-29: A work option whose planned amount is zero shows as NoRoom.
- 2026-11-29: An option's first target is the first `go` it reaches, through unmet `have` steps and `run` steps.
- 2026-11-29: An option's label is its need's, its work's category's, or its idle row's behavior's.
- 2026-11-29: Idle rows are always offered, ranked by their order, and get their targets only when the selection reaches them.
- 2026-11-29: A chain that finishes as it starts is done, and the next decision waits for the interval.
- 2026-11-29: A chain that does not start is refused on its chain, goal, and first target for 300 AI updates, read only by chain options.
- 2026-11-29: A refused query pick gives way to the next candidate the query already ranked that is not refused; with all refused the option has none.
- 2026-11-29: A refused place target is refused whatever the place.
- 2026-11-29: A need's chain that finishes as it starts with its need unmet is warned of once per creature and chain.
- 2026-11-29: The decision after a chain that does not start waits for the interval.
- 2026-11-29: A need a creature's chains meet crossing into critical decides at once.
- 2026-11-29: An option target under a route verdict keeps its task.
- 2026-11-29: A re-query answering the same target ends the chain.
- 2026-11-29: A condition name may join parts with `/`, so `current_task` takes chain ids.
- 2026-11-29: A query's cache and wait are kept per creature, query, and goal.
- 2026-11-29: What the query evaluator keeps for a goal is dropped once the goal is removed.
- 2026-11-29: A hand-written option and a chain option tied on every term and on their tie-break id rank the hand-written one first.

Rules from the first build of conditions on rows:

- 2026-11-29: A row's `when` is parsed once at load; one that does not parse is a load error naming the file, the entry, the row, and the column.
- 2026-11-29: A row's `when` is asked about the creature the row is read for as `self`, with no `target` bound.
- 2026-11-29: A `<satisfiedBy>` or `<idle>` row's `when` is asked once per decision, as the creature's options are made.
- 2026-11-29: A need below seek names a chain only through a row that applies.
- 2026-11-29: An idle row that does not apply leaves the order of the other idle rows as written.
- 2026-11-29: A need with a `<satisfiedBy>` row is the chains' to meet whether or not a row applies at the decision.
- 2026-11-29: A need below seek none of whose rows applies offers nothing, and the decision's trace lists it as having no row that applies.
- 2026-11-29: A running chain whose row's `when` is false is a running chain no option names.
- 2026-11-29: A query row's `when` is asked each time the query is asked, by the decision and the runner alike.
- 2026-11-29: A query row that does not apply bounds no search, as it weighs and removes nothing.
- 2026-11-29: A query's kept definition terms and recorded wait are kept only while the same rows apply.
- 2026-11-29: A query with an `exclude` or `prefer` row on an unanswered fact answers so whatever the row's `when`.
- 2026-11-29: The row that bounds a query's search by distance carries no `when`.
- 2026-11-29: A query asked with no world to read reads every row's `when` as Unknown, so a conditional row does not apply.
- 2026-11-29: A query takes at most 64 rows with a `when`; more is a load error.
- 2026-11-29: Two conditions are exact negations when one is `not` of the other, or both are one comparison of the same operands with complementary operators.
- 2026-11-29: The negation warning is for two `<satisfiedBy>` rows of one need and two `<idle>` rows of one behavior.
- 2026-11-29: Row conditions wired with a library they were not compiled from stop the game with a logged error.

Rules from the first build of the need entries:

- 2026-11-29: A colonist's needs are built from the human's entries: levels, drain, and mood cost, with no value in code.
- 2026-11-29: A behavior may hold a need and nothing else; `human/temperature` holds Temperature, and `human/enjoying_nature` holds Recreation.
- 2026-11-29: A creature with no mood takes no mood cost from any need.
- 2026-11-29: A thought source names a need by its id, and one naming none of the sim's needs is a load error.
- 2026-11-29: A `<Needs>` file in a creature folder is a load error, like any root the folder does not hold.

Rules from the first build of enjoying nature:

- 2026-11-29: `enjoy_nature` restores 5 Recreation a game hour for at most two game hours at a time, the owner's starting values, as a fixed 120 s action paying 10 along; it replaces the open-ended 2 a minute up to 90 chosen in writing this document.
- 2026-11-29: A need a `<satisfiedBy>` row names and the hand-written needs code also meets is a load error naming the creature and the need.
- 2026-11-29: A running chain's place target is kept by its option at every decision while the chain is at its first `go` or the acting `do` after it; its query is not asked again.
- 2026-11-29: A place a `go` asks its query for again is a new target when it is more than 0.5 m from the old one.
- 2026-11-29: A creature's needs tab lists the needs it acts on (the hand-written ones and those a `<satisfiedBy>` row names) under Needs, and the rest dimmed under Comfort.

Rules from the first build of the creature's need list:

- 2026-11-30: A creature's need list is its needs in the creature's order, a mod's included; more than 16 is a load error naming the creature.
- 2026-11-30: A creature without a need the hand-written needs code meets for every colonist is a load error naming the creature and the need; a need that code does not meet may be there or not.
- 2026-11-30: The need term, a thought source, a need's chain rows, a `<need>` step, and an action's rows find a creature's need by its id, matched to the creature's list once and a slot after; a creature without it reads unknown, offers nothing, and is not moved.
- 2026-11-30: The info panel, the needs tab, and the mood breakdown list a creature's own needs by their labels.
- 2026-11-30: A need option's nearest-of round widens with the rounds of the query of the `go` it first reaches, through `run` and unmet `have` steps; a routed round starts it over.
- 2026-11-30: An action's `<restore>` and `<consume>` take any need a behavior or creature brings; a creature without it is not restored.
- 2026-11-30: The dev tools name a creature's needs by their ids; the dev `need` verb takes an id, else a label, in any case.

Rules from the first build of washing:

- 2026-11-30: A need option's query asks first the source the creature's running need task heads for, another need's included, as the hand-written needs do.
- 2026-11-30: A hand-written option ranks before a chain option tied with it on everything before the tie-break id, whatever their ids.
- 2026-11-30: An action a chain runs has a `label`, the name the player sees it by; one without is a load error.
- 2026-11-30: A need met by a chain reads in the decision trace as a hand-written need's option does, a satisfied row included.

Rules from the first build of drinking:

- 2026-11-30: Tied need options rank in the hand-written code's need order, whichever path meets each need.

Rules from the first build of relieving:

- 2026-11-30: A need's chain option whose first target is a place reads `(using ground)` while that place is where the
  creature stands, as a hand-written need met on the ground reads.
- 2026-11-30: A chain several needs name ranks ahead of its sibling chains only: by a tie of score at a decision, and by
  rule where a walk ends; elsewhere on its rung serving more needs changes nothing, replacing "ranks first, ahead of score".
- 2026-11-30: A chain several needs name is shown by a critical need first, then the earliest in the hand-written code's
  need order, replacing "the lowest".
- 2026-11-30: A relief spot with a route verdict is passed over for the next spot (owner ruling).

Rules from the first build of sleeping:

- 2026-11-30: A creature is bound for sleep from the moment a chain whose next action is `asleep` takes its task until
  that action ends, so its suspended record holds nothing from the decision on, its walk to a bed included.
- 2026-11-30: A sleep walked to a bed is re-checked on arrival as relief is; with Energy no longer below seek there,
  the colonist does not lie down (owner ruling, as for relief).

Rules from the first build of colony membership:

- 2026-11-30: A human who is not a member is a mover like any other to the player: drawn only while a member
  sees him, and not selectable; a selected colonist who leaves is deselected, his details dialog closes, and
  direct control of him ends.
- 2026-11-30: The kind `colonist`, in a condition or a query's `<from kind>`, counts a remembered sighting of a
  human by whether he is a member when it is asked, not when he was seen.
- 2026-11-30: A human who leaves the colony drops the colony work he is doing at his next decision, as an
  interruption drops it, whatever the action; a need's task or chain he is running goes on.
- 2026-11-30: The goals count what the colony knows from its members' memories alone.
- 2026-11-30: An order given is held on the colonist and offered at each decision on the `player_order` rung until its chain ends; one not started waits behind the rungs above it.
- 2026-11-30: A second order replaces the first, whether or not it can be done; there is no queue of orders, and a running order's chain whose order is no longer held is taken off at the next decision.
- 2026-11-30: An order whose chain is refused as it starts, or whose route fails, is dropped, and leaves no refusal on its target; one that cannot be done at a decision is dropped once started, and before that only where nothing on a higher rung is selectable.
- 2026-11-30: Direct control wins over an order: taking it drops the order, and a colonist under it is given none.
- 2026-11-30: A human who leaves the colony drops the order he holds at his next decision, and a running order's chain is taken off as for a replaced order.
- 2026-11-30: An order takes the target its `on` names (a place on the ground, a remembered thing with the capability), and an order's chain whose first `go` asks a query is a load error.
- 2026-11-30: An order keeps the colonist's suspended work as a need's chain does.

The owner, replacing the 2026-11-17 line that relief is decided when the colonist sets off:

- 2026-11-30: A need's chain asks again where its walk ends whether its trip is still needed and which of its needs'
  rows fits, so relief (bladder, bowels, or both) is decided on arrival, and a need not below seek on arrival is not met.

Made in building the eating chains, each matching what colonists did before:

- 2026-12-03: A `<satisfiedBy>` row whose chain acts before it walks with an action that consumes applies only while the creature holds a unit it would use up.
- 2026-12-03: `carried_food` counts the edible units he carries, what `<consume>` takes from.
- 2026-12-03: A meal is sized at each decision that keeps its chain, and its source claim follows.
- 2026-12-03: An idle row may give its option's text for each status (`label`, `noRoom`, `reserved`, `regrowing`, `noSource`).
- 2026-12-03: An idle row whose first query draws nothing from the generator is resolved at each decision; one that draws waits for the selection to reach it.
- 2026-12-03: A take that is not a meal shows NoRoom when the pack has no room for a unit of the cut's yield.
- 2026-12-03: A need's option names where its food comes from: the pack, a cut, a pile, or a storage container.
- 2026-12-03: A gatherer whose idle row no longer applies on the way yields to an idle option on its rung.
- 2026-12-03: The source a need's chain heads for is asked first by another need's query only when this chain does not refuse it, read with its kind and item.
- 2026-12-03: A kept storage container is asked for every item it lists, and the rank order picks among them as a fresh pick does.
- 2026-12-03: A need's chain past its first `go` and the acting `do` after it is its option whatever the first `go`'s query picks: that leg's target is neither kept by the query nor compared with its pick.- 2026-12-03: No need is required of a creature: with no hand-written code meeting a need, the load refuses none for its absence, and a `<satisfiedBy>` row may name any need.

Made in building the eating chains, where colonists differ from before:

- 2026-12-03: The runner checks a walker's claimed-against target every frame, so a need chain whose target another takes gives it up at once, not at the next decision.
- 2026-12-03: An idle row may give the colonist card's text while its chain runs (`card`); a chain serving no need reads the decision's text for it in the details dialog, on the walk as at its spot. Gathering food reads "Gathering food" on the card and its row's text in the dialog.
- 2026-12-03: The loose-item take reads "Pick up" in the task list, as hauls did; the hand-written action line read "Pickup".
- 2026-12-03: A meal's alternate that a nearest-of route answer picks is sized for the needs at the answer, capped by what the source had left when the round was asked; the hand-written code took the round's size.

Made in building the wandering chain, each matching what colonists did before:

- 2026-12-04: `wander_point` draws up to six points (`count="6"`), the hand-written wander's one try and five more, where the example had one.
- 2026-12-04: A query whose every `<from>` row is `place="around"` is bounded by the rows' radius, so it needs no `distance` exclusion: measured back from rounded world coordinates, a point on the radius could read just over it and be lost, taking another draw.
- 2026-12-04: A weighted query of alike candidates from one `place="around"` row, asked for no alternates, stops drawing at the first point that survives: the same generator, the same draw order and count per try as before, and points equal to before to float rounding.
- 2026-12-04: A drawn point's disc fit is ground joined to the creature where its disc stands clear of built walls (`discFitsAt`), not the walkable test at eight points round its rim.
- 2026-12-04: An idle row walking to a drawn place is not offered while a nav system has no mesh, scores 0, and is no option when no drawn point fits.
- 2026-12-04: A walking wander decides every frame and keeps its point without asking nav; one whose route failed or waits on ground still to be meshed draws a fresh point, and a failed point leaves no verdict.
- 2026-12-04: The hold with no option reads "Waiting for the area to settle", and a need newly critical wakes it at once, as it wakes any task waiting on the interval.
- 2026-12-04: An idle row is a wander only when every `<from>` row of its first `go`'s query draws points around the creature; one that can also give a fixed target (a `here` fallback, a remembered thing) runs by the ordinary rules.
- 2026-12-04: A query that draws points around the creature records no wait: another draw is other points, so a batch passed over says nothing of the next.
- 2026-12-04: A `go` that is its chain's last step is walked to the movement's arrival, at its start as on the way.
- 2026-12-04: A walk a chain ends with ends where the movement does, not within reach of its point.
- 2026-12-04: The wandering row gives the option's text "All needs satisfied" (`label`) and the card's "Wandering" (`card`).
- 2026-12-26: Both wander rows' `label` is "Wandering", as their `card` is: an activity line says what he is doing, not why.

Made in building the wandering chain, where colonists differ from before:

- 2026-12-04: The hold with no option is no task, where the hand-written hold was a wander task with movement off; the colonist card reads "Waiting" for it, where that read "Wandering", and "Idle" for a colonist with no task and no reason.
- 2026-12-04: A wanderer's details dialog reads the decision's text on the walk ("All needs satisfied"), as every chain serving no need does, where the hand-written wander read "Going to target".
- 2026-12-04: Only a decision whose selection reaches the wander draws its points, so other options taken first draw nothing from the generator.

Made in building the placing chain, each matching what colonists did before:

- 2026-12-04: A work entry may give its option's text (`label`, with `{}` for the thing its goal works on, and `carrying` while the creature carries that packaged thing) and the card's (`card`); the placing entry reads "Placing {}", "Delivering {}", and "Placing".
- 2026-12-04: The placing entry is in the `hauling` category. Changed 2026-12-22: it is in `construction`.
- 2026-12-04: A placement goal is kept up at every frame, before the decision, so its work is offered at the decision the player's spot is first seen by and taken back at the one it is cancelled by.
- 2026-12-04: A placement's option reads the spot and turn from the packaged thing at each decision, and offers nothing for a thing another colonist carries or one with no spot.
- 2026-12-04: The install puts the thing down at the spot and turn its option took, position and turn together.
- 2026-12-04: A placement does not rise with the age of its goal (`ages="false"` on its entry).
- 2026-12-04: The target a work option names itself shows Reserved while another holds the use a step of its chain would take on it; the install holds the thing's use, so a thing already at its spot is installed by one colonist, and a thing the creature carries is claimed by nobody.
- 2026-12-04: A work chain on a packaged thing whose spot the player took away is not held against lower rungs, so a cancelled placement is set down at the decision that sees it.
- 2026-12-04: An action whose `on` is `packaged` starts only on a packaged thing.
- 2026-12-04: A running placement is its option only while the thing's spot is the exact one the chain took; a spot moved by any distance is another trip, and a placement whose thing is gone, installed, without a spot, or given another spot is not held against lower rungs. A `carrying` text reads whole whether or not the entry gives a `label`.
- 2026-12-04: A `have` of a packaged thing is met while the creature carries it, whether or not another has placed it since, so the install lets go of it.

Made in building the placing chain, where colonists differ from before:

- 2026-12-04: A placement given another spot, before or after it is lifted, is carried to the new spot; before, the colonist carried it to the spot he had set out for. A change of turn alone at the same spot keeps the turn his option took.
- 2026-12-04: The action line reads the lift and the install by their labels, "Pick up" and "Place"; the hand-written action line read "PickupPackaged" and "PlacePackaged".
- 2026-12-04: A placer's details dialog reads the decision's text ("Placing Storage Box") on the walk as at the spot, as every chain serving no need does; the hand-written placement read "Going to placement" and "Placing item".
- 2026-12-04: Two placements tied on every term of the ranking order by their goals, and a placement tied with a hand-written option ranks after it; before, the tie went by the packaged thing's entity id.

Made in building the teardown chain, each matching what colonists did before:

- 2026-12-04: The teardown entry is in the `construction` category, on `committed_work`, takes no claim, does not rise with its goal's age (`ages="false"`), and reads "Deconstructing structure" and, on the card, "Deconstructing".
- 2026-12-04: A work option scores with the colonist's level in the skill of the first action its chain performs (a `<work rate>` or a duration's `skill`); none when that action names no skill.
- 2026-12-04: A structure a chain walks to is worked from the nearest walkable point to its place, which is its target from then on (reach-tested, its route verdict kept, its route asked there), its distance its own place's; with none it is no source.
- 2026-12-04: A work entry whose acting `<work>` acts on no `target` or `destination` its option names is a load error, since its guards could not be read before it is offered.
- 2026-12-04: A `<work>` is offered only on a target its guards let it start on, and one its guards refuse at its start ends the chain with no refusal, so the creature decides again at once.
- 2026-12-04: The colonist card's meter for a `<work>` reads its target's work, counted down for a teardown, whichever path started it.

Made in building the teardown chain, where colonists differ from before:

- 2026-12-04: A teardowner's details dialog reads the decision's text ("Deconstructing structure") on the walk as at the structure, as every chain serving no need does; the hand-written teardown read "Going to structure" and "Deconstructing".
- 2026-12-04: A teardown tied with a hand-written option on every term of the ranking ranks after it; before, the tie went by the goal's id against the other option's id. Two teardowns still tie by their goals.
- 2026-12-04: A colonist walking to a teardown that stops being offered while its structure stands keeps walking against lower rungs and works it on arrival, by the rule that a work chain whose goal is no longer offered keeps its task against lower rungs; before, he dropped it at the next decision.

Made in building the build chain, each matching what colonists did before:

- 2026-12-04: The build entry is in the `construction` category, on `committed_work`, does not rise with its goal's age (`ages="false"`), and reads "Building structure" and, on the card, "Building"; its chain's id is `build`, where the example had `build_at_spot`, so the `work` task group's `build` names it.
- 2026-12-04: `<from goal="spots"/>` gives the places a goal is worked from: a foundation's builder spots, each a numbered slot walked to at its stand point; else a wall's allowed sides at their stand points; else the destination's nearest walkable point. Only a builder spot is a slot.
- 2026-12-04: A builder spot another holds is passed over before its stand point or reach is asked; the spots read Reserved only while others hold every one, naming the first spot's holder, and with one free that does not serve him there is no source.
- 2026-12-04: The goal's spot the creature holds is asked first and taken alone while it serves, as the kept target is.
- 2026-12-04: A slot any `do` names is read by the work entry's source query, since a slot is numbered by the source whatever the step acts on.
- 2026-12-04: Stand points of spots and sides are worked out once per goal, place, and radius in an update and shared by every creature deciding in it, and the spots query records no wait.
- 2026-12-04: A work option whose `<work>` acts on a structure is at the distance of the structure's own place, wherever it is worked from.
- 2026-12-04: A destination no step of a work chain walks to is not reach-tested at selection.
- 2026-12-04: A work chain is held against lower rungs while it is not offered only while its `<work>`'s guards would still let it start on the structure it acts on (a teardown while work is left to undo, a build while its site is under construction and not ordered demolished); once they would refuse it, it is let go, so a builder walking to a site ordered demolished lets it go at his next decision. So is a build whose builder spot a cut took or moved off where he would stand for it (`ActionSystem::builderSpotLeft`, the test his work is held to).
- 2026-12-04: A builder spot that moved half a metre (`ActionSystem::kSameSpotMeters`) or more is another walk, to where the spot lies after the move; any other place within that distance is the same.
- 2026-12-04: A refusal on a builder spot refuses that spot alone, and the work entry's source query then takes the next candidate it ranks that is not refused; a refusal on any other place still refuses the chain every place.
- 2026-12-04: A builder of a wall, for its closing check, is a colonist whose work chain's `<work>` counts up on it, at work or on the way.

Made in building the build chain, where colonists differ from before:

- 2026-12-04: A builder's details dialog reads the decision's text ("Building structure") on the walk as at the site, as every chain serving no need does; the hand-written build read "Going to build site" and "Building".
- 2026-12-04: A build tied with a hand-written option on every term of the ranking ranks after it; before, the tie went by the goal's id against the other option's id. Two builds still tie by their goals.
- 2026-12-04: The in-progress margin goes to the option for the builder spot he holds alone; before, any spot of the site he was building had it.
- 2026-12-04: The log and the dev tools name the running action by its entry id, `build`; before, `Build`.
- 2026-12-04: A build option's spot is chosen when the option is offered, so a build the selection never reaches reads no source when no spot serves the colonist; before, a spot was chosen only for the option the selection reached, and one it did not reach read available.
- 2026-12-04: A builder walking to his spot whose stand point the mesh stops giving or he stops reaching, the spot itself unmoved, with no other spot of the site serving him, keeps walking against lower rungs by the rule that keeps a running chain no option names, and works the site from where that walk ends; before, he let the site go at his next decision.

Made in building the site clear chain, each matching what colonists did before:

- 2026-12-04: The site clear entry `clear_site` is in the `construction` category, on `committed_work`, rises with its goal's age, scores with Farming, and reads "Clearing {} from build site", `{}` the blocker by its label, and on the card "Harvesting"; its action `clear` reads "Harvest" on the action line and is timed at Harvesting.
- 2026-12-04: A work entry may name the skill its option scores with (`skill`); left out, it scores with the skill of the first action its chain performs.
- 2026-12-04: `<from goal="blockers"/>` gives what stands on a site clear's footprint, inside it or reaching over its edge, opening only the memory cells under the footprint's box and each reacher's; a blocker is not passed over for regrowing.
- 2026-12-04: The fact `destination_distance` is a candidate's distance to the goal's destination, so the blockers rank by the whole trip; a work option whose source query weighs it and whose chain walks first to that source is as far as that whole trip.
- 2026-12-04: The source a work entry's take cuts is gated on the tool its cut names; a work entry whose take cuts its source (its action works on harvestables), and whose source query knows of none he could cut, offers no option and leaves no row.
- 2026-12-04: A remembered thing another holds that ranks ahead of a work option's pick shows beside the option as a Reserved row of its own.
- 2026-12-04: A work entry with a source query names the source it picked in its label's `{}`.
- 2026-12-04: A clear whose blocker stands off its goal's footprint, or whose goal is gone, is not held against lower rungs, so a clearer walking to a tree the outline was cut back from, or to a site cancelled or ordered demolished, lets it go at his next decision; one walking to a tree he learns is gone ends the walk at once.
- 2026-12-04: A footprint cut smaller while he walks moves the clear goal's destination point to the new footprint's interior; the walk he is on stays his while its tree still stands on the site (the destination is the blueprint, compared by its entity), and his next pick ranks the blockers by trips to the new point.
- 2026-12-04: A work chain whose take cuts a remembered harvestable yielding the item a colonist carries in both hands toward a delivery still wanted is the same-yield cut the two-hand guard holds the delivery against, on any rung, so a colonist carrying Wood to a storage container delivers it before he clears a site of trees.
- 2026-12-04: A take toward a goal that wants no item finds nothing it carries already taken, so a clearer whose arms are full of an earlier clear's wood still cuts.

Made in building the site clear chain, where colonists differ from before:

- 2026-12-04: A clearer's details dialog reads the decision's text ("Clearing Oak from build site") on the walk as at the tree, as every chain serving no need does; the hand-written clear read "Going to resource" and "Harvesting".
- 2026-12-04: A clear tied with a hand-written option on every term of the ranking ranks after it; before, the tie went by the goal's id mixed with the blocker's key against the other option's id. Two blockers whose trips both pass the distance factor's farthest distance still rank by trip; before, they tied on score and went by that mixed id.
- 2026-12-04: The log and the dev tools name the running action by its entry id, `clear`; before, `Harvest`.
- 2026-12-04: The blocker a clearer walks to is kept while it survives; before, it held only the in-progress margin over another blocker of the site he came to know nearer.
- 2026-12-04: A clear whose start is refused at the tree (the tree gone from his memory, the tool lost) decides again at the interval; before, he decided again at once.

Made in moving the work entries onto the work services, each matching what the hand-written gathering does:

- 2026-12-04: A work entry that fetches or cuts plans the root's available need less his own goods toward the root, and is not offered once those goods cover it.
- 2026-12-04: A pickup toward a storage root is capped at the storage container's room net of others' inbound, is not offered when there is no such room, and then asks no source; its take asks for and claims the planned amount, not the share its query gave.
- 2026-12-04: A cut toward a storage root reads the storage container's room net of others' inbound and of the creature's own goods toward it: none left, no cut; and each source is cut only when that room takes the smaller of what the rules still ask and its most per cut. A cut is not capped by the room, since it lands its whole yield.
- 2026-12-04: A carry-in (`source="carried"`) toward a storage root is capped at the storage container's room net of others' inbound.
- 2026-12-04: A cut's tree holds by the in-progress margin, as the hand-written cut ranked each tree with the margin on the one it was on: a cut walking to a bush 30 m off switches to one he learns of 25 m nearer, and holds against an equal one or one a few metres nearer. A pickup's pile and a withdraw's storage container are picked afresh at each decision, as the hand-written haul's margin went to every source alike.
- 2026-12-04: A work chain whose root goal is gone holds no task against a lower rung: the cut for a cancelled site is let go and its armful put down.
- 2026-12-04: A work option's destination is not reach-tested only when it is at the very point of the first target; one within half a metre of it is tested. No shipped entry's option moved: placing a packaged thing is the one shipped entry that walks to a destination apart from its first target, and a thing within half a metre of its spot already counts as had, so its first target is the spot.

Made in building the gathering's engine pieces, each matching what the hand-written gathering does:

- 2026-12-04: An entry with `gathers` is a leg by its chain's shape: `source="carried"` the carry-in, a take of its source that works on harvestables a cut, any other take of its source a pile pickup. No attribute names the leg.
- 2026-12-04: A landed cut or a gathering pickup does not end its chain: the chain goes on as its own delivery leg, a decision comes at once, and a further leg the decision selects takes the cargo on under the same instance id; the delivery the decision keeps is chosen. The observable result is the hand-written one: the next leg, or the walk in, decided at once with the claims intact.
- 2026-12-04: The cargo a leg takes on is counted on its goal from the decision that offers it, so a `have` is met only by goods beyond the cargo, and its claims are sized from it at the start: a cut claims the cargo inbound and the cargo with its expected yield in flight, a pickup the cargo with what it lifts, a carry-in what it delivers.
- 2026-12-04: Work whose chain names an inbound claim (it brings goods to its goal) is offered for a goal waiting on its materials as for an available one; other work waits for the goal to be available. So a carry-in reaches a craft or build waiting on materials, and a `goal="build"` entry fetches a site's due materials.
- 2026-12-04: A gathering's take with no room to carry what it lifts is a NoRoom row, before any source is asked; a source a gathering's cut could take is passed over, as the query's definition gate, when its cut does not fit his carry while he gathers or the storage container's room, and with every known source so passed over the option is a NoRoom row.
- 2026-12-04: A work option toward a storage root ranks within its rung by the storage container's priority for the item, as a stocking haul does. Added 2026-12-22: above every one that has its minimum while the storage container is short of its own.
- 2026-12-04: `gathers` on an entry whose take clears its source is a load error, and a take whose source query reads storage containers (a pull) is no leg of a gathering. Changed 2026-12-22: toward a craft it is a pile pickup's leg.
- 2026-12-04: A gathering's fresh cut claims the goods the creature holds toward the root as its cargo; a landed cut commits the smaller of what it carries, what it accepted in flight, and what the root still needs, ending at 0; a pickup commits what it holds, no more than its claims named; a take that lifts nothing onto cargo asks for a decision.

Made in closing the gathering's and the pull's engine pieces before their entries ship, each matching what the hand-written gathering and pull do:

- 2026-12-04: A take whose source query reads storage containers is no leg even beside piles in the same query, and the runner's gathering rules key on the leg the decision ranks, not on `gathers` alone. Changed 2026-12-22: toward a craft it is a pile pickup's leg, beside piles or not.
- 2026-12-04: A work entry's queries read each storage container's stock above the minimum its own rules keep; others' source claims count against that stock. Changed 2026-12-22: only a pull leaves the minimum; a craft and a build site take everything held.
- 2026-12-04: A withdraw from a storage container commits what it lifted, no more than its claims named, with the destination's need not read again, gathering or not.
- 2026-12-04: A source storage container held by another ahead of the pick is its own Reserved row, as a remembered thing is.
- 2026-12-04: While he gathers, a pile too big for his carry is passed over for the next pile, in rank order, that fits; a pile holds a fresh cut back when any pile the leg would take is connected to him, a refused start included. The second half replaced 2026-12-22: no pile holds a cut back, the cheaper whole trip goes first.
- 2026-12-04: A gathering's pickup with no room to carry is a NoRoom row only when he knows a pile of the item; knowing none, it leaves no row.
- 2026-12-04: Work that brings goods is offered for a root waiting on its materials, not for a child goal waiting; nothing is offered for a goal whose root has nowhere to stand.
- 2026-12-04: Work on its delivery of goods (past its take, a pull's withdraw included) is a delivery a decision that keeps it chooses, and until then a gathering's next leg toward the same root takes its cargo on, as a hand-written haul past its pickup does; a chain's delivery ranks no hand-written carry-in.
- 2026-12-04: A walking work chain whose source storage container has nothing above its minimum ends its walk, whoever holds the container.
- 2026-12-04: An item a goal names twice is worked for once, and work that fetches goods is offered only for an item that can be carried.

Made in building the decision's candidate memo:

- 2026-12-04: The queries of one decision share one walk of each remembered definition they read, made only as far as some query asks, and keyed by the definition for one creature, position, and memory version; every answer is the one the query gives asked alone, and a walk never draws. A query's `cellsTouched` counts the cells its own asks opened, so a query reading a walk another opened counts fewer.

Made in building the work entries' texts, so the gathering's and the pull's rows read as the hand-written ones:

- 2026-12-04: A work entry's text names `{source}`, the source its query picked, and `{item}`, the item the goal wants, each by its label; `{}` keeps its meaning.
- 2026-12-04: A work entry gives its option's text for no room (`noRoom`), for a gathering's cut too big for his carry's room left (`noRoomForCut`) or the storage container's (`noContainerRoomForCut`), and while its sources regrow (`regrowing`); a Reserved row and a no-source row read `label`.
- 2026-12-04: A `<text root>` row gives `label` and `noRoom` for goals whose root is a build site, a crafting station, or a storage container.
- 2026-12-04: A work option's no-room row names no source and has no Reserved row beside it.
- 2026-12-04: A pile held by another ahead of the pick is shown as its Reserved row when no pile fits a top-up while he gathers.
- 2026-12-04: A work entry may give the task's text and the card's from the take that lifts the goal's goods on (`delivering`, `deliveringCard`), so a landed cut reads "Delivering <item>" and "Hauling" as the haul a hand-written cut became; the item is named by its label.
- 2026-12-04: A work chain's cut works for its root in the task panel once its take has lifted the goods.
- 2026-12-04: A work entry whose take draws from its source (a cut, a pickup, a withdraw) and whose source query knows of nothing he could take leaves no row; a source known but passed over leaves its no-source row.
- 2026-12-04: Work for a storage container with a category rule is offered for each item of the category as well as each item it names, once an item: a pickup for each remembered item of it, a carry-in for each carried; a withdraw for the items it names alone. No work is offered for no item.
- 2026-12-04: Work for any root (`goal="root"`) serves a build site, a crafting station, or a storage container, and no other root.- 2026-12-04: A work or idle text naming a placeholder it cannot fill is a load error: an idle text names none, a card none, and `{source}` only an entry with a source query; a name put in is not read for a placeholder again.
- 2026-12-05: The craft entry ships with its texts (`label`, `awaiting`, `unexplored`, `card`), `skill="Crafting"`, and `ages="false"`; work whose acting action crafts is offered for its goal waiting on materials or not, its row read from the station as it stands; `{}` in a craft's text names the station's current job by its recipe's label; a destination whose one slot a step holds is Reserved while another holds it, the holder read as "station in use by"; a craft whose station no longer holds its inputs at its start ends with no refusal.
- 2026-12-11: The cooldown after an episode is each low-mood behavior's own `cooldownHours`, required and above 0, started when that behavior's episode ends by any path; the colony-wide `<Cooldown>` of `<Episodes>` is gone (owner's answer).
- 2026-12-11: `<ends hours>` count from the act, the first action the chain starts outside a `have`'s fetch, not from the chain's start, so the walk to the target counts none (owner's answer); an `<effect>` chain with no such `<do>` beside `<ends hours>` is a load error (the builder's, following from it).
- 2026-12-11: The start limit runs from the pick to the act, a walk with no way ends the episode with no relief, `<ends when>` is asked only once the act has begun, and a fetch is no part of the act (the orchestrator's rulings, following from the owner's answer).
- 2026-12-11: A library wired again keeps each colonist's cooldown, and an episode it cuts ends as interrupted; learned affinities go with the replaced library's indices.
- 2026-12-11: `affinity(behavior)` reads the baseline before the roll first sees him.
- 2026-12-11: A colonist's affinity is his baseline, worked out from his attributes and traits at each read, with the learned part `MoodTendencies` keeps; `<affinity attribute from to add>` and `<affinity trait>` replace the condition rows `<affinity when add>` asked once at creation; a trait shifts by `traitShift` (0.5), the shifts add, the baseline is held at `baselineMost` (1.5), and drift returns to the baseline (owner's answers).
- 2026-12-11: A colonist under direct control rolls as any other, and an episode picked for him releases control and tells the scene through the decision's control-taken callback (owner's answer).
- 2026-12-11: Energy does not drain while a colonist sleeps, and a sleep restores 100 at the place's `sleep_quality` (a Straw Bed 70, the ground 50); his other needs drain on (owner's answer).
- 2026-12-11: A drain's rate rows are evaluated by the decay each tick, compiled with the other row conditions; the `asleep` term is true while the action he is doing is an `asleep` one, and false while he does none.
- 2026-12-11: While he sleeps thirst, hunger, bladder, digestion, and hygiene drain at half their rate and recreation not at all (owner's answer, replacing "his other needs drain on").
- 2026-12-11: Sleep pays as it goes, evenly, so a woken sleeper keeps what he slept: "Sleep should not pay when it finishes, that's not how humans work" (owner's answer, replacing both the payment at the end and WOR-1084's `curve="2"`).
- 2026-12-11: A rate row's `multiply` is at most 100, so the rows multiplied together stay finite and a 0 among them still holds the need; the decay stops the game when it runs unwired or meets a creature or need its library lacks (the builder's, following the no-fallback rule).
- 2026-12-11: A storage goal takes every category its storage container's category rules take, where it took the last rule's alone (WOR-1282), so a Storage Box's raw materials rule had no loose goods hauled to it.
- 2026-12-12: An episode's toast is raised once, as its act begins; a `go` to a creature arrives beside it; a `do`'s `target_left` may carry `beyond`, the distance from him past which the creature has left (earshot); the fact `sleeping` reads a creature candidate asleep; a `think` gives to a target or a witness with a mood, whether or not it has had a thought before, and a sleeper witnesses nothing (the builder's, for Vent, Snipe, Argue, and Spread gloom).
- 2026-12-12: `card` on `<lowMood>`, required, the roster card's short text; the end event `target_asleep`, asked on a `go` as it begins too; an episode whose drawn creature has died or been unloaded is over unfinished at the runner's next tick (the orchestrator's rulings on PR 648's review).
- 2026-12-12: The take amounts `full` and `pack`, sized where a low-mood behavior draws its target; the term `pack_room`; `<drop to="ground"/>`; `target_asleep` a load error on any step but a `go` (the builder's, for Binge eat, Eat the last of something, Hoard, and Scatter stockpile).
- 2026-12-12: `full` and `pack` sized again at the take, an empty take ending before the act; `every` on a `pack` take; `<relief wanted>`; an episode's undropped goods set down where he stands as it ends, and never counted as his food meanwhile; `every` passes over an item gone by its turn; the wanted thought follows his eating, relief or not (the orchestrator's rulings on PR 651's review).
- 2026-12-12: `<bursts count>`, the burst's thought grown through the repeat path and never lowered, and relief by the bursts landed however the episode ended (the owner's design); `follow="false"` on any `go`, one landing a run, a stacking type's repeat in bursts adding no stack, the least of 1 for a lift as for a sting, and the marker's flash from when each burst begins (the builder's, following from it). On PR 657's review (the orchestrator's): a run lands once and each receiver hears it once, a fetch's thought is no burst's, `count` at most 100, a run that starts no action or lands on nobody ending the chain, the flash 0.4 real seconds, the Log's count the bursts behind the amount held, and `target_left` refused after a walk that does not follow.
- 2026-12-12: `tendencyAt` in `<Affinity>`, required, where a tendency begins (2.0); the drift 0.002 a game hour (the owner's question 2); each behavior's picks counted in the season of its latest; the Bio tab's Tendencies, strongest first with the season's picks beside each name (the builder's, for Mood's Bio tab).
- 2026-12-13: Eating to full, at a place to eat, built (WOR-1085): `human/eat` open-ended at a unit each 120 game seconds to 95, `eat_a_meal` Hunger's one row, `place_to_eat` drawing `dining_table`, `chair`, and where he stands, `eat_from_pack` deleted; `meal` sized to the bound of the need chain's eating, a load error with none; a meal one finished event about its best unit, so one Ate a good meal thought (the owner's decision); `count` beside `from="nutrition"` kept at 1, refused above (the builder's).
- 2026-12-13: When two of a colonist's needs are equally pressing, the order of the needs in the creature's own need list decides which goes first, not an order built into the engine; a chain several needs name is shown by a critical need first, then the earliest in that list (the owner's decision, replacing "the hand-written code's need order" in both rules of 2026-11-30).
- 2026-12-13: Relief spots are sampled: `human/place_to_relieve` draws 16 points within 20 m (`place="around"`) in place of the grid, and `waste_nearby` and `food_nearby` read how near the nearest pile or food is, 0 to 1, in place of a sum over all of them; the weights stay 10 and -20 and the tuned distances 8 m and 15 m; `place="grid"` is deleted, since nothing else drew on it (WOR-1087, as signed off by the owner).
- 2026-12-13: In a decision a `place="around"` row draws once for the creature at its spot, and the query asked again in that decision answers from the same points, so sibling chains asking one query tie and `relieve_both` keeps winning when both relief needs seek; each new decision draws afresh, and an ask outside a decision (the chain runner) draws its own (the owner's decision, WOR-1087).
- 2026-12-13: Food preference built (WOR-1086): `human/food_to_eat` weighs diet, distance at -0.1, liking, recent meals, quality, freshness, maker, and meal time, with the gourmand scale, as signed off; only `quality` is answered, so on quality alone Good stew is worth 10 m more walk than Normal berries (the owner's sign-off); a weighed fact nothing answers is left out of the search's bound (the builder's).
- 2026-12-19: The site clear runs on marks (WOR-1476): `clear_site`, its `clear` action, `<take clears>`, `<from goal="blockers"/>`, and the clear goal are gone; a foundation marks what stands on its footprint, the marked entries cut it under the build's row, and a cut for a region's mark removes its source and drops what can't be carried off the footprint. Marked work whose own goal goes stops when withdrawn.
- 2026-12-14: A need's nearest-of route request races only the sources as good as the pick apart from distance, so a nearer, worse source can't win on its shorter walk; a better one it can't reach takes a verdict and the next decision takes the next best (the owner's choice of three, WOR-1086).
- 2026-12-20: Work on marks of a kind is offered for the marks nearest the creature, read from a per-kind index of the marks' places, as far out as one could still outrank the best option found; the pick is the one offering every mark would make (WOR-1492).
- 2026-12-23: Owned things in queries (WOR-1586): `has_owner` and `owned_by_self` answered, each owned item a candidate of its own, somebody else's passed over, and work and low mood drawing shared goods only.
- 2026-12-23: Beds have owners (WOR-1587): somebody else's placed thing is passed over by a step naming a `use` claim, a walk to one given away asks its query again, a step that would use one given away meanwhile starts nothing, and `human/place_to_sleep` weighs `owned_by_self` by 200 and `human/sleep_spot`, a weighted draw, by 1000. An `asleep` action started on a bed claims it for its sleeper, with nothing named in XML. Whoever lies in a bed as it is given away lies on through the chain's next steps, the lie-in included. A bed he may not use is never the ground he falls back to: he lies beside it.

Choices made in writing this document, not put to the owner:

- Creature loading: the asset registry reads only the primary file's asset definitions; a creature
  loader on the loading scene re-reads the base definition's `<creature>` block and the folder's other
  top-level files by root, in file name order; the base definition is the one named after the folder;
  an unknown root, a behavior included twice, and two rows setting one value are load errors; files are
  never named after the folder and the folder has no subfolders.
- The creature's order: the primary block's includes, then `<creature>` files' includes by file name,
  then its own behavior files by file name, then mods' additions in load order.
- Mods: a mod never writes into a shipped folder; it adds its own folder with its behaviors and a
  `<creature for="Human">` file naming the creature it adds to, and `<Traits for="Human">` for traits.
  Traits and attributes keep their replace-by-name rule.
- Ids as case-sensitive paths, with the shipped library in snake_case and a creature's folder part its
  definition name as written (`Cow/being_milked`).
- Short ids inside a folder: a short id names an entry of the same folder, else a top-level entry of
  the shared folders; from outside, the full id; a folder entry hiding a top-level id of its type loads
  with a warning. The file declares only the last part of its id.
- One behavior a file, with chains, queries, and actions in their behavior's folder; need ids plain
  names, shared by every creature; shared actions, work, and orders as top-level ids.
- Mood cost as `<moodCost>` rows the creature gives, not a value of the shared need.
- A low-mood behavior as a behavior with a `<lowMood>` entry, in the same library.
- The shared folders (`behaviors`, `actions`, `work`, `orders`, `facts`, `arbitration`), with
  `priority-tuning.xml` moving out of `work/` into `arbitration/`, and a file with an unowned root being
  a load error.
- Load order: the library, then creatures, with need ids collected before the condition vocabulary
  and cross-references resolved after all are read.
- Thought sources naming action entry ids and need ids.
- `GoalType` as the name of the goal list, with `clear` its own type.
- The ladder in `<ladder>` with `<rung>` entries; `survival` reserved.
- `<prefer fact>` as the row for food's free-before-held rule, sleep's bed-before-ground rule, and
  relief's latrine-before-ground rule; `fallback="true"` on a `<from>` row for the stand-where-you-are
  fallback; the fact `is_place`.
- `place="around"` with `minRadius`, to reproduce wander's ring, and since Relief spots sampled the relief
  spots; `waste_nearby` and `food_nearby` as how near the nearest pile and food are. (`place="grid"` and
  the proximity sums, which first reproduced the toilet finder, are deleted.)
- Idle rows ranking in the creature's order ahead of score.
- The term `carried_food`.
- Relief as three actions (`urinate` 2 s, `defecate` 4 s, `relieve_both` 5 s) and three chains; a chain
  named by several needs being one option, and the option serving more needs ranking first on its rung;
  the term `seeking(need)`.
- The hands rules keyed on the first `do` the chain will perform, counting an unmet `have`'s fetch.
- `enjoy_nature` as an open-ended action restoring 2 Recreation a minute of action up to 90.
- Fact tuning values in `assets/config/facts/`; the meal hours in the condition vocabulary.
- The craft completion rules as a `<craft>` effect, with craft fixed-duration before interruptable
  crafts.
- `asleep` as an action property.
- The `<leave_colony/>` step.
- `<drains>` and `<setBy provider>` as the two ways a level moves, and rate rows on a drain.
- `pays="end"` or `pays="along"` with a `curve` exponent.
- Action groups, matched to the target by the member's `on`.
- Claims named on `do` steps, sized at selection from the chain's planned amount.
- The step end events `held_gone`, `target_gone`, and `target_left`; an unanswered fact reading 0.
- Nothing of a chain surviving `Task::clear()`; resuming work being the suspended record's adoption.
- The retired, kept, and reshaped lines as drawn under Scope.
- `work-types.xml` deleted, its categories now the top rows of the work table.
- Facts doubling as condition terms on a target; `per` on weight rows and `count_of(query)`.
- The weighted pick's formula: score less the lowest, plus 1, over the best 16, with a distance bound
  required.
- The values under Changes to behavior: the food weights, `against_diet` weighed by -20, eating to 95,
  the sleep curve of 2, and the relief sample of 16 points within 20 m.
- 2026-12-23: An idle human strolls about a place drawn by weight, where he last slept (20), ate (3), or worked (2), and
  keeps to it for four hours; where he landed is not in the list, and with none of the three he idles about where he
  fell idle. While hunger or thirst is urgent he wanders with no place instead. An idle row's `about` and `keepHours`, the places `slept`, `ate`, and `worked`, a `<from>` row's `weight`
  and `within`, and the fact `idle_place_distance` are what it takes ([The place he idles about](#the-place-he-idles-about)).
- 2026-12-22: Work falls under the rows of the work table, a tree in data (WOR-1450). Of the matches that fit a task the narrowest decides, compared by what they name in the order recipe, station, item, skill, root, itemCategory, cut; two that name the same things with the same values are a load error, and a task no match fits falls under the row its entry's `category` names.

- 2026-12-23: A change of clothes is a list of steps a colonist holds, offered one at a time by the `<changeClothes>` row of
  a behavior (WOR-1601 "Colonists put clothes on and take them off"). What came off is put away by the same list, and
  what was set down for want of a free hand is picked up by it.
- 2026-12-23: A pack laid by to sleep is a place its owner takes food and tools from, through `<from container>`; it isn't
  put on to eat out of.
- 2026-12-23: A creature is bound for sleep while its chain has an `asleep` action still to do, whatever steps come first,
  so taking gear off before bed doesn't make its suspended record count again (widens the ruling of 2026-11-30).
- 2026-12-26: A colonist who can't get his own tool goes for a shared one, and the old one is shared as he takes it
  (WOR-1802 "A colonist whose own tool is lost or too far away takes another one instead of waiting"). Replaces the rule
  of 2026-12-23 that an owner goes for no other. Kevin: "we don't want indefinite waits".
- 2026-12-26: A colonist takes a tool the player gave him from whoever has it, asleep or at work (WOR-1802), where before
  he waited for them to set it down. Kevin: "if you manually assign a tool from one person to another as long as the
  distance check it met, it can be taken."
- 2026-12-26: Anybody hauls what somebody owns, by its id, to its owner's own storage container or a shared one (WOR-1588).
  Kevin: "haulers can move owned things around, they just can't use or equip them."
- 2026-12-26: A pile or a storage container he heads for holds by the in-progress margin, as a cut's tree does, and the work he
  set out on stays offered for what he promised whatever others claim. This replaces the pick made afresh at each decision.
- 2026-12-27: A category's minimum and maximum are totals over everything under it, beside an item's own (WOR-1854). While
  the category is short, any item of it the storage container takes is pulled from storage of any level or cut for. Before,
  they were each item's on its own, and a category pulled and cut nothing.
- 2026-12-31: A hauler on his way to a pile turns to more of something he already holds only when it is worth adding by the
  in-progress margin (WOR-1943). Before, a hair's difference turned him from a pile at his feet to one across the ground.
- 2027-01-01: A toilet is used by one colonist at a time, from up to 300 m away, and leaves no bio pile (WOR-768): the relief
  steps claim it, the query excludes one farther off, and `<spawn unlessAt>` skips the pile. What he set out to decides, so
  a toilet removed while he uses it leaves none either (the builder's choice).

## Historical addendum

- 2 January 2026: the work config files (`action-types.xml`, `task-chains.xml`, `work-types.xml`,
  `priority-tuning.xml`) and their registries were added, and the same day the chain design doc,
  [Task chains](../design/game-systems/colonists/task-chains.md).
- 5 January 2026: the "task chaining system" was built as chain ids, a +2000 continuation bonus while
  `chainStep` was past 0, and a step counter for Haul and PlacePackaged; it did not read the chain
  definitions, and refactoring Haul onto `Chain_PickupDeposit` was deferred. The same day the
  goal-driven task generation architecture was specified.
- 29 June 2026: the +2000 bonus became a tier classification, a mid-chain provisioning task at tier 4
  ([Colonist task arbitration](./colonist-task-arbitration.md)).
- 11 November 2026: the chain ids were deleted with the task claims work, since nothing read them;
  whether a task is past its pickup is `chainStep` alone.
- 17 November 2026: this document was first written for low-mood behaviors only, built beside the
  hand-written task code. The same day the owner retired the hand-written code, and the document was
  rewritten to describe the whole end state.
