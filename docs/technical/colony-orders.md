# Colony orders, technical

Status: In progress (2026-12-19). The sim side (order kinds, the mark store, marked work, ranking, cancel, the dev API) and hunting are built, and so are the selection panel's single order and the generic badge; the order tools, the asset's own mark, region marks, and the hunt button and badge are not. Player-facing spec: [Colony orders](../design/game-systems/world/colony-orders.md).

How marks are stored, offered as work, ranked, drawn, and authored. Paths are as of main at 0f93db778.

## What exists today

- `ecs::PlayerOrder` (`libs/sim/ecs/components/PlayerOrder.h`) is a per-colonist direct order on the `player_order` rung, issued by `AIDecisionSystem::issueOrder` (`ChainOptions.cpp`). Only `relieve_here` ships, only `/api/dev/order` issues it. Marks don't use it, and it is unchanged.
- Colony work is data: work entries in `assets/config/work/*.xml` offered once per available goal from `GoalTaskRegistry`. `cut_for_goal` (gathering.xml) and `clear_site` (clearing.xml) already fell trees and break rocks through the `harvest` and `clear` actions.
- Rocks (Granite, Basalt, Sandstone and the rest) are `harvestable` with `SmallStone` yield and `destructive="true"`. Trees are harvestable with `requiresTool`. No animal species exists; `assets/world/creatures/` holds only Human.
- Selection is single-pick (`SelectionSystem`), `WorldEntitySelection` is `{defName, point}`, and movers that aren't colony members are skipped.
- Per-entity screen badges: `world/placement/BlockedMarkers` and `world/mood/EpisodeMarkers`, drawn after entities in `GameScene`. That's the pattern for the generic marker.
- Asset templates are keyed by (def, `TreeTraits`, detail level) and never change for a live placed entity. Short flora is baked per chunk (`BakedChunkRenderer`, with `rebakeEditedSubChunks`), tall occluders are instanced (`InstancedEntityRenderer`). Static flora gets no part transforms, so the `<motion>` part path can't hide a layer.

## Order kinds as data

`assets/config/orders/marks.xml` declares each kind, under the `<orders>` root every file in `config/orders/` has (`assets::MarkEntry`, read by `FileReader::mark`):

```xml
<orders>
  <mark id="chop" label="Chop" icon="axe" colour="mark-chop" on="harvestable" row="fell_trees"/>
  <mark id="harvest" label="Harvest" icon="hand" colour="mark-harvest" on="harvestable" row="foraging"/>
  <mark id="mine" label="Mine" icon="pick" colour="mark-mine" on="harvestable" row="mine"/>
  <mark id="hunt" label="Hunt" icon="bow" colour="mark-hunt" on="huntable" row="hunting"/>
</orders>
```

`on` names a capability the loader knows; hunt is the one kind on `huntable`. `label`, `icon`, and `row` are required; `row` is kept as data for the priorities table, which has no rows yet. The game's config load (`GameConfig.cpp`) refuses a harvestable whose `order` names no mark kind that takes harvestables.

The `harvestable` capability gains a required `order` attribute (`chop`, `harvest`, `mine`) naming its kind; the game's config load fails a harvestable without one, or one naming a kind marks.xml lacks (`GameConfig.cpp`, its one check), and every shipped harvestable is given its kind in the same change. This is the same fact the priorities table needs (which row a harvest falls under), so it's data the work rows read too, not a separate setting. Icons the UI icon set lacks (axe, hand, pick, bow) are added to it.

## The mark store

`libs/sim` holds a colony-wide `MarkRegistry`: target identity to `{kind, placedAt}`.

