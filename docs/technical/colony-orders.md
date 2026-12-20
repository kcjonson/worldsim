# Colony orders, technical

Status: In progress (2026-12-19). The sim side (order kinds, the mark store, marked work, ranking, cancel, region marks for a foundation's ground, the dev API) is built, and so are the selection panel's single order, the generic badge, and the asset-drawn marks; the order tools and hunting are not. Player-facing spec: [Colony orders](../design/game-systems/world/colony-orders.md).

How marks are stored, offered as work, ranked, drawn, and authored. Paths are as of main at 0f93db778.

## What exists today

- `ecs::PlayerOrder` (`libs/sim/ecs/components/PlayerOrder.h`) is a per-colonist direct order on the `player_order` rung, issued by `AIDecisionSystem::issueOrder` (`ChainOptions.cpp`). Only `relieve_here` ships, only `/api/dev/order` issues it. Marks don't use it, and it is unchanged.
- Colony work is data: work entries in `assets/config/work/*.xml` offered once per available goal from `GoalTaskRegistry`. `cut_for_goal` (gathering.xml) fells trees and breaks rocks through the `harvest` action, and so do the marked entries (orders.xml), a foundation's clear included.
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
</orders>
```

`on` names a capability the loader knows, so hunt (`on="huntable"`) joins with the huntable capability and its action; until then it is a comment in the file. `label`, `icon`, and `row` are required; `row` is kept as data for the priorities table, which has no rows yet. The game's config load (`GameConfig.cpp`) refuses a harvestable whose `order` names no mark kind that takes harvestables.

The `harvestable` capability gains a required `order` attribute (`chop`, `harvest`, `mine`) naming its kind; the game's config load fails a harvestable without one, or one naming a kind marks.xml lacks (`GameConfig.cpp`, its one check), and every shipped harvestable is given its kind in the same change. This is the same fact the priorities table needs (which row a harvest falls under), so it's data the work rows read too, not a separate setting. Icons the UI icon set lacks (axe, hand, pick, bow) are added to it.

## The mark store

`libs/sim` holds a colony-wide `MarkRegistry`: target identity to `{kind, placedAt}`.

- Target identity for static things is the `PlaceKey` (`placeKey(point, defNameId)`, a 0.1 m cell and the def), the key memory, claims, and regrowth already use; for animals, the ECS entity (not built).
- `ecs::MarkSystem` (priority 54) owns the registry. Each update it drops the mark of any thing its loaded chunk's index no longer holds (felled, cleared, removed); the placement executor's removal queue has one reader (the nav mesh), so the system asks the index instead of listening. A harvest that lands on a marked thing (`ActionSystem::takeFromSource`) completes the mark, whichever goal the cut was for; a pooled source (a bush's sticks drawn over several cuts) only once its pool runs dry or it is cleared. A mark on a thing whose chunk is unloaded stays, since an unplaced chunk says nothing of what stands in it. A mark whose goal is gone, or whose goal id now names another goal (ids start over when the goal registry is cleared for a new game), is forgotten.
- Marking a thing again with its own kind changes nothing (the goal, and a cut under way, stay); another kind replaces the mark and its goal.
- The registry keeps how many things of each def are marked (`markedOf`), for the query horizon below.
- Each mark is a goal in `GoalTaskRegistry` (`GoalType::Marked`, owner `GoalOwner::MarkRegistry`, `GoalTask::marked` holding the key and the kind), made and removed with the mark. Goals on a place rather than an entity are not indexed by destination entity, so many marks never collapse into one goal.
- A mark's `owner()` is `Region` while any region holds it, else `Player` (Region marks, below). The selection panel offers a cancel and a press takes a mark off only for a `Player` mark; a mark a region holds, the player's too, has neither.
- Waits (`ecs::MarkWait`, read for every mark every 30 updates, and for a new mark the update it is placed): each is the decision's own gate asked of the colony, the tool gate through `toolToCut` (InventoryMass.h, which the decision's cut and the harvest also ask), regrowth through `worldSourceRegrowingUntil`, and the reach verdict through `SourceReachMemo::hasVerdict`; a reading gathers the colony's memories, packs, and verdicts once, and asks each tool type once. `unseen` (no colonist remembers the thing) sets the goal `NoSource`; `needs_tool` (no colonist holds the tool the cut needs) and `not_ripe` (regrowing) set it `Blocked`; `unreachable` (every colonist who knows it holds a no-route verdict on it) is reported on the mark and leaves the goal `Available`, since each colonist finds his own way.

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

A foundation clears its footprint by marking what stands on it. The region is the blueprint entity, and its marks are ordinary `MarkRegistry` marks with an owner.

- **Owner on a mark.** A `Mark` is the player's (`byPlayer`), one or more regions' (`regions`, sorted by entity), or both. `owner()` reads `Region` while any region holds it. One mark per thing, keyed as before: a region marks a thing with the kind its harvestable's `order` names (`MarkSystem::regionKindOf`), and a region that joins a mark the player placed keeps the player's kind. The mark's goal keeps its id whoever owns it: a change of lead region, or a region joining or leaving a player's mark, moves the goal under its new parent in place (`GoalTaskRegistry::reparentGoal`), so a cut under way carries on. A region joining reads the mark's wait again. A harvest that removes the thing (`MarkSystem::harvested`, `MarkRegistry::settle`) takes the mark off for every owner; one that leaves it standing to regrow takes off only the player's, and the region's stays until the thing is cleared.
- **Row from the root goal.** The goal of a region's mark is a `Marked` goal parented to the first region's umbrella Build goal, so the marked entries pick their texts and their category by the root's kind: a `<text root="build" category="construction" .../>` row on each (orders.xml), read into `WorkChains::categories` and set on `EvaluatedOption::category`. The work reads "Clearing {source} from build site" on Construction's row. Only a mark no region holds takes the `MarkBonus` (`MarkedThing::region` unset); a region's mark, the player's too, stays on `committed_work`. The marked entries name no `skill`, so the skill comes from the cut (`Harvesting`): a site clear scores with Harvesting, where `clear_site` scored with Farming.
- **Remove on a mark.** The cut for a region's mark (`MarkedThing::region` set on the goal) sets `TakeSource::clears`: the thing is removed whatever it gives, ripe or regrowing, its whole pool drawn, and what can't be carried drops just outside the region's footprint (`ChainRunnerActions.cpp`). The query passes over a regrowing thing unless the goal clears it (`QueryGoal::markedClears`). The `clear` action and `<take clears>` are gone.
- **Keep-clear scan.** While a foundation is `Clearing` or `AwaitingMaterials`, every construction pass (every 30 updates) runs `scanSite`, the chunk `queryBox` plus the spawned harvestables (gathered again only when an entity with an `Appearance` was added or any entity destroyed), reachers over the edge included, and hands what it found to `MarkRegistry::keepRegion`: new things are marked, things gone are let go, and every mark's goal follows the umbrella and the footprint when either moves (a pass with no change touches no goal). MarkSystem never drops a region's mark as gone; the region's own scan does that, which also covers a spawned plant, which is an entity and not in the placement index. An arrival during `AwaitingMaterials` holds the site's material Harvest goals `Blocked` (`ConstructionDecision::materialsHeld`, `holdMaterialGoals`) without going back to `Clearing`; they reopen once the ground is clear.
- **The footprint is clear** when the scan finds nothing harvestable on it and no chunk under it is unplaced, which after the scan is the same as the region holding no marks.
- **Building starts.** As the site enters `UnderConstruction`, `dropSiteMarks` lets the region's marks go and `bareSites` removes what's left, moving items and packaged things off. Keep-clear ends there.
- **Cuts and removal.** A footprint edited by Modify is rescanned at once (`followReshapedFoundation`), so marks outside the new outline go. A blueprint removed (`resetBlueprintGoals`, `decideDeconstruct`, a cancel) drops all its marks. A colonist whose task's own goal goes, on an entry with `stopsWhenWithdrawn`, stops at once, as he does when its root goal goes.
- **Player tools skip them.** `MarkRegistry::unmark` and `unmarkAll` take off only the player's marks; a region's mark stays until its region lets it go. The dev API's `/api/dev/mark` clear-all is `unmarkAll`, and its listing names each mark's `player` flag and `regions`.
- **Deleted:** `clear_site` (clearing.xml), `GoalType::Clear`, `emitClearGoals`, the `<from goal="blockers"/>` source, `FootprintBounds::reachers` and `blockedBy`, and the `clear` action. The global task list (`GlobalTaskAdapter`) no longer has a Clear row; a site's marks show as marked work. A Gathering > Clear areas row is a follow-up for when regions other than foundations exist.
- **A built floor blocks spread.** When wild plant spread is built, it refuses to place a plant on a foundation past `Clearing`/`AwaitingMaterials` (half-built or built). This is a requirement on the spread work, recorded here and in wild-plant-spread.md; spread before then lands on the footprint and the keep-clear scan marks it.

## Cancel

Removing a mark ends its goal; a colonist whose task's root goal ends drops it through the existing goal-retired path (task-claims.md). The harvest action can't be interrupted by other work, but the marked entries carry `stopsWhenWithdrawn="true"` (queries-and-chains.md), so a cut whose own goal or root goal is gone stops at once. The decision reads the attribute, never the goal type; builds and teardowns leave it out, and started work there finishes. Harvest has no saved progress, so a part-done chop is lost.

## Player input

- **Selection panel**: `adaptWorldEntity` gains the order button for the def's kind, toggling to `Cancel <kind>`. Built: `world/orders/MarkOrder` decides the button from the kind and the mark on the thing (none for a region's mark, and none once the thing no longer stands, found again with the selection's own `resolveWorldEntity`), and what a press does (`markPress`, `toggleMarkOn`); "Cancel" names the kind of the mark on the thing. The game scene answers `MarkOrderCallbacks` for the panel. A new `AnimalSelection` variant makes wild animals selectable (hit-tested by their silhouette, like colonists).
- **Order tools**: an `OrderTool` in `apps/world-sim/scenes/game/world/orders/` owns the active kind (or Cancel). It routes through `WorldPointer`'s press/click/release split like the Rectangle drawing tool, but with no snapping. Ctrl at release picks unmark. The query is the placement index's `queryRect` plus the ECS animals, filtered by the kind's `on`, by the player's visibility, and by anchor-inside-rect. The preview draws prospective markers and a count label through the same marker renderer. The Orders dropdown in `GameplayBar` replaces its placeholders.
- **Dev API**: `/api/dev/mark?kind=chop&at=x,y` (the nearest thing of the kind within 2 m) or `&box=x0,y0;x1,y1` (every one in the box, two dev coordinates), `&clear=1` to unmark the same way (`kind` optional), or every mark with neither `at` nor `box`. `/api/state?what=marks` lists each mark's kind, def, position, placedAt, state (`ready`, `unseen`, `needs_tool`, `not_ripe`, `unreachable`), and goal.

## Drawing marks

**Generic badge**: `world/orders/MarkMarkers`, the `BlockedMarkers` pattern: screen-constant Primitives badges drawn after the entities, positioned above the thing's top (the silhouette's highest point), following an animal's interpolated position. A plate in the kind's colour with the icon on it at full strength, so the kind reads at play zoom; a waiting mark draws a dark plate with the kind's colour in its rim and icon. Hover text comes from the mark's wait (`markWaitReason`: "Needs: Axe", the tool type as the data names it, "Not ripe", "Can't reach", "Not seen"), drawn beside the badge on a plate while the pointer is over it, and worked out only for the badge under the pointer. Built for placed things: the top is the silhouette's highest point as the thing is drawn, kept per mark with the template and scale it was read from, and read again when the placed chunks change. A kind's `colour` names a theme colour token (`mark-chop`, from `--mark-chop` in the prototype's tokens.css), and the game's config load refuses a kind whose icon or colour the theme lacks.

**Asset's own mark**:

- **SVG**: a group whose id is `mark-<kind>` is cut out of the normal tessellation and added in the marked one. The parser records which kinds a def has.
- **Lua**: the generator gets a `mark` global (`nil` or the kind) and may change anything. The def's generator declares that it draws marks with `<marks>chop</marks>` so the registry knows which templates to build.
- **Template key** gains the mark kind: (def, traits, detail level, mark). Marked templates tessellate on first use and are cached like any other.
- **Swapping**: an instanced thing (tall trees) swaps its `templateId`. A baked one (bushes, rocks) rebakes its sub-chunk through `rebakeEditedSubChunks`. A bulk drag marks many at once, so the rebakes are batched to one per touched sub-chunk per frame. Perf: measure a 200-tree drag against main when the machine is idle; the rebake already runs on felling, so the cost is of that kind.
- **Handover to the badge**: when the thing's on-screen height falls below a threshold (tuning, 24 logical px to start), the badge draws even for a def with its own mark. The marked template stays drawn at every zoom, so nothing pops.
- **Asset manager**: the detail pane shows each mark the def draws beside its normal preview, and validation warns on a `mark-*` id that names no kind.

Built (WOR-1473):

- `AssetDefinition::marks` lists the kinds a def draws, from `<generator><marks>` or the SVG's `mark-<kind>` groups (`assets/AssetMarks.h`, `svgMarks`). `AssetRegistry::templateId(def, traits, mark)` keys on the mark only when the def draws it, so every other def keeps one template however it is marked. `buildTemplate` drops another kind's SVG shapes by their group id (NanoSVG gives a shape with no id its group's), and `GenerationContext::mark` reaches Lua as the `mark` global.
- `ecs::MarkRegistry` queues a change per mark placed, replaced, or dropped, whoever owns it: a thing is drawn marked while the player or any region marks it, and owners joining or leaving a mark that stays draw nothing new; `MarkSystem::drawMarks` (called by the game each frame before the entities draw, so a paused game shows a mark at once, and again at the top of its update) hands them to `PlacementExecutor::setMark`. The executor keeps the drawn marks per chunk, so a chunk placed again draws them (`drawMarkedEntities`), and a stale async result is reconciled when it is stored.
- A tall thing swaps its `templateId` in the index (`SpatialIndex::setTemplateId`, which bumps the index version the depth gather caches on). A baked one counts an edit on its sub-chunk in `staticEdits()` (renamed from `staticRemovals()`, since removals and marks both count), and `BakedChunkRenderer` rebakes a sub-chunk whose count moved, once a frame however many changed.
- **Badge query**: `assets::ownMarkReads(def, kind, screenHeight)` (`assets/AssetMarks.h`) answers whether the asset's own mark stands in for the badge: the def draws that kind and the thing is at least `kOwnMarkMinScreenHeight` (24) logical px tall on screen (its template's world height in meters times the camera's zoom). `MarkMarkers` asks it through `markBadgeShows`, with the thing's height from the bounds of its silhouette as drawn (kept with its top), and skips the badge while it is true. A waiting mark whose badge is skipped still reads why: the pointer anywhere over the thing's drawn bounds shows the reason where the badge would be.
- The registry's load checks the marks (`AssetRegistry::checkMarks`), so the game and the asset manager report the same: a kind marks.xml lacks (the kinds read by `readMarkKindIds`), an element inside a mark group with an id of its own, `<marks>` on a ground tile, groundcover, an animated asset, or a parts item (an error), and a mark group in their art (a warning, since it is drawn always).
- The background prewarm the game starts at its first frame (`prewarmSilhouettes`) builds each mark-drawing def's marked variants, and their silhouettes, after every unmarked one, so a first mark builds no Lua on the game thread and the load is no longer.
- Oak (`Flora_TreeOak`, `@shared/deciduous.lua`) draws a chop mark (`lib.marks.chopSign`), a tilted plank nailed to the trunk with a red slash, centred on the bare trunk between the root flare and the crown's lower edge as the 3/4 view shows it. The Oak is a Lua tree, so its mark is Lua; an SVG def's mark is a `mark-chop` group. The sign is drawn last and takes nothing from the RNG, so the marked oak is the same tree.

## Animals and hunting

- One wild species: an asset (SVG, motion clip), a creature def with `huntable` (`yield="Carcass"`, mass, `durability`), and placement by biome. Behaviour reuses the mover and nav paths colonists use: a data-driven wander and graze chain, no needs model beyond what wander needs. Not a colony member, no memory or mood.
  - Built (WOR-1474): the Red Deer (`assets/world/creatures/RedDeer/`, `<creature mood="false" walkSpeed sightRadius>`) includes `herbivore/grazing`, an idle chain that walks to a spot a few metres around and grazes there a while, through the same decision, route, and action loops as a colonist. `ecs::WildAnimals::spawn` gives a deer what those loops read: a sight radius for its routes, but no colonist Mood, Thoughts, or colony membership. A deer decides every few seconds, not every half second. Placement is `<herd biome chance fewest most>` rows on the creature: when a chunk is first placed in a session, it rolls once per creature per 128 m square (`ecs::herdsInChunk`, seeded from the world seed, the chunk, and the creature name). A deer holds no ground and meshes none (no anchor, no mesh limit): it walks only on ground the colonists' limits hold, waits elsewhere, and is never sent to the colony origin when stranded. `/api/state?what=animals` reads them and `/api/dev/spawn?def=RedDeer` spawns them.
- `huntable` capability and a `hunt` action: work over time scaled by the Hunting row's skill. The hunter's chain re-paths to the animal's current position while approaching (the target is a mover). While a hunter holds the `use` claim and is within reach, the animal's wander is held. On completion the animal entity is removed and a `Carcass` item spawns through `EntityFactory`.
- Carcass is an ordinary item with mass, hauled by storage like any item.

## Testing

- Unit: mark registry lifecycle (mark, replace, removal drops it, player and region marks on one thing done by one job), a region's chop falls under Clear site and a player's under Fell trees, keep-clear (a plant spawned on a site waiting for materials is marked and holds the materials; marks drop at build start and on a cut), ranking (a marked tree beats an unmarked one for a wood goal up to 300 m farther; the mark bonus reaches the marked option through the decision), forbid removes marked work for that colonist, cancel ends the task, hunt kills and spawns a carcass.
- Scenario `docs/testing/scenarios/37-colony-orders.md`: draw a foundation over trees and see their badges clear as they fall; chop a single tree from the panel; drag-chop a grove and see badges; Ctrl-drag unmarks half; Cancel tool clears a mark; a storage container calling for wood takes marked trees first; the asset-drawn sign shows up close and the badge far out; mine a rock; harvest a bush; hunt an animal and see the carcass hauled.
- Perf: the bulk-mark rebake, as above. Everything else is a few badges a frame.
