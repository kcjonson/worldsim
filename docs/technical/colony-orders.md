# Colony orders, technical

Status: Design (2026-12-19). Player-facing spec: [Colony orders](../design/game-systems/world/colony-orders.md).

How marks are stored, offered as work, ranked, drawn, and authored. Paths are as of main at 0f93db778.

## What exists today

- `ecs::PlayerOrder` (`libs/sim/ecs/components/PlayerOrder.h`) is a per-colonist direct order on the `player_order` rung, issued by `AIDecisionSystem::issueOrder` (`ChainOptions.cpp`). Only `relieve_here` ships, only `/api/dev/order` issues it. Marks don't use it, and it is unchanged.
- Colony work is data: work entries in `assets/config/work/*.xml` offered once per available goal from `GoalTaskRegistry`. `cut_for_goal` (gathering.xml) and `clear_site` (clearing.xml) already fell trees and break rocks through the `harvest` and `clear` actions.
- Rocks (Granite, Basalt, Sandstone and the rest) are `harvestable` with `SmallStone` yield and `destructive="true"`. Trees are harvestable with `requiresTool`. No animal species exists; `assets/world/creatures/` holds only Human.
- Selection is single-pick (`SelectionSystem`), `WorldEntitySelection` is `{defName, point}`, and movers that aren't colony members are skipped.
- Per-entity screen badges: `world/placement/BlockedMarkers` and `world/mood/EpisodeMarkers`, drawn after entities in `GameScene`. That's the pattern for the generic marker.
- Asset templates are keyed by (def, `TreeTraits`, detail level) and never change for a live placed entity. Short flora is baked per chunk (`BakedChunkRenderer`, with `rebakeEditedSubChunks`), tall occluders are instanced (`InstancedEntityRenderer`). Static flora gets no part transforms, so the `<motion>` part path can't hide a layer.

## Order kinds as data

`assets/config/orders/marks.xml` declares each kind:

```xml
<mark id="chop" label="Chop" verb="Chopping {source}" icon="axe" colour="mark.chop"
      on="harvestable" action="harvest" row="fell_trees"/>
<mark id="harvest" label="Harvest" icon="hand" on="harvestable" action="harvest" row="foraging"/>
<mark id="mine" label="Mine" icon="pick" on="harvestable" action="harvest" row="mine"/>
<mark id="hunt" label="Hunt" icon="bow" on="huntable" action="hunt" row="hunting"/>
```

The `harvestable` capability gains a required `order` attribute (`chop`, `harvest`, `mine`) naming its kind; load validation fails a harvestable without one, and every shipped harvestable is given its kind in the same change. This is the same fact the priorities table needs (which row a harvest falls under), so it's data the work rows read too, not a separate setting. Icons the UI icon set lacks (axe, hand, pick, bow) are added to it.

## The mark store

`libs/sim` holds a colony-wide `MarkRegistry`: target identity to `{kind, placedAt}`.

- Target identity for static things is the placement index's own identity for a placed entity (the one removal and regrowth already key on), resolved through the same path `resolveWorldEntity` uses; for animals, the ECS entity.
- The registry listens for removal (felled, cleared, regrown-into-a-new-entity, despawned) and drops the mark. It never holds a mark on a thing that's gone.
- Each mark is a goal in `GoalTaskRegistry` (`GoalType::Marked`), so it shows in the Tasks panel and the priorities table's counts the way any goal does.

## Offering and ranking

New work entries in `assets/config/work/orders.xml`, one per kind (`chop_marked`, `harvest_marked`, `mine_marked`, `hunt_marked`), each on `committed_work`, its category the kind's row, and a chain:

```xml
<chain id="cut_marked_and_carry_in">
  <go to="source"/>
  <do action="harvest" claims="use"/>
  <go to="destination" optional="true"/>
  <do action="deposit" claims="inbound in_flight" amount="carried" optional="true"/>
</chain>
```

The destination is any goal (build, craft, storage) that wants the yield, picked as `cut_for_goal` picks one; with none, the yield drops as a pile at the source, as a clear does. Whether the chain grammar has `optional` legs or needs two chains (with and without a destination) is settled in implementation against queries-and-chains.md.

Ranking:

- A `mark` score term (`<MarkBonus>` in `priority-tuning.xml`, default 60, one priority step) on every marked work entry. A rung of its own was rejected, because it would put every mark above every build whatever the distance, and leave the priorities table nothing to trade.
- `cut_for_goal`'s source query gains `<weigh fact="marked" by="..."/>` large enough (default 300, the whole distance range) that a marked source wins over any unmarked one for the same goal. Completing that cut completes the mark.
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

Removing a mark ends its goal; a colonist whose task's root goal ends drops it through the existing goal-retired path (task-claims.md). Harvest has no saved progress, so a part-done chop is lost.

## Player input

- **Selection panel**: `adaptWorldEntity` gains the order button for the def's kind, toggling to `Cancel <kind>`. A new `AnimalSelection` variant makes wild animals selectable (hit-tested by their silhouette, like colonists).
- **Order tools**: an `OrderTool` in `apps/world-sim/scenes/game/world/orders/` owns the active kind (or Cancel). It routes through `WorldPointer`'s press/click/release split like the Rectangle drawing tool, but with no snapping. Ctrl at release picks unmark. The query is the placement index's `queryRect` plus the ECS animals, filtered by the kind's `on`, by the player's visibility, and by anchor-inside-rect. The preview draws prospective markers and a count label through the same marker renderer. The Orders dropdown in `GameplayBar` replaces its placeholders.
- **Dev API**: `/api/dev/mark?kind=chop&at=x,y` or `&box=x0,y0,x1,y1`, `&clear=1` to unmark; `/api/state?what=marks` lists them with their state.

## Drawing marks

**Generic badge**: `world/orders/MarkMarkers`, the `BlockedMarkers` pattern: screen-constant Primitives badges drawn after the entities, positioned above the thing's top (the silhouette's highest point), following an animal's interpolated position. Icon and colour come from the kind. Dimmed for a waiting mark. Hover text comes from the goal's blocked reason.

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
- `huntable` capability and a `hunt` action: work over time scaled by the Hunting row's skill. The hunter's chain re-paths to the animal's current position while approaching (the target is a mover). While a hunter holds the `use` claim and is within reach, the animal's wander is held. On completion the animal entity is removed and a `Carcass` item spawns through `EntityFactory`.
- Carcass is an ordinary item with mass, hauled by storage like any item.

## Testing

- Unit: mark registry lifecycle (mark, replace, removal drops it, player and region marks on one thing done by one job), a region's chop falls under Clear site and a player's under Fell trees, keep-clear (a plant spawned on a site waiting for materials is marked and holds the materials; marks drop at build start and on a cut), ranking (a marked tree beats an unmarked one for a wood goal at any distance; mark bonus versus a build at equal and unequal distance), forbid removes marked work for that colonist, cancel ends the task, hunt kills and spawns a carcass.
- Scenario `docs/testing/scenarios/36-colony-orders.md`: draw a foundation over trees and see their badges clear as they fall; chop a single tree from the panel; drag-chop a grove and see badges; Ctrl-drag unmarks half; Cancel tool clears a mark; a storage container calling for wood takes marked trees first; the asset-drawn sign shows up close and the badge far out; mine a rock; harvest a bush; hunt an animal and see the carcass hauled.
- Perf: the bulk-mark rebake, as above. Everything else is a few badges a frame.