- Target identity (`ecs::MarkTarget`, a variant in `TargetIdentity.h`) for static things is the `PlaceKey` (`placeKey(point, defNameId)`, a 0.1 m cell and the def), the key memory, claims, and regrowth already use; for a creature, its entity as a `MoverKey` (`MarkRegistry::markCreature`). One map holds both, places first. A creature's mark keeps where it stood when marked in `Mark::position`; where it is now is its `Location`.
- `ecs::MarkSystem` (priority 54) owns the registry. Each update it drops the mark of any thing its loaded chunk's index no longer holds (felled, cleared, removed), and of a creature that no longer exists; the placement executor's removal queue has one reader (the nav mesh), so the system asks the index instead of listening. A harvest that lands on a marked thing (`ActionSystem::takeFromSource`) completes the mark, whichever goal the cut was for; a pooled source (a bush's sticks drawn over several cuts) only once its pool runs dry or it is cleared. A mark on a thing whose chunk is unloaded stays, since an unplaced chunk says nothing of what stands in it. A mark whose goal is gone, or whose goal id now names another goal (ids start over when the goal registry is cleared for a new game), is forgotten.
- Marking a thing again with its own kind changes nothing (the goal, and a cut under way, stay); another kind replaces the mark and its goal.
- The registry keeps how many things of each def are marked (`markedOf`), for the query horizon below.
- Each mark is a goal in `GoalTaskRegistry` (`GoalType::Marked`, owner `GoalOwner::MarkRegistry`, `GoalTask::marked` holding the key and the kind), made and removed with the mark. Goals on a place rather than an entity are not indexed by destination entity, so many marks never collapse into one goal.
- A mark carries `MarkOwner` (only `Player` so far) for the region marks below.
- Waits (`ecs::MarkWait`, read for every mark every 30 updates, and for a new mark the update it is placed): each is the decision's own gate asked of the colony, the tool gate through `toolToCut` (InventoryMass.h, which the decision's cut and the harvest also ask), regrowth through `worldSourceRegrowingUntil`, and the reach verdict through `SourceReachMemo::hasVerdict`; a reading gathers the colony's memories, packs, and verdicts once, and asks each tool type once. `unseen` (no colonist remembers the thing; for a creature, no colonist has seen it, its only wait) sets the goal `NoSource`; `needs_tool` (no colonist holds the tool the cut needs) and `not_ripe` (regrowing) set it `Blocked`; `unreachable` (every colonist who knows it holds a no-route verdict on it) is reported on the mark and leaves the goal `Available`, since each colonist finds his own way.

## Offering and ranking

Work entries in `assets/config/work/orders.xml`, one per kind (`chop_marked`, `harvest_marked`, `mine_marked`), each `goal="marked"` with a `mark=` naming its kind, on `committed_work`. An entry is offered only for marks of its kind. Its source query reads `<from goal="marked"/>` (`CandidateSource::GoalMarked`): the one thing the goal marks, when the colonist remembers it. The chain is the cut alone:

```xml
<chain id="cut_marked">
  <go to="source"/>
  <do action="harvest" claims="use"/>
</chain>
```

The chain grammar has no optional legs, and none is needed: what he carries off goes on as any carried goods do, delivered by `carry_in` (gathering.xml) to a build, craft, or storage root that wants it, and an armful nothing wants is set down before he idles; what he can't carry drops at the source, as the harvest's overflow always has.

The categories are `gathering` (chop, mine) and `food` (harvest), added to categories.xml, since a work entry's category must be one. They are a stopgap until the priorities table lands: the kind's `row` maps onto the table then, and these categories go.

Ranking:

