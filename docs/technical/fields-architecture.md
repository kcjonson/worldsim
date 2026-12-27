# Fields: drawing and clearing

**Status:** proposed, not built.
**Created:** 2026-12-27

The player draws a field, and colonists clear it. This is the first of four steps toward the first farm ([Farming, The first build](../design/game-systems/world/farming.md#the-first-build)). Step 2 gives each spot of ground a state that is remembered (cleared, tilled, sown) and cuts work into strips, step 3 adds air temperature, and step 4 the crop. They appear here only where they attach ([What the next steps attach to](#what-the-next-steps-attach-to)).

What the player sees is specified in [Drawing system](../design/game-systems/world/drawing-system.md), [Area clearing](../design/game-systems/world/area-clearing.md), and [Farming, Fields](../design/game-systems/world/farming.md#fields). This document says how it is built. The code it describes was read at commit b3b2d4544.

## Scope

In: Rectangle, Freeform, and Modify for fields; the shape and ground rules; row direction; the Zones menu entry; the panel with name, area, clearing progress, Row direction, Modify, and Remove field; the counts of what a field will clear; clearing released by position; keeping cleared ground clear.

Paint is its own item directly after this step. Not in this step: the crop picker, suitability overlays, Split and Merge, seed, predicted harvest, the scheduler, pausing, and priority.

## What exists

| Part | Today |
|---|---|
| Drawing | `DrawingSystem` (`apps/world-sim/scenes/game/world/construction/`) owns the `ConstructionWorld`, the tool states, the gestures, and every tool's commit. `ToolKind` names the foundation in three of its five values |
| Snapping | `SnapEngine` (`libs/sim/construction/`) takes a `ConstructionWorld` in its constructor. The polygon tools read foundations out of it; the wall and opening tools read walls too |
| Shape rules | `ConstructionValidator` mixes rules any polygon has (points, crossing itself, least area, how a Modify chain attaches) with a foundation's own (corner angles, clearances, materials, structure reach) |
| Clearing | `ConstructionSystem` scans each foundation's whole footprint every 30 updates (`scanSite`), marks what it finds (`markSite`), and waits until all of it is clear |
| Marks | `MarkRegistry::keepRegion` takes any region: an owner entity, a root goal, an outline, and the things on it |
| Zones menu | Three disabled placeholders in `ui/views/GameplayBar.cpp` |
| Ground | Only a nav, terrain, and seen-ground check. A chunk's ground is worked out from the planet and the seed, and nothing about it can be changed |

## The model

### A field

```cpp
namespace fields {
    struct Field {
        FieldId          id;
        std::string      name;               // "Field 2" until the player renames it
        world::Frame     frame;              // at its first corner, kept for life
        geometry::Ring   ring;               // whole millimetres in `frame`, counter-clockwise
        world::PointRing outline;            // the same corners as places
        std::int32_t     rowMillidegrees;    // clockwise from the frame's east, 0 up to 180,000
        ecs::EntityID    entity;
    };
}
```

- One ring and no holes, as the spec rules. Whole millimetres in a frame of its own keep a corner exact anywhere on the planet, the way a structure's are.
- The frame is taken at the first corner of the ring the commit is given, and a reshape keeps it. The row direction is measured in it, so rows never turn when the camera or the outline moves.
- `outline` is worked out from `ring` once per change, by one function. Everything that compares a field with something outside its own frame reads the places.
- A field is **not** a structure piece. `ConstructionWorld` joins structures that touch and moves one into the other's frame, and its version makes nav, sight, rooms, and walls work themselves out again. A field blocks nothing and none of those should hear of it.

`fields::FieldStore` (`libs/sim/fields/`) holds the records in id order, the number the next field takes, and a `version()` that moves with every change. It is plain data with no pointers. `GameSimulation` owns it; the drawing tool, the clearing, the panel, the recorder, and the checksum are given it. Its writes are `add`, `reshape`, `setRows`, `rename`, and `remove`, each checking the rules that concern fields alone, so no caller can store a bad ring.

Names count up and are never given out twice in a game: removing Field 2 doesn't make the next one Field 2.

### Its entity

Each field has one entity with a `Location`, a `FieldArea` component holding the field's id, and a `ChunkHolder`. The entity is what the marks name as their owner, what the root goal names as its destination, and what keeps the chunks under the field loaded. `world::HoldKind` gains `Field`, as [World coordinates, 9.1](./world-coordinates.md#91-who-holds) expects ("Their kinds come with them"). The hold covers the outline's box plus the scan reach a building site takes, since a body just outside can lie over the edge.

The store is the truth. The entity is made, moved, and destroyed by one function in `libs/sim/fields/` that the tool, the dev verbs, and a replay all call.

### What overlaps what

No field overlaps a field or a foundation, and no foundation overlaps a field. One list answers for all of them:

```cpp
struct DrawnArea {                 // libs/sim/construction/DrawnAreas.h
    AreaKind               kind;   // Foundation, Field
    std::uint64_t          id;
    std::string            name;   // "Field 2"; what "Overlaps Field 2" reads
    const world::Frame*    frame;
    geometry::RegionRings  rings;  // in that frame; a foundation's courtyards are its holes
};
```

`DrawnAreas` is built from the `ConstructionWorld` and the `FieldStore`, and built again only when either version moves. `conflictWith(frame, ring, ignoring)` moves each area in reach into the drawing's frame and tests it with `sharesGround` (`libs/sim/construction/StructureFrame.h`), which already treats an overlap within the touch tolerance as only touching. That tolerance is needed here for the reason foundations need it: two outlines snapped flush in different frames can cross by a millimetre when rounded. A shared edge or a shared corner is allowed.

The tool, the dev verbs, and the replay all ask this before a commit. Stockpiles, dumping zones, and paths join the list when they exist. Walls need no entry: they stand only on foundations.

## Drawing

### One area tool, two uses

`DrawingSystem` keeps the parts that are the same whatever is drawn: following the pointer, the point stack, the rectangle gesture, the snap memo, Esc and Backspace, the click and close verdicts, Modify's chain, and the preview. What the shape becomes moves behind an interface:

```cpp
class AreaTarget {
    // what is on the ground already
    virtual world::Frame               frameAt(world::WorldPoint first) const = 0;
    virtual const SnapShapes&          snapShapes() const = 0;
    virtual std::uint64_t              version() const = 0;       // part of the snap memo's key
    // what a shape must be
    virtual geometry::Ring             fitted(const world::Frame&, geometry::Ring) const = 0;
    virtual ShapeVerdict               judge(const world::Frame&, const geometry::Ring&) const = 0;
    virtual ShapeVerdict               judgePoint(const world::Frame&, const geometry::Ring&, geometry::Vec2i64) const = 0;
    // what a click does
    virtual CommitOutcome              commit(const world::Frame&, const geometry::Ring&) = 0;
    // Modify
    virtual std::optional<ModifyShape> modifyShape(std::uint64_t id) const = 0;
    virtual ModifyVerdict              judgeModify(std::uint64_t id, const ModifyDrawing&) const = 0;
    virtual CommitOutcome              commitModify(std::uint64_t id, const ModifyDrawing&) = 0;
    // the strip
    virtual void                       describe(const ShapeInProgress&, DrawingStatus&) const = 0;
};
```

`FoundationTarget` and `FieldTarget` are the two. The interface is as wide as these two need and no wider; dumping zones and paths should fit it, but nothing is added for them now.

`ToolKind` becomes `Rectangle, Freeform, Modify, Wall, Opening`, and an `AreaUse { Foundation, Field }` beside it says which target is on. Walls and openings aren't areas and keep their code as it is, still reading the `ConstructionWorld`.

**What moves out of `DrawingSystem`** into `FoundationTarget`: the material and its refusal, `closingShape`'s fitting onto neighbours, `commitShape`'s commit and blueprint entity, `placementRefusal`'s area half, `modifyRefusal`, `applyValidatedModify`, `commitModify`, what a cut takes with it, and the foundation half of `status()`. The words in toasts and reasons come from the target ("Modify Field 2"), so the shared code names neither use.

**What stays with construction in `DrawingSystem`**: the wall and opening tools, removal orders, demolition, merging, and drawing committed construction.

The foundation path is moved, never copied. The same change deletes `FoundationRectangle`, `FoundationModify`, `pickFoundationTool`, and `followFoundationToolSetting`.

### Snapping

`SnapEngine`'s polygon half, the rectangle corner snap, the guides, and the common lengths stop reading a `ConstructionWorld` and read a list:

```cpp
struct SnapShape {
    ShapeKey              key;             // kind and id
    const world::Frame*   frame;           // its own: guides run along its edges as it was drawn
    geometry::RegionRings rings;
    std::uint64_t         placementOrder;  // what common lengths rank by
};
using SnapShapes = std::vector<SnapShape>;
```

Each shape brings its own frame because the guides already take an edge's direction from its structure's own numbers (`runOf`, `SnapGuidesDetail.cpp`), so two houses that face slightly different ways each give their own lines. Hits name a `ShapeKey` where they named a `FoundationId`.

`snapWall`, `snapOpening`, and the guide passes over vertices and wall segments keep the `ConstructionWorld`, passed to those calls and no longer held by the polygon ones. Items being placed (`ItemSnap`) keep snapping to walls and foundations only.

The specs give foundations and fields the same snap geometry, each other included, so both targets fill `SnapShapes` from the same `DrawnAreas` list. Foundations then snap to field edges, which is new and specified.

### Shape rules

`OutlineRules` (`libs/sim/construction/OutlineRules.h`) takes from `ConstructionValidator` what any drawn polygon has:

- most points, and least distance between points
- no crossing or touching itself
- least area
- Modify's chain: attaches at two points along one stretch, encloses no hole, leaves one piece (`geometry::spliceChain`)
- a point too near a pole

Its limits are a small struct each use fills. A foundation's come from `constraints.xml` as now, 32 points among them. A field's come from a new `assets/config/fields/fields.xml`: least area 4 m2, 1,000 points, 1 m between the row lines when there is no crop. `ConstructionValidator` keeps what is a foundation's: corner angles, clearances, neighbours, materials, and structure reach. It judges a foundation together with the ones it would join, so it calls each shared rule from the place it checks it now, and the order of its codes and the reasons a player reads stay the same.

A field takes no corner angle or clearance rule. It does take the 2 km limit from its frame's origin (`withinStructureReach`), since lengths in one flat frame are only trusted that far.

### Ground a field may have

The same checks a foundation has, through the same functions, for the whole outline:

- `PlayerVisibilitySystem::covers`: all of it explored ("the area is unexplored").
- `NavigationSystem::isAreaBuildableOnceCleared`: no water, a stream shallow enough to wade included. It reads plants and rocks as the ground under them. It also refuses ground that isn't in the nav mesh.
- `tooCloseToPole`, within 50 km.
- `DrawnAreas::conflictWith`.
- No installed item inside it, for now ([For Kevin](#for-kevin)).

A Modify checks only the ground it adds.

### Row direction

When the outline first closes, or as a rectangle takes its second corner, the direction is the longest straight edge's. Neighbouring edges that run on in one line count as one edge, and of two as long the first in ring order wins. A shape with no straight edge can't be drawn in Rectangle or Freeform, so the long-axis rule arrives with Paint.

Until the player turns it, the direction follows the shape as it changes. **Q** and **E** then set it: to the next multiple of 15 degrees, or by 1 degree with Alt, both read through the stepping that item placement has (`stepItemTurn`), over half a turn. Q and E are taken only while a field is being drawn. The panel's Row direction puts a handle on the field; dragging it uses the same steps, and the release writes `setRows`. A reshape leaves the direction alone.

### On the ground

`FieldGeometryCache`, beside `CommittedGeometryCache`, holds each field's fill, outline, and row lines in metres in the field's own frame, and is built again only when that field changes. It draws in the ground sub-layer with unbuilt foundations, under groundcover and everything that stands. The preview (fill, outline, row lines, measurements) goes through `renderPreview`, above the entities.

Row lines are parallel lines 1 m apart cut by the outline, worked out in the frame's millimetres. A large field has hundreds, so they are left out where they would fall closer together on the screen than a few pixels.

When a placed field shows is [for Kevin](#for-kevin).

### Menu, strip, panel, and picking

- **Zones menu.** The Growing placeholder becomes Field, enabled. Stockpile and Dumping stay disabled.
- **Mode.** `DrawingSettings::foundationTool` becomes one mode for each use (`assets::DrawingMode`), Rectangle by default. A preset sets both.
- **Strip.** The shared mode picker, area, and message, then the row direction and `Clears 3 trees, 12 berry bushes, 2 rocks`. The material and cost controls show for a foundation only.
- **Key guide.** `keyGuideContent` takes the use as well as the tool, and adds the Q / E row for a field.
- **Picking.** `FieldSelection` joins the `Selection` variant at the lowest priority, with foundations. The two can't lie under one pointer except on a shared edge, where the foundation wins.
- **Panel.** Name (editable), area, what is left to clear, Row direction, Modify, and Remove field, which asks for a second click.

## Clearing

### One driver

`RegionClearing` (`libs/sim/ecs/RegionClearing.h`) takes over what `scanSite`, `scanPart`, `scanPiles`, `scanCrates`, `markSite`, and `dropSiteMarks` do inside `ConstructionSystem`. Those are deleted. A user hands it a region:

```cpp
struct ClearRegion {
    EntityID        owner;
    uint64_t        rootGoalId;
    FootprintBounds outline;
    Reach           reach;   // Body: also what reaches over the edge. Position: what stands inside or on it
    LooseGoods      loose;   // which piles on it are to be carried off
};
```

and reads back what stands on it and what lies on it. The parameters are the ones in [Area clearing](../design/game-systems/world/area-clearing.md#parameters):

| Parameter | Foundation | Field |
|---|---|---|
| Reach | Body, as now: nothing may overhang a floor | Position, as the spec's requirement reads |
| Release | Whole: asks whether anything stands anywhere on it | By position: asks about one spot |
| Groundcover | Bared by `ConstructionSystem::bareSites` as building starts | Left. The driver never touches it |
| Loose goods | All but what the blueprint still needs | All but what a storage container would take |

Groundcover isn't a branch in the driver. The scan lists only what can be harvested or carried, and grass is neither, so it is never found.

Goods a storage container takes are left to ordinary hauling, as the spec asks. "Would take" is `storageFor` (`libs/sim/ecs/WhereItGoes.h`) within the work distance, the answer hauling itself uses, so a pile is never both hauled and carried off. A pile with nowhere to go gets a carry-off mark to the nearest ground outside.

### Release by position, with no grid

Nothing is stored about which ground is clear. The driver already holds the exact list of what is left, so it answers from that:

```cpp
bool clearAt(EntityID owner, const geometry::RegionRings& spot, const world::Frame&) const;
```

A spot is clear when every chunk under it has had its flora placed and no body on the list overlaps it. A body is its collision outline, or its position alone for a thing that blocks nothing. This is exact, needs no cells or sampling, and can't go stale: when the last tree on a stretch falls, the next question about that stretch answers yes.

Things standing outside a field with a body over its edge are never cleared, but they do count in `clearAt`. A field drawn past a trunk doesn't fell it, and nothing gets tilled under it.

The foundation asks for the whole region instead: is the list empty, and is every chunk placed. That is today's gate (`SiteScan::clear`), so building waits exactly as it does now.

### Rescans that follow changes

Today each site reads every pile, every crate, every spawned plant, and every placed thing in its box twice a second. For a hut that's cheap. A field stays for the whole game and can cover hectares, so the driver rescans only what changed:

- **Placed flora and rocks.** For each chunk under a region it keeps the index's `membershipVersion()`. A chunk whose version stands still isn't read.
- **One thing removed.** `PlacementExecutor::readRemovals` gives each removal with the version before and after. When the version before is the one held, the driver takes that one thing off its list and reads nothing. This is the common case, a tree felled.
- **Spawned plants.** `SpawnedHarvestables::version()`.
- **Piles and crates.** One pass over them for all regions together, in place of one for each region.
- **Ground placed or unloaded.** A chunk not yet placed is unknown, never clear, and is read once it is placed.

`keepRegion` is called only when the list, the root, or the outline moved. The pass keeps its interval of 30 updates, and a drawn or reshaped region is scanned at once.

Set-down spots are found as now (`groundOffSites`), with one list of ground to keep off, `groundKeptClear`, which holds every unbuilt foundation, every floor being taken up, and every field. The spots are found again when any of those change. `PlacementSystem` reads the same list, so goods dropped by a passer-by land off a field, and goods cut on a field may lie on it, as they may on a site being cleared.

### Keeping it clear

A field is a region for as long as it exists. When a plant comes up on it or somebody sets a thing down, the next pass finds a list one longer, and that one thing gets a mark. Nothing else is needed, and movers never appear in the scan. Step 2 will narrow this for tilled and sown ground.

Reshaping passes the new outline. Marks on ground cut away are released, and one the player also placed by hand stays the player's, as `releaseRegion` does today. Removing a field drops the region, its goal, and its entity; what was felled stays felled.

### `FieldSystem`

A new system at priority 53, after nav and before the marks (54), so a mark it places has its waiting reason worked out in the same update. For each field it keeps one root goal and its region. It holds no state that can't be worked out again from the `FieldStore` and the world.

`RegionClearing` belongs to neither system. `GameSimulation` owns it and gives it to both.

## What a colonist sees

Each thing left is a mark, and a mark is a goal of its own, so several colonists clear one field and no two go for one tree. No new chain or query is needed: `chop_marked`, `harvest_marked`, `mine_marked`, `carry_off_marked`, and `carry_off_crate` (`assets/config/work/orders.xml`) do the work.

What is new is a root. `GoalType::Field` and `GoalOwner::FieldSystem` make the field's goal, and `assets::WorkRoot` gains `Field`, named `field` in XML. Each marked entry takes one more line:

```xml
<text root="field" label="Clearing {source} from field"/>
```

**Rows.** The Clear site row matches these entries only under `root="build"`, so under a field they fall where the player's own marks do: Fell trees, Mine, Gather plants, and Hauling. That is what [Farming, Work types](../design/game-systems/world/farming.md#work-types) asks. `tree.xml` doesn't change. The line in [Colony orders](./colony-orders.md) about a later "Clear areas" row goes, since the spec settled it.

Three places take care:

- `AIDecisionSystem::mayCarry` allows an item if carrying is allowed under any root kind. A field's root takes no goods, so it is left out of that loop, or switching storage hauling off would stop working. `rootNeed` answers nothing for it.
- `MarkedPlaceGroup` sorts marks by whether they belong to a region. A field's marks and a site's of the same plant fall under different rows with different priorities, so the group needs the root's kind.
- Region marks rank by the distance to one point inside the region. That suits a hut. In a field hundreds of metres across it would send a colonist past near trees, so a field's marks rank by the thing's own place, as the player's do.

Field marks earn no mark bonus, as no region's do. A colonist only cuts what they remember seeing. A field is drawn on explored ground, so somebody usually does; where nobody living does, the mark waits as unseen and its badge says so.

**Outlines on goals.** Each region mark's goal carries a copy of the whole outline (`MarkedThing::region`). Every reader but the checksum and one comparison asks only whether there is one. A thousand marks in a field of 1,000 points would hold a million points and hash them all. The goal keeps the owner's entity instead, and the checksum hashes each region once.

## Recorder, checksum, and later a save

`PlayerState` gains the fields by id, and `OrderRecorder` writes the difference:

| Line | Carries |
|---|---|
| `field` | ring, row direction |
| `field_shape` | field, the whole new ring |
| `field_rows` | field, direction |
| `field_name` | field, name |
| `field_remove` | field |

A reshape writes the outline it left, not the chain that was drawn, so a replay doesn't depend on splicing twice. (A foundation's Modify is still written as `unrecorded`; that gap is separate.) A replay goes through the same function as the tool, `conflictWith` included, and a refused line says why.

The checksum gets a part of its own, `ChecksumPart::Fields`: every record, in id order, and the next number. What the driver holds is worked out from the world, so it isn't hashed, but its marks and goals already are. Everything it decides comes from simulation state in a fixed order. Whether a chunk is placed is asked at `GroundScope::Simulation`, so where the camera is never changes a mark.

There is no save yet. When there is, a field is its record, the frame saved with it as a structure's is. Its entity, hold, goal, and marks are made again on loading.

## Cost

| Work | When | What could be slow |
|---|---|---|
| Overlap, ground, and shape checks | Each pointer move that changes the shape | Crossing tests on 1,000 points; the nav check over hectares |
| Counts for the strip | When the previewed outline changes | A rectangle dragged over hectares of forest |
| First scan | Once a field, on the commit | Every tree at once: thousands of marks and goals made in one update |
| Rescans | Every 30 updates | Nearly nothing on a still field; one full box for a chunk whose index was replaced |
| Decisions | Each colonist's | Marks are read nearest first and stop early (`offerMarkedWork`), but no run with a whole field of them has been measured |
| Memory | While the field exists | The chunks it holds. The flat map's measured 3 to 22 MB each ([World coordinates, 9.4](./world-coordinates.md#94-what-it-costs)) |
| Drawing | Each frame | Filling a large outline; row lines |

Benchmarks to write, in `sim-benchmarks`:

- `RegionClearing.bench.cpp`: 1, 4, and 10 hectares of dense forest. The first scan, a pass with nothing changed, a pass after one tree falls, and ten fields at once. The still pass is the one that matters, since it runs for the rest of the game.
- In `AIDecision.bench.cpp`: eight colonists choosing work with 5,000 region marks, against the same number of player marks.
- `SnapEngine` with 1,000-point neighbours, beside the shapes it is tested on now.

If the counts are too slow to follow a drag, they count one chunk after another and the strip shows them when all are in. The first scan may need spreading over updates; the benchmark decides, not a guess.

## When things go wrong

- **Far from every colonist.** Work is offered within 2 km (`kWorkDistanceLimitMeters`), so nothing happens until somebody is nearer. The field and its marks stay, and its hold keeps the ground loaded.
- **Over a chunk that isn't loaded.** Explored ground can lie in one. The camera is there to draw it, so it is on its way. Until then the counts are left out of the strip, since a wrong number is worse than none. The commit isn't held up: the hold starts, and each chunk is scanned when it is placed.
- **A wild plant comes back.** The index's version moves, the chunk is read, and that plant gets one mark. Plants taken out stay out for the session when a chunk loads again, because `PlacementExecutor` remembers what was removed.
- **Across a chunk edge.** The outline belongs to the field's frame, not to a chunk. `WorldGrid::chunksCovering` lists the chunks, each thing belongs to one, and a trunk on the border is found in its own chunk through the scan reach.
- **Near a pole.** Within 50 km the tool refuses. Just outside, the frame at the field and `chunksCovering` work as they do for buildings.
- **A thing nobody can remove.** No path, no tool, or no ground to set it down on: its mark waits with the reason it has today, and the rest of the field goes on, which is the point of releasing by position.
- **A field drawn while a colonist carries goods across it.** They finish. What they set down on it is marked at the next pass.
- **A replay or a dev verb over changed ground.** The commit is refused with the tool's own reason.

## What the next steps attach to

- **Step 2** asks `RegionClearing::clearAt` before a strip is cut and again as its work starts. Its remembered ground states are a new store read by place, and `Uncleared` stays derived from the driver. Till and sow goals hang under the field's root goal, and use its row direction and frame.
- **Step 3** needs nothing from here but a field's place.
- **Step 4** adds the crop to the `Field` record, and its row spacing replaces the 1 m default.

## For Kevin

The build order assumes the first answer to each. None is settled.

1. **Clearing progress.** Recommended: the panel says what is left ("Left to clear: 3 trees, 12 berry bushes"). The farming spec asks for the cleared share of the area, but trunks cover so little ground that a field full of trees would read nearly 100% from the start.
2. **When a placed field shows.** Recommended: its outline always, and its fill and row lines only while it is selected or fields are being drawn.
3. **Furniture and storage containers standing where a field is drawn.** Recommended for now: refused, with "an item is installed there", as a cut on a built foundation is. The spec has colonists uninstall them, and nothing makes a colonist do that yet.

## Build order

Each item merges alone and leaves the game working. The first four stay out of `ConstructionSystem.cpp`.

### 1. Snap to a list of shapes, and split out the outline rules

**Pure refactor.** The polygon half of snapping reads `SnapShapes`, and `OutlineRules` comes out of `ConstructionValidator`. No player sees a change.

- **Files:** in `libs/sim/construction/`, new `SnapShapes.h/.cpp` and `OutlineRules.h/.cpp`; `SnapEngine`, `SnapGuidesDetail`, `SnapLengthsDetail`, `RectangleSnap`, `ConstructionValidator`, `ItemSnap.cpp`, their tests, and `SnapTestFixtures.h`. `libs/sim/CMakeLists.txt`. Callers: `DrawingSystem.cpp/.h`, `DrawingFeedback.h`, `dev/DevCommandHandler.cpp`, `dev/DevWorldRefusal.cpp`.
- **Tests:** the existing snap, guide, length, rectangle, and validator tests with only their setup changed. New ones for `OutlineRules` at 1,000 points.
- **Benchmark:** snapping beside 1,000-point shapes.
- **Depends on:** nothing.

### 2. Put foundations behind the area target

**Pure refactor.** `AreaTarget` and `FoundationTarget`; `ToolKind` loses the foundation's names; the drawing mode is kept for each use.

- **Files:** in `world/construction/`, new `AreaTarget.h` and `FoundationTarget.h/.cpp`; `DrawingSystem`, `DrawingFeedback`, `DrawingStatusHint`, `KeyGuideVisibility`, and their tests. `world/WorldPointer`, `GameScene.cpp`, `ui/GameUI`, `ui/views/ConstructionConfigStrip`, `ui/views/DrawingKeyGuide`, `dev/DrawingStateJson`, `dev/DevCommandHandler`, `scenes/SceneLayout.test.cpp`, `scenes/settings/SettingsScene.cpp`, `UserSettings`. `libs/assets/assets/ConstructionRegistry`, `assets/config/construction/snapping.xml`, `libs/sim/construction/SnapLengths.test.cpp`. `apps/world-sim/CMakeLists.txt`.
- **Tests:** the existing drawing tests, unchanged in intent. Scenarios 03, 20, and 30.
- **Benchmark:** none; it runs only while drawing.
- **Depends on:** 1.

### 3. Fields as data

The store, the entity and its hold, `DrawnAreas` with overlap refused both ways, the recorder, the checksum, and a dev verb that makes a field. Nothing for the player yet.

- **Files:** new `libs/sim/fields/FieldStore.h/.cpp`, `FieldEntity.h/.cpp`, and `FieldConfig.h/.cpp`; new `libs/sim/construction/DrawnAreas.h/.cpp`, `libs/sim/ecs/components/FieldArea.h`, `assets/config/fields/fields.xml`. `libs/world/world/chunk/HoldKind.h`, `libs/sim/ecs/ChunkHolding.h/.cpp`, `libs/sim/ecs/SimulationChecksum.h/.cpp`, `libs/sim/CMakeLists.txt`. In `apps/world-sim/scenes/game/`: `world/GameSimulation`, `world/construction/FoundationTarget`, `world/recording/PlayerState`, `OrderRecorder`, `OrderReplay`, and `RecordedGame`, `dev/DevCommandHandler`, `dev/DevWorldRefusal`, `dev/ConstructionStateJson`.
- **Tests:** ring and name rules; overlap by edge, corner, and area, in both directions, across frames and beside a pole's limit; a ring that comes back to the same millimetres through its places; record, replay, and checksum for every line; chunks held and given back.
- **Benchmark:** none.
- **Depends on:** 2.

### 4. Draw a field

Rectangle, Freeform, and Modify; row direction; the Zones entry, strip, key guide, picking, panel, and look. A field can be drawn, changed, named, and removed. Nobody clears it yet.

- **Files:** new `world/construction/FieldTarget.h/.cpp`, `FieldGeometryCache.h/.cpp`, and `RowDirection.h/.cpp`. `DrawingSystem`, `DrawingFeedback`, `DrawingStatusHint`, `GameScene.cpp`, `ui/GameUI`, `ui/views/GameplayBar`, `ConstructionConfigStrip`, `DrawingKeyGuide`, and `EntityInfoView`, `ui/models/EntityInfoModel`, `ui/adapters/SelectionAdapter`, `world/selection/SelectionTypes.h`, `SelectionSystem`, and `LiveSelection`, `dev/DrawingStateJson`, `UserSettings`, `scenes/settings/SettingsScene.cpp`, `scenes/SceneLayout.test.cpp`, `assets/config/construction/rendering.xml`, `apps/world-sim/CMakeLists.txt`.
- **Tests:** each refusal and its words; row direction by longest edge and by keys; Modify adding and cutting; drawing flush to a turned foundation. A new scenario, "Draw a field".
- **Benchmark:** a perf capture with a field of several hectares in view, when the machine is idle.
- **Depends on:** 3, and answers 2 and 3 above.

### 5. One clearing driver

**Refactor**, with foundations its only user. `RegionClearing` replaces the scan and marking code in `ConstructionSystem`; rescans follow changes; mark goals stop carrying outlines. Players see the same clearing. The checksum's values change, since goals hash differently.

- **Files:** new `libs/sim/ecs/RegionClearing.h/.cpp` and its bench. `libs/sim/ecs/systems/ConstructionSystem.h/.cpp`, `libs/sim/ecs/MarkRegistry.h/.cpp`, `GoalTaskRegistry.h/.cpp`, `SimulationChecksum.cpp`, `WorkRowStats.cpp`, `systems/ChainOptions.cpp`, `systems/action/ChainRunnerActions.cpp`, `libs/sim/CMakeLists.txt`, `world/GameSimulation`, and the tests that build a `MarkedThing`.
- **Tests:** the existing `ConstructionClearing`, `MarkedWork`, and `MarkRegistry` tests keep their intent. New: after each kind of change, the list equals a fresh full scan; `clearAt` against bodies on, over, and past an edge.
- **Benchmark:** `RegionClearing.bench.cpp`, old scan against new at hut size.
- **Depends on:** the hauling work (WOR-1862, hauling priority) being in main. Not on 1 to 4.

### 6. Colonists clear fields

`FieldSystem`, the field root, the work texts, ranking by each thing's place, set-down spots off fields, the counts in the strip, and what is left in the panel.

- **Files:** new `libs/sim/ecs/systems/FieldSystem.h/.cpp`. `RegionClearing`, `ConstructionSystem.cpp` for the shared list of ground kept clear, `GoalTaskRegistry`, `MarkRegistry`, `GoalWorkRow.cpp`, `WorkRowStats.cpp`, `WorkRowNeeds.cpp`, `SimulationChecksum.cpp` for the new goal type, `systems/ChainOptions.cpp`, `systems/AIDecision.bench.cpp`, `libs/sim/CMakeLists.txt`. `libs/assets/assets/Entries.h`, `EntryLoading.h`, `EntrySharedReading.cpp`. `assets/config/work/orders.xml`. `world/GameSimulation`, `world/construction/FieldTarget`, `ui/views/ConstructionConfigStrip`, `ui/adapters/SelectionAdapter`, `ui/adapters/GlobalTaskAdapter`, `docs/technical/colony-orders.md`.
- **Tests:** each kind of thing lands in its row, and switching a row off stops only that; storage goods are hauled and the rest carried off; one plant returning makes one mark; reshape and remove release marks; two colonists never take one tree; nothing is dropped on a field from outside; the whole order replays to the same checksum. A scenario, "Clear a field".
- **Benchmark:** decisions with 5,000 field marks, and ten standing fields.
- **Depends on:** 3 for the store, 4 for the strip and panel, 5 for the driver, and answer 1.

Items 5 and 1 to 4 can go side by side. Paint for fields follows as its own item after 4.