- A `mark` score term (`<MarkBonus><bonus>60</bonus></MarkBonus>` in `priority-tuning.xml`, about 12 m of the distance factor) on every marked work entry (`EvaluatedOption::markBonus`). A rung of its own was rejected, because it would put every mark above every build whatever the distance, and leave the priorities table nothing to trade.
- `cut_for_goal`'s source query gains `<weigh fact="marked" by="300"/>`, so a marked source wins over an unmarked one up to 300 m farther for the same goal. Completing that cut completes the mark. `marked` is an item fact the query evaluator answers from the colony's marks; it widens the search horizon (by the row's weight, 300 m) only for a def with some thing marked.
- Work-priority forbid and priority apply through the row when the table lands. No code is needed here beyond the row mapping.
- Claims: `use` on the target, as `cut_and_carry_in` does. A hunted animal's claim also stops its wander (below).
- Waiting states (no capable colonist, not ripe, unreachable) are reported the way blocked goals already are, and the marker reads them.

## Region marks: clearing through marks

Today a foundation's clear runs on its own path. `ConstructionSystem::isFootprintClear` scans the footprint, `emitClearGoals` keeps one `GoalType::Clear` child whose blockers are served by `clear_site` (clearing.xml, the `clear` action), and `bareSites` removes what's left as building starts. The footprint is scanned every update while the foundation is `Clearing`, and once more as its materials complete (`ConstructionSystem.cpp:177`). Nothing is scanned while it waits in `AwaitingMaterials` or once it's `UnderConstruction`. No plant spread exists yet, and `startRegrowth` only refills a harvested plant's yield, so nothing grows back today. Removed placed entities stay removed across chunk reloads (`removedEntities` is kept on unload).

The rewrite:

- **Owner on a mark.** Each `MarkRegistry` entry carries an owner: the player, or a region (a blueprint entity, later a field, zone, or path). A thing can hold one player mark and any number of region marks, and it draws one badge. One completed job completes every mark on it.
- **Row from the root goal.** A region mark's goal is a child of the blueprint's umbrella Build goal, so its row is picked by root goal kind: Construction > Build > Clear site for a foundation, and Gathering > Clear areas for other regions. This is the same matching the haul rows use (work-priorities.md, Rows). The marked work entries take their category from the root goal when one is set, and from the kind's row otherwise. Region marks get no `MarkBonus` and stay on `committed_work`, as `clear_site` is today.
- **Remove on a mark.** A region's Harvest mark on a non-destructive plant harvests what's ripe, then removes the plant: the work `clear` does today. The `clear` action's removal moves onto the marked harvest chain as a step that only a region mark asks for.
- **Keep-clear scan.** While a foundation is `Clearing` or `AwaitingMaterials`, `ConstructionSystem` keeps its region marks matched to what `isFootprintClear` finds. It adds marks for what has arrived, reachers over the edge included, and drops marks for what has gone. The scan is the same chunk `queryBox` the `Clearing` phase already runs every update, so extending it to `AwaitingMaterials` costs one query per waiting site per update. If that shows in a profile, it can run on arrival events (placement, spawn, set-down inside a blueprint's box) instead. An arrival during `AwaitingMaterials` holds the material goals as `Blocked` until its marks are done, rather than sending the site back to `Clearing`.
- **The footprint is clear** when the region has no outstanding marks and no chunk under it is unplaced. This replaces the Clear goal's blockers list.
- **Building starts.** `bareSites` stays as it is, and also drops the region's marks. Keep-clear ends with the `UnderConstruction` phase.
- **Cuts and removal.** A footprint edited by Modify rescans and drops marks outside the new outline. A blueprint removed (`resetBlueprintGoals`) drops all its marks.
- **Deleted in the same change:** `clear_site` (clearing.xml), `GoalType::Clear`, `emitClearGoals`, the `blocker` query source, and the `clear` action once its removal step has moved. `ConstructionClearing.test.cpp` is rewritten against marks, keeping every test's intent: the reacher over an edge, the unknown blocker, the tool a tree names, the nearest-trip order, a clearer letting go of a cancelled site, and the bare at build start.
- **A built floor blocks spread.** When wild plant spread is built, it refuses to place a plant on a foundation past `Clearing`/`AwaitingMaterials` (half-built or built). This is a requirement on the spread work, recorded here and in wild-plant-spread.md.

## Cancel

Removing a mark ends its goal; a colonist whose task's root goal ends drops it through the existing goal-retired path (task-claims.md). The harvest action can't be interrupted by other work, but the marked entries carry `stopsWhenWithdrawn="true"` (queries-and-chains.md), so a cut whose root goal is gone stops at once. The decision reads the attribute, never the goal type; builds and teardowns leave it out, and started work there finishes. Harvest has no saved progress, so a part-done chop is lost.

## Player input

- **Selection panel**: `adaptWorldEntity` gains the order button for the def's kind, toggling to `Cancel <kind>`. Built: `world/orders/MarkOrder` decides the button from the kind and the mark on the thing (none for a region's mark, and none once the thing no longer stands, found again with the selection's own `resolveWorldEntity`), and what a press does (`markPress`, `toggleMarkOn`); "Cancel" names the kind of the mark on the thing. The game scene answers `MarkOrderCallbacks` for the panel. A new `AnimalSelection` variant makes wild animals selectable (hit-tested by their silhouette, like colonists).
- **Order tools**: an `OrderTool` in `apps/world-sim/scenes/game/world/orders/` owns the active kind (or Cancel). It routes through `WorldPointer`'s press/click/release split like the Rectangle drawing tool, but with no snapping. Ctrl at release picks unmark. The query is the placement index's `queryRect` plus the ECS animals, filtered by the kind's `on`, by the player's visibility, and by anchor-inside-rect. The preview draws prospective markers and a count label through the same marker renderer. The Orders dropdown in `GameplayBar` replaces its placeholders.
- **Dev API**: `/api/dev/mark?kind=chop&at=x,y` (the nearest thing of the kind within 2 m; for `kind=hunt`, the nearest wild animal where it stands now) or `&box=x0,y0;x1,y1` (every one in the box, two dev coordinates), `&clear=1` to unmark the same way (`kind` optional), or every mark with neither `at` nor `box`. `/api/state?what=marks` lists each mark's kind, def, position (a creature's where it is now, with its `entity`), placedAt, state (`ready`, `unseen`, `needs_tool`, `not_ripe`, `unreachable`), and goal.

## Drawing marks

**Generic badge**: `world/orders/MarkMarkers`, the `BlockedMarkers` pattern: screen-constant Primitives badges drawn after the entities, positioned above the thing's top (the silhouette's highest point), following an animal's interpolated position. A plate in the kind's colour with the icon on it at full strength, so the kind reads at play zoom; a waiting mark draws a dark plate with the kind's colour in its rim and icon. Hover text comes from the mark's wait (`markWaitReason`: "Needs: Axe", the tool type as the data names it, "Not ripe", "Can't reach", "Not seen"), drawn beside the badge on a plate while the pointer is over it, and worked out only for the badge under the pointer. Built for placed things: the top is the silhouette's highest point as the thing is drawn, kept per mark with the template and scale it was read from, and read again when the placed chunks change. A kind's `colour` names a theme colour token (`mark-chop`, from `--mark-chop` in the prototype's tokens.css), and the game's config load refuses a kind whose icon or colour the theme lacks.

**Asset's own mark**:

- **SVG**: a group whose id is `mark-<kind>` is cut out of the normal tessellation and added in the marked one. The parser records which kinds a def has.
- **Lua**: the generator gets a `mark` global (`nil` or the kind) and may change anything. The def's generator declares that it draws marks with `<marks>chop</marks>` so the registry knows which templates to build.
- **Template key** gains the mark kind: (def, traits, detail level, mark). Marked templates tessellate on first use and are cached like any other.
- **Swapping**: an instanced thing (tall trees) swaps its `templateId`. A baked one (bushes, rocks) rebakes its sub-chunk through `rebakeEditedSubChunks`. A bulk drag marks many at once, so the rebakes are batched to one per touched sub-chunk per frame. Perf: measure a 200-tree drag against main when the machine is idle; the rebake already runs on felling, so the cost is of that kind.
- **Handover to the badge**: when the thing's on-screen height falls below a threshold (tuning, 24 logical px to start), the badge draws even for a def with its own mark. The marked template stays drawn at every zoom, so nothing pops.
- **Asset manager**: the detail pane shows each mark the def draws beside its normal preview, and validation warns on a `mark-*` id that names no kind.

## Animals and hunting

- One wild species: an asset (SVG, motion clip), a creature def with `huntable` (`yield="Carcass"`, mass, `durability`), and placement by biome. Behaviour reuses the mover and nav paths colonists use: a data-driven wander and graze chain, no needs model beyond what wander needs. Not a colony member, no memory or mood.
  - Built (WOR-1474): the Red Deer (`assets/world/creatures/RedDeer/`, `<creature mood="false" walkSpeed sightRadius>`) includes `herbivore/grazing`, an idle chain that walks to a spot a few metres around and grazes there a while, through the same decision, route, and action loops as a colonist. `ecs::WildAnimals::spawn` gives a deer what those loops read: a sight radius for its routes, but no colonist Mood, Thoughts, or colony membership. A deer decides every few seconds, not every half second. Placement is `<herd biome chance fewest most>` rows on the creature: when a chunk is first placed in a session, it rolls once per creature per 128 m square (`ecs::herdsInChunk`, seeded from the world seed, the chunk, and the creature name). A deer holds no ground and meshes none (no anchor, no mesh limit): it walks only on ground the colonists' limits hold, waits elsewhere, and is never sent to the colony origin when stranded. `/api/state?what=animals` reads them and `/api/dev/spawn?def=RedDeer` spawns them.
- `huntable` capability and a `hunt` action: work over time scaled by the Hunting row's skill. The hunter's chain re-paths to the animal's current position while approaching (the target is a mover). While a hunter holds the `use` claim and is within reach, the animal's wander is held. On completion the animal entity is removed and its yield is dropped where it fell through the drop-resource callback, as a loose `ResourceStack` pile.
  - Built (WOR-1475): the Red Deer has `<huntable yield="Carcass" durability="200"/>` (`assets::HuntableCapability`), 20 game minutes untrained. `hunt_marked` (work/orders.xml) is `<go to="source"/>` then `<do action="hunt" claims="use">` with `<ends on="target_gone"/>`, so a deer gone mid-kill ends it with nothing dropped. The source is the marked creature as a mover candidate (`considerMarked` in the query evaluator): only one the colonist saw within `RecentSighting` (memory.xml), at the place he last saw it. The go step follows it from there only while he has it in sight (`ActionSystem::sightedAt`: a sighting within `InSight`, the same file; otherwise he walks to where he last saw it), and the kill starts only beside the creature, so arriving where it was and finding it gone refuses the chain and, the creature being out of sight, forgets his sighting of it (`Memory::forgetDynamicEntity`): he takes the hunt up again only once he sees it. Every chain whose target is a creature other than a colony member follows it this way; a colony member is followed where he stands. A route's no-known-way verdict on a creature is under its own key (`creatureVerdictKey`, `verdictKeyOf` in TargetIdentity.h) and stores where the creature stood (`SourceReachMemo::recordCreatureVerdict`), so it holds as the creature shifts about and is forgotten once it is `kCreatureMovedMeters` (5 m) from there (`forgetMovedCreatures`, each decision): the hunt option is NoSource for that colonist meanwhile, and the mark reads `unreachable` once every colonist who knows the creature holds one.
  - The `hunt` action (actions/hunting.xml, `on="huntable" workFrom="durability" skill="Hunting" holds="target"`, uninterruptable but stopped by `stopsWhenWithdrawn`) has one `<kill/>` row, the action primitive: `ActionSystem::buildKill` times it from the creature's durability, and `applyKill` drops the yield where the creature stands, completes the mark, and destroys the creature once the action update is over (the update's views walk swap-removing pools), forgetting it in every memory. `holds="target"` is generic: an action with it records the creature it is done to as `Action::heldTarget`, the ActionSystem lists each one as it runs its chains, and `AIDecisionSystem` asks `ActionSystem::isHeld` for each creature before it decides; a held one drops its task and route (`standStill`) and starts nothing until the holder's action is over. The game's config load refuses a huntable whose yield is no item.
- Carcass is an ordinary item with mass, hauled by storage like any item.
  - Built (WOR-1475): `assets/world/misc/Carcass/`, category Food (eaten only once butchering exists), 30 kg, two hands, a stack of one, so one carcass is one trip and one storage slot.

## Testing

- Unit: mark registry lifecycle (mark, replace, removal drops it, player and region marks on one thing done by one job), a region's chop falls under Clear site and a player's under Fell trees, keep-clear (a plant spawned on a site waiting for materials is marked and holds the materials; marks drop at build start and on a cut), ranking (a marked tree beats an unmarked one for a wood goal up to 300 m farther; the mark bonus reaches the marked option through the decision), forbid removes marked work for that colonist, cancel ends the task, hunt kills and spawns a carcass.
- Scenario `docs/testing/scenarios/37-colony-orders.md`: draw a foundation over trees and see their badges clear as they fall; chop a single tree from the panel; drag-chop a grove and see badges; Ctrl-drag unmarks half; Cancel tool clears a mark; a storage container calling for wood takes marked trees first; the asset-drawn sign shows up close and the badge far out; mine a rock; harvest a bush; hunt an animal and see the carcass hauled.
- Perf: the bulk-mark rebake, as above. Everything else is a few badges a frame.
