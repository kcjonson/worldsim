# Fields: drawing and clearing

**Status:** settled. All six items of the [build order](#build-order) are written, and [Paint](#paint) after them.
**Created:** 2026-12-27

The player draws a field, and colonists clear it. This is the first of four steps toward the first farm ([Farming, The first build](../design/game-systems/world/farming.md#the-first-build)). Step 2 gives each spot of ground a state that is remembered (cleared, tilled, sown) and cuts work into strips, step 3 adds air temperature, and step 4 the crop. They appear here only where they attach ([What the next steps attach to](#what-the-next-steps-attach-to)).

What the player sees is specified in [Drawing system](../design/game-systems/world/drawing-system.md), [Area clearing](../design/game-systems/world/area-clearing.md), and [Farming, Fields](../design/game-systems/world/farming.md#fields). This document says how it is built. The code it describes was read at commit b3b2d4544.

## Scope

In: Rectangle and Freeform for fields; the shape and ground rules; row direction; the Zones menu entry; the panel with name, area, clearing progress, Row direction, and Remove field; the counts of what a field will clear; keeping the field from being worked until it is clear; keeping cleared ground clear.

[Paint](#paint) for fields came directly after this step, and Modify for fields is its own item after that. The foundation's Modify moves with the rest of its drawing. Not in this step: the crop picker, suitability overlays, Split and Merge, seed, predicted harvest, the scheduler, pausing, and priority.

## What exists

| Part | Today |
|---|---|
| Drawing | `DrawingSystem` (`apps/world-sim/scenes/game/world/construction/`) owns the `ConstructionWorld`, the tool states, the gestures, and every tool's commit. `ToolKind` names the foundation in three of its five values |
| Snapping | `SnapEngine` (`libs/sim/construction/`) takes a `ConstructionWorld` in its constructor. The polygon tools read foundations out of it; the wall and opening tools read walls too |
| Shape rules | `ConstructionValidator` mixes rules any polygon has (points, crossing itself, least area) with a foundation's own (Modify's chain, corner angles, clearances, materials, structure reach) |
| Clearing | `RegionClearing` reads each foundation's whole footprint every 10 updates, marks what it finds, and says whether anything is left on it. A part of a floor being taken up, and the doorway of a built door, are read for piles and crates only |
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
        world::Frame     frame;              // at its first corner
        geometry::Ring   ring;               // whole millimetres in `frame`, counter-clockwise
        world::PointRing outline;            // the same corners as places, to within a millimetre
        std::int32_t     rowMillidegrees;    // clockwise from the frame's east, 0 up to 180,000
        std::uint32_t    crop;               // the definition of the plant to grow, 0 until the player picks one
        ecs::EntityID    entity;
    };
}
```

- One ring and no holes, as the spec rules. Whole millimetres in a frame of its own keep a corner exact anywhere on the planet, the way a structure's are.
- The frame is taken at the first corner of the ring the commit is given. The row direction is measured in it, so rows never turn when the camera does.
- `outline` is worked out from `ring` once, by one function. Everything that compares a field with something outside its own frame reads the places.
- A field is **not** a structure piece. `ConstructionWorld` joins structures that touch and moves one into the other's frame, and its version makes nav, sight, rooms, and walls work themselves out again. A field blocks nothing and none of those should hear of it.

`fields::FieldStore` (`libs/sim/fields/`) holds the records in id order, the number the next field takes, and a `version()` that moves with every change. It is plain data with no pointers. `GameSimulation` owns it; the drawing tool, the clearing, the panel, the recorder, and the checksum are given it. Its writes are `add`, `setRows`, `setCrop`, `rename`, and `remove`, each checking the rules that concern fields alone, so no caller can store a bad ring, and `setEntity`, which only the function that makes the entity calls.

Names count up and are never given out twice in a game: removing Field 2 doesn't make the next one Field 2.

### Its entity

Each field has one entity with a `Location`, a `FieldArea` component holding the field's id, and a `ChunkHolder`. The entity is what the marks name as their owner, what the root goal names as its destination, and what keeps the chunks under the field loaded. `world::HoldKind` gains `Field`, as [World coordinates, 9.1](./world-coordinates.md#91-who-holds) expects ("Their kinds come with them"). The hold covers the outline's box plus the scan reach a building site takes, since a body just outside can lie over the edge.

The store is the truth. The entity is made and destroyed by one function in `libs/sim/fields/` that the tool, the dev verbs, and a replay all call.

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

`DrawnAreas` is built from the `ConstructionWorld` and the `FieldStore`, and built again only when either version moves. `conflictWith(frame, region, ignoring)` moves each area in reach into the drawing's frame, leaving out the kind `ignoring` names, and tests it with `sharesGround` (`libs/sim/construction/StructureFrame.h`), which already treats an overlap within the touch tolerance as only touching. That tolerance is needed here for the reason foundations need it: two outlines snapped flush in different frames can cross by a millimetre when rounded. A shared edge or a shared corner is allowed.

`overlapRefusal` is the same answer in the player's words, and `areasNear` lists the areas round a place. The tool, the dev verbs, and the replay all ask before a commit. A foundation asks with foundations ignored, since `ConstructionValidator` judges those with the ones they would join. Stockpiles, dumping zones, and paths join the list when they exist. Walls need no entry: they stand only on foundations.

**Installed things** (furniture, stations, storage containers) follow what a foundation does today: nothing refuses a new foundation drawn over one, and it stays where it stands. The site of a thing to be dug is one of these, harvestable or not. A field drawn over one is accepted too. The thing stays, the ground under it counts as taken, and it isn't listed as left to clear, since nobody can clear it yet. The owner's decision, recorded in [Farming](../design/game-systems/world/farming.md#addendum-decisions), is that placed items are uninstalled and moved out like anything else, and that joins the driver with WOR-1231 (uninstall a placed item back into its packaged form).

The other way round, nothing new is installed on a field: `PlacementSystem::refusedAt` gains a check it lacks today and refuses the spot with a reason that names the field. An install ordered before the field was drawn still goes ahead, and then counts as an installed thing.

## Drawing

### One area tool, two uses

`DrawingSystem` keeps the parts that are the same whatever is drawn: following the pointer, the point stack, the rectangle gesture, the snap memo, Esc and Backspace, the click and close verdicts, Modify's chain, and the preview. What the shape becomes moves behind an interface:

```cpp
class AreaTarget {
    virtual AreaUse            use() const = 0;                   // whose drawing mode setting this is
    // what is on the ground already
    virtual world::Frame       frameAt(const world::WorldPoint& first) const = 0;
    virtual SnapShapes         snapShapes(const world::Frame&, double reachMeters) const = 0;
    virtual std::uint64_t      version() const = 0;               // part of the snap memo's key
    // what a shape must be
    virtual geometry::Ring     fitted(const world::Frame&, geometry::Ring) const = 0;
    virtual RectangleShape     fittedRectangle(const world::Frame&, const RectangleShape&, bool turns) const = 0;
    virtual std::int64_t       leastPointDistanceMm() const = 0;
    virtual float              sideClearanceMeters() const = 0;
    virtual optional<size_t>   paintPointLimit() const;           // null for a use that is never painted
    virtual ValidationResult   judgePoint(const world::Frame&, const geometry::Ring& placed, geometry::Vec2i64) const = 0;
    virtual std::string        choiceRefusal() const = 0;
    virtual std::string        handPlacedRefusal(const geometry::Ring&) const;   // not asked of a painted ring
    virtual std::string        shapeRefusal(const world::Frame&, const geometry::Ring&) const = 0;
    virtual std::string        paintedRefusal(const world::Frame&, const geometry::Ring&) const;   // asked of one alone
    virtual std::string        groundRefusal(const world::PointRing&) const = 0;
    virtual AreaNotice         refusedNotice(const std::string& reason) const = 0;
    // what a click does
    virtual AreaCommit         commit(const world::Frame&, const geometry::Ring&) = 0;
    // its Modify; null for a use that has none yet
    virtual AreaModify*        modify() = 0;
    // which way its rows run over the shape being drawn; null for a use without rows
    virtual AreaRows*          rows() = 0;
    // the strip
    virtual void               describe(const world::Frame&, const DrawnShape&, DrawingStatus&) const = 0;
};
```

A finished shape is judged in three parts, asked in this order, because they are kept for different times. The choice (a foundation's material) costs nothing. The shape is the expensive one, and its answer is kept in the snap memo until the points or `version()` change. The ground reads player visibility and the navigation mesh, which no version covers, so it is asked on every move, and with places on the planet since both read those.

`DrawingSystem` keeps the last `snapShapes()` and asks again when the target, its `version()`, the frame, or the reach changes. Before the first point, away from every structure, each pointer place is a new frame, so it asks only for the shapes in reach of the snaps, guides, and common lengths (`firstPointSnapReachMeters`); after it, or in a structure's frame, for all the frame reaches. `version()` moves with everything the shapes, the fits, `judgePoint`, and `shapeRefusal` read. `leastPointDistanceMm` and `sideClearanceMeters` are what closing on an edge and near the first point need of the use's own limits.

`AreaModify` holds what only Modify asks: whether the target is still there, its outline, the verdicts on the change, on each point, and on the finished chain, the commit, and the strip's readouts. `FoundationTarget` is its own `AreaModify`, and `FieldTarget` gives null, so the shared code never offers it for a field. It speaks of a chain's result as `construction::FoundationModifyResult`, since foundations are its only user.

`FoundationTarget` and `FieldTarget` are the two. The interface is as wide as these two need and no wider; dumping zones and paths should fit it, but nothing is added for them now.

`ToolKind` becomes `Rectangle, Freeform, Modify, Wall, Opening`, and `AreaTarget::use()`, an `AreaUse { Foundation, Field }`, says what the target on is for. A tool is started on a target (`pickAreaTool(target, mode)`), which the memo's key holds. Walls and openings aren't areas and keep their code as it is, still reading the `ConstructionWorld`.

**What moved out of `DrawingSystem`** into `FoundationTarget`: the material and its refusal, the fitting onto neighbours, the commit and the blueprint entity, the ground check of an area, everything Modify asks and does, what a cut takes with it, and the foundation half of `status()`. The words in toasts and reasons come from the target ("Overlaps Field 2"), but for the titles over a point or a shape refused, which name no use. What a foundation's size needs in materials and work, and where its entity stands, is in `FoundationSizing`, which removals and merges read too.

**What stays with construction in `DrawingSystem`**: the wall and opening tools, removal orders, demolition, merging, and drawing committed construction.

### Snapping

`SnapEngine`'s polygon half, the rectangle corner snap, the guides, and the common lengths stop reading a `ConstructionWorld` and read a list:

```cpp
struct SnapShape {
    ShapeKey                               key;                // kind and id
    world::Frame                           frame;              // its own: guides run along its edges as it was drawn
    geometry::RegionPolygon                own;                // its rings in that frame
    std::optional<geometry::RegionPolygon> moved;              // and in the drawing's, where that is another
    std::uint64_t                          placementOrder = 0; // what common lengths rank by
};
struct SnapShapes {
    world::Frame           frame;  // the drawing's
    std::vector<SnapShape> shapes; // ties break on this order
};
```

A shape holds its own copy of its numbers, so a list outlives a change to the store it was read from. `DrawingSystem` keeps the list until the store's version, the frame, or the reach it asks for changes.

The list keeps the order the code walks now, foundations as `ConstructionWorld::foundations()` gives them, with fields after. Equal hits and equal guides are settled by walk order, so another order would snap differently.

Each shape brings its own frame because the guides already take an edge's direction from its structure's own numbers (`runOf`, `SnapGuidesDetail.cpp`), so two houses that face slightly different ways each give their own lines. Hits name a `ShapeKey` where they named a `FoundationId`.

`snapWall`, `snapOpening`, and the guide passes over vertices and wall segments keep the `ConstructionWorld`, passed to those calls and no longer held by the polygon ones. Items being placed (`ItemSnap`) keep snapping to walls and foundations only.

The specs give foundations and fields the same snap geometry, each other included, so both targets fill `SnapShapes` from the same `DrawnAreas` list. Foundations then snap to field edges, which is new and specified.

### Shape rules

`OutlineRules` (`libs/sim/construction/OutlineRules.h`) takes from `ConstructionValidator` what any drawn polygon has:

- most points, and least distance between points
- no crossing or touching itself
- least area
- a point too near a pole

Its limits are a small struct each use fills. A foundation's come from `constraints.xml` as now, 32 points among them. A field's come from a new `assets/config/fields/fields.xml`: least area 4 m2, 1,000 points, and the size of a strip ([ground-state-and-strips.md](./ground-state-and-strips.md)). The 0.5 m between a field's points is asked only of points placed by hand (`handPlacedRefusal`), since a painted outline follows its brush; the store asks no more than the 4 mm below. `ConstructionValidator` keeps what is a foundation's: Modify's chain, corner angles, clearances, neighbours, materials, and structure reach. It judges a foundation together with the ones it would join, so it calls each shared rule from the place it checks it now, and the order of its codes and the reasons a player reads stay the same.

A field takes no corner angle or clearance rule, but no corner of it may come within 4 mm (`kFoundationTouchToleranceMm`) of an edge it isn't an end of: that reads as crossing itself. Rounded again in another frame, an outline nearer to itself could touch, and one that touches itself is found to overlap nothing. It does take the 2 km limit from its frame's origin (`withinStructureReach`), since lengths in one flat frame are only trusted that far.

### Ground a field may have

One function, `fields::judgeGround`, answers for the tool, the dev verb, and a replay. It makes a foundation's checks through the same calls, for the whole outline, in this order:

- `ringNearPole`, within 50 km. A foundation asks this of its corners alone. A field's edges can be kilometres long and pass tens of metres nearer than their ends, so each is asked at its nearest point.
- `PlayerVisibilitySystem::covers`: all of it explored ("the area is unexplored").
- `NavigationSystem`'s check of ground that can be built on once cleared: no water, a stream shallow enough to wade included. It reads plants, rocks, and installed things as the ground under them.
- `DrawnAreas::overlapRefusal`.

The second and third are `construction::groundRefusal` (`libs/sim/construction/BuildableGround.h`), which foundations ask too.

**Explored ground nobody has been near.** The nav mesh grows only round movers and the landing, and a player can have seen ground beyond it. A field is refused there, since nothing can say where its water is, but with a reason of its own: "no colonist has been near enough". For that the nav check, `areaOnceCleared`, answers buildable, unbuildable, or not meshed, and foundations get the same truer reason. The field can be drawn once somebody walks closer.

### Row direction

When the outline first closes, or as a rectangle takes its second corner, the direction is the longest straight edge's. Neighbouring edges that run on in one line count as one edge, and of two as long the first in ring order wins. Where that edge is under a third of the shape's length, as round a painted one, it says nothing of how the shape lies: the direction is then the shape's long axis, from the moments of its area, and east for a round one.

Until the player turns it, the direction follows the shape as it changes. **Q** and **E** then set it: to the next multiple of 15 degrees, or by 1 degree with Alt, both read through the stepping that item placement has (`stepItemTurn`), over half a turn. Q and E are taken only while a field is being drawn. `FieldTarget` is its own `AreaRows`, which holds the turn until the shape is placed or dropped.

A placed field is turned from its panel. Turn rows puts a handle (`FieldRowHandle`) on it: a line along its rows to a round grip, the same size on the screen at any zoom. It stands on the field's middle, or, where that is out of view, on the field's ground nearest the middle of the view, and a drag keeps it where it stood at the press. Dragging the grip round its foot takes multiples of 15 degrees, or any angle with Alt, as an item turned by a drag does; the lines follow, and the release writes `setRows`. Esc or a right click drops the drag. The handle goes when Turn rows is pressed again or something else is selected.

### On the ground

`FieldGeometryCache`, beside `CommittedGeometryCache`, holds each field's fill, outline, and row lines in metres in the field's own frame, and is built again only when that field changes. It draws in the ground sub-layer with unbuilt foundations, under groundcover and everything that stands. The preview (fill, outline, row lines, measurements) goes through `renderPreview`, above the entities.

Row lines are the lines between strips, a strip's width apart and counted from the field's first corner as strips are, cut by the outline and worked out in the frame's millimetres. One along the field's own side is left out, as the outline draws there. A large field has hundreds, so they are left out where they would fall closer together on the screen than a few pixels.

A placed field always shows its outline and a faint fill, as an unbuilt foundation does (`renderCommitted`). Its row lines show while it is selected or any field is being drawn.

### Paint

`geometry::PaintedArea` (`libs/geometry/boolean/PaintedArea.h`) holds a stroke: `moveTo` for every pointer event between two frames, so a fast curve is painted as it went, and `outline()`, a polygon simplified as the stroke goes, with its holes. `DrawingSystem` asks for the outline once a frame and only when the pointer's millimetre has changed; the fill, the verdict, and the preview of what stands there follow it. While the button is held, what the shape would clear is counted a few times a second.

- **Misses** (`fillMisses`): each pair of edges that face across no more than a tenth of the brush's width marks where bare ground is that narrow. A slit is cut off straight across where it first is, as seen from its mouth, and left alone where part of it further in has room for a circle much wider than that.
- **A zoom** while painting keeps the ground under the pointer (`WorldCamera::zoomAbout`), and the path is followed to the new zoom's pixel from there on.
- **Under the interface** the stroke takes the pointer's moves as on the world (`toolReachesGround`, `WorldPointer.h`).

- **Refused** with too many points, with a hole, and as any field is. An area it only touches counts as overlapped (`DrawnAreas::touchRefusal`): nothing snaps in Paint, so flush edges are drawn in the other two.
- **The release** commits the ring the preview shows, wherever the pointer is then, over the interface or outside the window included. Esc drops the stroke, and so does losing the window's focus, since the player hasn't let go.
- **The brush** is in the Drawing Settings (`brushShape`, `brushWidthMeters`), and its limits, step, and keys in `snapping.xml` ([D12](./building-construction-architecture.md#config)). It stays as it was pressed while a stroke is held.

### Menu, strip, panel, and picking

- **Zones menu.** The Growing placeholder becomes Field, enabled. Stockpile and Dumping stay disabled.
- **Mode.** The Drawing Settings keep one mode for each use (`assets::DrawingMode`), Rectangle by default: `foundationMode` and `fieldMode`. A preset sets both. Paint is offered only where `paintPointLimit()` is set.
- **Strip.** The shared mode picker, area, and message, then the row direction. With nothing wrong with the shape, the message reads what it would clear: `Clears 12 berry bushes, 3 trees, 2 rocks, 4 loose items`. `countedByNoun` counts for this, the panel, and the order tools alike, so the most come first and a plant that gives food goes by its own name; piles, crates, and small stones are one count, `loose items`, always last. There is no such line with nothing to clear, for a shape that is refused, or while a chunk under it isn't placed. `FieldTarget::describe` asks `ConstructionSystem::wouldClear`, and `KeptLook` keeps the answer until the outline changes or a second has passed. The material and cost controls show for a foundation only, by `DrawingStatus::use`.
- **Key guide.** `keyGuideContent` takes the use as well as the tool, and adds the Q / E row for a field.
- **Picking.** `FieldSelection` joins the `Selection` variant at the lowest priority, with foundations. The two can't lie under one pointer except on a shared edge, where the foundation wins.
- **Panel.** The name as its title, area, State, Row direction, Turn rows, Rename, and Remove field, which asks for a second click: its button reads Confirm removal until it is pressed or something else is selected. Rename opens a small dialog, since the HUD takes no keyboard focus and a name typed in the panel would set off the hotkeys. State is the row where a foundation's panel says "Clearing site", and a field's lists what is left by kind and count, in the strip's words: `Clearing: 12 berry bushes, 3 trees, 2 rocks`. It says `Clear` when the last whole round found nothing left, goods waiting for ordinary hauling included, and isn't there while a chunk under the field isn't placed. The counts are the last whole round's (`ConstructionSystem::leftOn`); a field no round has been over yet, as one drawn while the game is paused, is looked over by `wouldClear`, in full and once a second for as long as it is selected, until its first round is over. A pile set down just after a round noted its piles can leave the panel at `Clear` for up to two rounds. Under it, `Needs a tool` lists what waits for a tool nobody can use, as a foundation's does. A share of the area would say little: trunks cover so little ground that a field full of trees would read nearly 100% from the start. Crop, a picker, and Seed are as [Crops](./crops.md#what-the-player-is-told) has them (`FieldCropRows`); the Sowing and Growth rows come with sowing and growing.

## Clearing

### One driver

`RegionClearing` (`libs/sim/ecs/systems/RegionClearing.h`) is a class `ConstructionSystem` owns and runs at its own poll. A region goes by the entity it belongs to, and has an outline and a purpose, `MarkedFor`:

```cpp
Left follow(World&, EntityID owner, const FootprintBounds& outline, MarkedFor purpose); // reads its ground
void mark(World&, EntityID owner, std::optional<uint64_t> rootGoalId);                  // marks what that found
void drop(World&, EntityID owner);                                                     // lets go of its marks
```

The purpose settles what is cleared, so there are no settings beside it. A field's is `MarkedFor::Field`; `followField` reads it a tile at a time and marks as it goes ([Rounds over the fields](#rounds-over-the-fields)).

It has four users. One of them, the doorway of a built door, clears loose goods only, has no root goal, and takes what `DoorSystem` says reaches into it, going by the ground a thing is drawn on and not by its position. What goes for the other three is in [Area clearing](../design/game-systems/world/area-clearing.md#parameters):

| Parameter | Foundation | Part of a floor taken up | Field |
|---|---|---|---|
| Clears | Everything | Loose only, never a plant | Everything |
| Reach | Body, as now: nothing may overhang a floor | Not asked | Position, as the spec's requirement reads |
| Release | Whole region | Whole region | Whole region: `isClear`, from the counts of its last round |
| Groundcover | Bared by `ConstructionSystem::bareSites` as building starts | Not asked | Left. The driver never touches it |
| Loose goods | All but what the blueprint still needs | All | All but what a storage container would take |

A pile or a crate is in a region by its position, for every user but a doorway. A crate bound for a spot inside the region is left alone. One in somebody's arms, whose `Location` is still where it was lifted, counts only while its carrier is taking it off for this very mark, so the region waits until it is down.

**What it holds.** For sites, parts of floors, and doorways it reads the ground in full at each poll, and keeps only what that found. A list kept from poll to poll has one large risk, a change missed that never heals, and ground this small doesn't pay for it. All the reads of one poll share a walk over the piles and crates. A field can cover hectares, so only a tile of it is read in one update.

**Loose goods are judged on every pass.** A stone starts to be in the way when the blueprint has enough stone, and a pile when the last container with room fills or is packed up, and neither changes anything on the ground.

**What storage would take.** `storageFor` and `containerTakes` answer only for a `UniqueItem`, so for ordinary goods they always say no. A thing somebody owns is still asked through `storageFor`. For everything else `storageTaking` answers by definition: is there a storage container near enough that somebody will haul the pile to it (50 m, or the work distance for one short of its minimum: `isInHaulingReach`) that is set down, shared, set to take this item, and has somewhere to stand beside it, with `storageRoomFor` (`libs/sim/ecs/StoreOrDrop.h`) above nothing. For both, the nav mesh must join the ground the thing lies on to a spot the container is used from, or goods that only a container across a river takes would lie there for good and hold the whole field up. That compares component labels, with no route search. The labels read walls as open, so a container shut in by built walls or a locked door still counts, and goods that only such a one takes stay on the field and hold it up. And the work table must let somebody stock goods of that kind (`AIDecisionSystem::carryingForbidden`, asked once a kind in each look at a tile); a colony of nobody counts as letting them. When nobody may, the goods are marked and carried off as other hauling, and the marks go once somebody may again. Goods that storage will get are left to ordinary hauling, as the spec asks; the rest get a carry-off mark to the nearest ground outside.

### Two answers for a whole region

A foundation needs two, and they gate different things today:

- **Nothing standing**: no harvestable thing left, and every chunk under it placed (`Left::nothingStanding`). Until then the site is Clearing and no materials come.
- **Nothing loose**: no goods left to carry off. Materials go on arriving meanwhile, and only the start of building waits.

The driver gives both, and `decideConstructionPhase` reads them as it does now. A part of a floor asks only the second.

### What is in the way, with no grid

No strip of a field is begun until all of it is clear (`RegionClearing::isClear`). What the strips are cut round is a finer question, as a trunk outside takes ground on the field too, and something can land there while somebody works. Nothing is stored about which ground that is. Each tile of a field leaves a list of what is in the way on it as its round reads it (`groundTaken`, below), and the strips are cut round that ([Ground state and strips](./ground-state-and-strips.md#keeping-them)). Work on a half metre looks at the ground itself once more as it gets there, since the list is up to a round old.

The list has **everything** in the way, never only what is marked: a trunk outside the field leaning over its edge, and a pile waiting for a hauler, are both in the way though the field marks neither. A thing takes the ground under its collision outline, or its position alone if it blocks nothing. This is exact and needs no cells or sampling.

A tree standing outside is never felled by the field, and nothing gets tilled under it.

### Rounds over the fields

A field's box, in its outline's own millimetres, is cut into tiles of 20 m. Each update that is no poll of the sites looks at up to three tiles (`ConstructionSystem::kTilesPerUpdate`) and matches their marks at once, over all fields in id order, however many and large they are. It stops after the first that had to be read from the ground, or had spots to set things down on looked for, so no update has two of the dear ones. A tile runs up to its far edges and doesn't hold them, but for the last of a row or a column, which takes in the box's edge and may be a metre longer, so nothing is missed or found twice. Squares and not bands, because a band is as long as the field is wide.

- **Counted, never timed.** How far an update gets goes by what had to be done and never by the time it took, so every machine makes the same marks at the same updates. At 1x about 10,800 m2 of tiles go by in half a second where nothing changed, so ten hectares take some 5 s. Where every tile is read, as in a new field's first round, it is 3,600 m2: one hectare takes some 1.5 s and ten hectares some 14. A round is over with its last tile, and the next begins at the poll after, so small fields are looked over once a poll. A long thin field lying askew has many tiles that hold none of it, and takes longer than its area says.
- **What is placed is kept until it may have changed.** Most of a tile's cost is reading the placement index and working out what each body blocks, and most rounds nothing there has moved. So each tile keeps what it found there, with the versions it was read from (`RegionClearing::ReadFrom`): the index of every chunk something could reach it from, whether that chunk's flora is placed, the asset definitions, and the installed furniture. These are compared whole, and with any of them different the tile is read again in full. Whatever a read comes to depend on besides belongs in there. A chunk has one version for its 512 m, so a tree felled anywhere on it would have every tile read: the removals the executor logs are followed, and one that stood too far off to reach a tile, or that no tile reads, as grass, moves that tile's version on past it. What has no version is read every time: loose goods, whether storage takes them, and spawned plants, whose list doesn't tell of one changed in place. Index versions come from a counter all threads share, so their numbers differ between two runs of one game; only whether one is still the same is asked. A read never changes what is found, but the update's looking stops after it, so what causes one must be the simulation's own: a chunk not placed for `GroundScope::Simulation` counts with no version, or the camera coming near would have a tile read.
- **Marks are matched when something they go by changed**: what stands or lies there and where it goes, the root goal, `MarkRegistry::version`, or another tile of the field, since two can share a mark.
- **Every tile is looked at each round all the same.** What a look finds new is marked in the same call, and where nothing changed the marks are left alone. The spawned ones have no index by place, so each tile passes over all of them by their boxes. A thing felled after its tile was read had its mark settled by the cut, or loses it the next round; one set down there is found the next round. So a round needn't begin again when what stands on the ground changes.
- **Piles and crates are the exception.** There is no list of them by place, and a walk over thousands for each tile would cost more than the tile. They are noted once, in the poll the round begins with, and each is asked again as its tile comes: one that has moved or gone is passed over, and what it is and who sees to it are read then. The note is the round's own. `wouldClear` walks them afresh whenever the player draws, and with one list between them the marks would hang on the pointer, which no replay has.
- **Marks by tile.** `MarkRegistry::keepRegion` takes the number of the part a list is for, and lets go only of that part's marks. Marks go by place, to 10 cm, so two things either side of a tile line can share one: it stays while either tile holds a thing there, and names one crate until that crate is gone. Two fields or sites with a crate each at the line between them share one the same way: the second leaves the mark to the first's crate, and makes its own once that is gone. So making a new field's marks and goals is spread as the reading is.
- **Ground taken** (`groundTaken`). With its marks each tile leaves a list of what is in the way of work there, whoever is to clear it: the collision outline of whatever blocks, bodies leaning in from outside included, and the bare position of plants, loose goods, and crates that are set down. What was placed or installed comes first, then spawned plants and loose goods. Its revision moves only when the list does, and a tile not yet read, or with a chunk not yet placed that something could lean in from, is unknown. It is up to a round old.
- **The counts** (`leftOn`) add up over a round and are given when it closes. They take in what blocks the field and can't be cleared, as a BigRock, for which no mark is made. The strip's `Clears` while one is drawn (`wouldClear`) lists the same, so the player learns of a rock before the field is held up by it. `isClear` is that they are nothing. A chunk not yet placed leaves the field not known.
- **Another outline** lets go of the field's marks and begins again. Nothing changes one yet; Modify for fields may want to keep the marks that stay on it.

**Who runs it.** `ConstructionSystem` (58). At its poll every 10 updates a site's ground is read, its root goal made, and its marks put under that, all in one update, as before. A system of its own would need two counters kept in step, and a new site's root goal is made only after its ground is judged.

Some moments can't wait for the poll, and there the ground is read afresh: `startSuppliedSites` when a site's last material arrives, and `followReshapedFoundation` after a reshape. (`openHostedSites` opens walls and openings only, which have no ground to read.)

### Marks and set-down spots

`keepRegion` is called at every poll for a site, a part of a floor, and a doorway. For a field it is called with a tile only when something its marks go by changed since that tile's last call ([Rounds over the fields](#rounds-over-the-fields)).

A spot is found by `GroundOffSites` as now, off one list of ground kept clear: every unbuilt foundation, every floor being taken up, and every field. All of a region's spots are found again when the structures' version, the fields' `outlinesVersion()`, or the closed doors' revision (`closedDoorsRevision`) moves. Each tile of a field keeps what those were when its own spots were found. With one record for a whole poll, a foundation committed after a tile was read and before the next poll would count as seen, and a stone's spot would stay under it. The outlines to keep off are made ready once and used by every tile until one of the three moves. A thing for which no spot was found is tried again when the nav mesh's epoch moves too. These are today's triggers with fields added. `PlacementSystem` keeps to the same grounds, with one field left out: the one a thing is let go of on. A load carried off and a crate keep off that one too where they are let go of within half a metre of its edge, since a carrier can stop short of the spot beside the field. Gear laid by doesn't: it stays by its sleeper. So goods dropped by a passer-by land off a field, goods cut on it stay there until they are hauled or carried off, and gear laid by to sleep on a field lies beside its sleeper. The clearing leaves that gear alone. An install ordered before the field was drawn still goes ahead.

### Keeping it clear

A field is a region for as long as it exists. When a plant comes up on it or somebody sets a thing down, the next round finds one candidate more, and that one thing gets a mark. Nothing else is needed, and movers never appear in the scan. Narrowing this for tilled and sown ground waits for wild plant spread, since no plant comes up by itself before then.

Removing a field drops the region, its goal, and its entity. A mark the player also placed by hand stays the player's, as `releaseRegion` does today, and what was felled stays felled.

### The root goal

`ConstructionSystem::lookOverNextTile` makes the field's root goal if there is none, looks at one tile, and puts its marks under the goal; `lookOverTiles` calls it up to three times an update. The goal is `Blocked` for good, since nobody does it themselves. With a crop picked it also keeps a goal for the crop's seed under the root (`keepSeedGoal`, [Gathering the first seed](./crops.md#gathering-the-first-seed)). `removeField` calls `letGoOf`, so marks, goal, and the work under way end in the same call. There is no system for fields alone; it would hold no state and need its order kept against this one's.

## What a colonist sees

Each thing left is a mark, and a mark is a goal of its own, so several colonists clear one field and no two go for one tree. No new chain or query is needed: `chop_marked`, `harvest_marked`, `mine_marked`, `carry_off_marked`, and `carry_off_crate` (`assets/config/work/orders.xml`) do the work.

What is new is a root: a goal of `GoalType::Field`, and `assets::WorkRoot::Field`, named `field` in XML. Each marked entry has one more line:

```xml
<text root="field" label="Clearing {source} from field"/>
```

**Rows.** The Clear site row matches these entries only under `root="build"`, so under a field they fall where the player's own marks do: Fell trees, Mine, Gather plants, and Hauling, and Foraging for a plant whose yield is food. That is what [Farming, Work types](../design/game-systems/world/farming.md#work-types) asks. `tree.xml` doesn't change. 

Three places take care:

- `AIDecisionSystem::mayCarry` allows an item if carrying is allowed under any root kind. A field's root takes no goods, so it is left out of that loop, or switching storage hauling off would stop working. `rootNeed` answers for its crop's seed and nothing else, so that colonists know how much to gather. Nothing is delivered to a field even so.
- `MarkedPlaceGroup` sorts marks by what they clear for (`MarkedFor`). A field's marks have a parent that isn't a Deconstruct goal, so `markedFor` would file them as `BuildSite`, though they fall under other rows with other priorities. So the goal carries its purpose, `MarkedFor::Field` for these.
- Region marks rank by the distance to one point inside the region. That suits a hut. In a field hundreds of metres across it would send a colonist past near trees, so a field's marks rank by the thing's own place, as the player's do.

Field marks earn no mark bonus, as a site's and a floor removal's don't (`markBonusOf`); of the regions only a doorway's earn one. A colonist only cuts what they remember seeing. A field is drawn on explored ground, so somebody usually does; where nobody living does, the mark waits as unseen and its badge says so.

**The region on a goal.** Each region mark's goal names the region's owner entity (`MarkedThing::region`), and its readers ask only whether there is one. With a copy of the outline instead, a thousand marks in a field of 1,000 points would hold a million points and hash them all. The checksum loses nothing: outlines are hashed already, with the foundations, removals, walls, and openings they belong to.

## Recorder, checksum, and later a save

`PlayerState` gains the fields by id, and `OrderRecorder` writes the difference:

| Line | Carries |
|---|---|
| `field` | the frame's origin, ring in millimetres there, row direction |
| `field_rows` | field, direction |
| `field_crop` | field, and the plant's definition, or nothing for no crop |
| `field_name` | field, name |
| `field_remove` | field |

A place goes back to its millimetres only to within one, so the `field` line carries the ring itself. The other lines name the field by two corners in a row, as a floor is named.

A replay goes through the same function as the tool, `judgeGround` included, and a refused line says why.

The checksum gets a part of its own, `ChecksumPart::Fields`: every record, in id order, and the next number. What the driver holds is worked out from the world, so it isn't hashed, but its marks and goals already are. Everything it decides comes from simulation state in a fixed order. Whether a chunk is placed is asked at `GroundScope::Simulation`, so where the camera is never changes a mark.

There is no save yet. When there is, a field is its record, the frame saved with it as a structure's is. Its entity, hold, goal, and marks are made again on loading.

Where a round stands decides at which update a mark is made, and so its goal's id. A replay starts with the world and comes to the same place by itself. A save that is to go on exactly as the game it was taken from would have to keep that too: the updates since the last poll, the field and tile that come next, the piles and crates noted for the round, and for each tile what its spots were found by and whether it is to be read again. Without them every field is looked over from its first tile, which ends in the same marks under other ids. The counts so far are for the panel alone.

## Cost

| Work | When | What could be slow |
|---|---|---|
| Overlap, ground, and shape checks | Each pointer move that changes the shape | Crossing tests on 1,000 points; the nav check over hectares |
| Counts for the strip | When the previewed outline changes | A rectangle dragged over hectares of forest |
| First scan | Once a field, in the first round after it is drawn | A tile's marks and goals at once, some 170 in thick growth |
| Rounds | Every update but the polls | Up to three tiles, one at most of them read from the ground or with spots looked for: its placed things, the list of piles run through, the loose goods' questions, and its marks |
| Piles and crates noted | At the poll a round begins with | The walk over every one in the world |
| Set-down spots | When the structures, the fields, or a lock change | Each loose thing on the tile, and how many outlines are kept clear. A corner costs little: `GroundOffSites` keeps a box round every few edges, takes the spots nearest first, and checks each against only the edges near it |
| Decisions | Each colonist's | Marks are read nearest first and stop early (`offerMarkedWork`), but no run with a whole field of them has been measured |
| Memory | While the field exists | The chunks it holds. The flat map's measured 3 to 22 MB each ([World coordinates, 9.4](./world-coordinates.md#94-what-it-costs)) |
| Drawing | Each frame | Filling a large outline; row lines |

Benchmarks to write, in `sim-benchmarks`:

- `RegionClearing.bench.cpp`, written: `BM_FieldClearing` gives the dearest single tile of a round over 600, 5,000, and 20,000 m2 of thick growth, with no piles and with 3,000, and over 5,000 m2 with an outline of 300 corners and with 300 spawned plants in the world: with nothing changed, with a tree felled far off and with one felled on the field, with every spot found again, and new. A field's work is to stay under about 0.5 ms in any one update, which takes one tile that is read or has spots found, and up to two that aren't before it, or three that aren't. On an idle machine (2027-01-01) a tile takes 0.01 to 0.03 ms with nothing changed or a tree felled far off, and 0.08 ms over 300 piles close together; 0.15 to 0.3 ms for the tile a tree was felled on. Only what comes once goes over, each time for one tile: a tile read for the first time (0.6 ms in a field of 5,000 m2, 0.9 in one of 20,000, 1.1 with 300 corners, 1.2 over the piles), and spots found again with 300 corners (0.6 ms) or over the piles (0.7 ms).
- In `AIDecision.bench.cpp`: eight colonists choosing work with 5,000 region marks, against the same number of player marks.
- `SnapEngine` with 1,000-point neighbours, beside the shapes it is tested on now.

If the counts are too slow to follow a drag, they count one chunk after another and the strip shows them when all are in.

## When things go wrong

- **Far from every colonist.** Work is offered within 2 km (`kWorkDistanceLimitMeters`), so nothing happens until somebody is nearer. The field and its marks stay, and its hold keeps the ground loaded.
- **Over a chunk that isn't loaded.** Explored ground can lie in one. The camera is there to draw it, so it is on its way. Until then the counts are left out of the strip, since a wrong number is worse than none. The commit isn't held up: the hold starts, and each chunk is scanned when it is placed.
- **A wild plant comes back.** The next round reads its tile, and that plant gets one mark. Plants taken out stay out for the session when a chunk loads again, because `PlacementExecutor` remembers what was removed.
- **Explored, but no colonist has been near.** Refused with its own reason ([Ground a field may have](#ground-a-field-may-have)).
- **Storage fills while a field's logs lie on it.** The next round finds nowhere takes them and marks them to be carried off. If room comes back first, the marks go and hauling has them again. A load already lifted is carried on.
- **Across a chunk edge.** The outline belongs to the field's frame, not to a chunk. `WorldGrid::chunksCovering` lists the chunks, each thing belongs to one, and a trunk on the border is found in its own chunk through the scan reach.
- **Near a pole.** Within 50 km the tool refuses. Just outside, the frame at the field and `chunksCovering` work as they do for buildings.
- **A thing nobody can remove.** No path, no tool, or no ground to set it down on: its mark waits with the reason it has today, the rest of the field is cleared, and none of it is worked until the thing is gone. A rock no order takes has no mark, and is counted all the same.
- **A field drawn while a colonist carries goods across it.** They finish. What they set down on it is marked in the next round.
- **A replay or a dev verb over changed ground.** The commit is refused with the tool's own reason.

## What the next steps attach to

- **Step 2** cuts strips round `RegionClearing::groundTaken`, and looks at the ground again as they are worked ([Ground state and strips](./ground-state-and-strips.md)). Its remembered ground states are a new store read by place, and `Uncleared` stays derived from the driver. The Till goal hangs under the field's root goal, and uses its row direction and frame.
- **Step 3** needs nothing from here but a field's place.
- **Modify for fields**, its own item after Paint, gives `FieldTarget` its `AreaModify`, the store a `reshape` that keeps the frame, and the recorder a line for the new outline. The driver already follows a changed outline, since foundations change theirs.
- **Step 4** adds sowing, with a Sow goal beside Till. `StripSystem` keeps each field's seed credit, and the crop's row spacing replaces the 1 m default ([Crops](./crops.md)).

## Build order

Each item merges alone and leaves the game working. The first four stay out of `ConstructionSystem.cpp`.

### 1. Snap to a list of shapes, and split out the outline rules

**Pure refactor.** The polygon half of snapping reads `SnapShapes`, and `OutlineRules` comes out of `ConstructionValidator`. No player sees a change.

- **Files:** in `libs/sim/construction/`, new `SnapShapes.h/.cpp` and `OutlineRules.h/.cpp`; `SnapEngine`, `SnapGuidesDetail`, `SnapLengthsDetail`, `RectangleSnap`, `ConstructionValidator`, `ItemSnap.cpp`, their tests, and `SnapTestFixtures.h`. `libs/sim/CMakeLists.txt`. Callers: `DrawingSystem.cpp/.h`, `DrawingFeedback.h`, `dev/DevCommandHandler.cpp`, `dev/DevWorldRefusal.cpp`.
- **Tests:** the existing snap, guide, length, rectangle, and validator tests with only their setup changed. New ones for `OutlineRules` at 1,000 points, and for ties between shapes keeping their order.
- **Benchmark:** snapping beside 1,000-point shapes.
- **Depends on:** nothing.

### 2. Put foundations behind the area target

**Pure refactor.** `AreaTarget` and `FoundationTarget`; `ToolKind` loses the foundation's names; the drawing mode is kept for each use.

- **Files:** in `world/construction/`, new `AreaTarget.h/.cpp` (with `AreaModify`), `FoundationTarget.h/.cpp`, and `FoundationSizing.h/.cpp`; `DrawingSystem`, `DrawingFeedback`, `DrawingStatusHint`, `KeyGuideVisibility`, and their tests. `world/WorldPointer`, `GameScene.cpp`, `ui/GameUI`, `ui/views/ConstructionConfigStrip`, `ui/views/DrawingKeyGuide`, `dev/DrawingStateJson`, `dev/DevCommandHandler`, `dev/TestBase.cpp`, `world/recording/OrderReplay.cpp`, `headless/MadeUpWork.cpp`, `scenes/SceneLayout.test.cpp`, `scenes/settings/SettingsScene.cpp`, `UserSettings`. `libs/assets/assets/ConstructionRegistry`, `assets/config/construction/snapping.xml`, `libs/sim/construction/SnapLengths.test.cpp`. `apps/world-sim/CMakeLists.txt`. Docs that name the old tools and setting: `docs/technical/building-construction-architecture.md`, `docs/testing/README.md`, and scenarios 03 and 20.
- **Tests:** the existing drawing tests, unchanged in intent, and `AreaTarget.test.cpp`, the shared gestures over a target that is no foundation. Scenarios 03, 20, and 30.
- **Benchmark:** none; it runs only while drawing.
- **Depends on:** 1.

### 3. Fields as data

The store, the entity and its hold, the ground rules, `DrawnAreas` with overlap refused both ways, installing refused on a field, the recorder, the checksum, and a dev verb that makes a field. Nothing for the player yet.

- **Files:** new `libs/sim/fields/FieldStore.h/.cpp`, `FieldEntity.h/.cpp`, `FieldGround.h/.cpp` (`judgeGround`), and `FieldConfig.h/.cpp`; new `libs/sim/construction/DrawnAreas.h/.cpp`, `libs/sim/ecs/components/FieldArea.h`, `assets/config/fields/fields.xml`. `libs/world/world/chunk/HoldKind.h`, `libs/sim/ecs/ChunkHolding.h/.cpp`, `libs/sim/ecs/SimulationChecksum.h/.cpp`, `libs/sim/ecs/systems/NavigationSystem.h/.cpp`, `libs/sim/construction/ItemClearance.h/.cpp`, `libs/sim/CMakeLists.txt`. In `apps/world-sim/scenes/game/`: `world/GameSimulation`, `world/construction/FoundationTarget`, `world/placement/PlacementSystem`, `world/recording/PlayerState`, `OrderRecorder`, `OrderReplay`, and `RecordedGame`, `dev/DevCommandHandler`, `dev/DevWorldRefusal`, `dev/GroundRefusal`, `dev/ConstructionStateJson`, and `dev/ChunkMemoryJson.cpp`, whose list of names is sized by `kHoldKindCount`. `libs/sim/construction/BuildableGround.h/.cpp` and `OutlineRules.h/.cpp`. The config's way in: `scenes/loading/GameConfig` and `GameLoadingScene.cpp`, `GameWorldState.h`, `GameScene.cpp`, `headless/HeadlessGame`. `dev/TestBase.cpp`, which commits foundations.
- **Tests:** ring and name rules; overlap by edge, corner, and area, in both directions, across frames and beside a pole's limit; water and unmeshed ground told apart; a field accepted over an installed item, and an item refused on a field; an install ordered before the field still going ahead; a recorded ring that comes back to the same millimetres; record, replay, and checksum for every line; chunks held and given back.
- **Benchmark:** none.
- **Depends on:** 2.

### 4. Draw a field

Rectangle and Freeform; row direction; the Zones entry, strip, key guide, picking, panel, and look. A field can be drawn, named, turned, and removed. Nobody clears it yet.

- **Files:** new `world/construction/FieldTarget.h/.cpp`, `FieldGeometryCache.h/.cpp`, `FieldRowHandle.h/.cpp`, and `RowDirection.h/.cpp`, and `ui/dialogs/RenameFieldDialog.h/.cpp`. `AreaTarget.h`, `FoundationTarget`, `DrawingSystem`, `DrawingFeedback`, `DrawingStatusHint`, `GameScene.cpp`, `ui/GameUI`, `ui/views/GameplayBar`, `ConstructionConfigStrip`, `DrawingKeyGuide`, and `EntityInfoView`, `ui/models/EntityInfoModel`, `ui/adapters/SelectionAdapter`, `world/selection/SelectionTypes.h`, `SelectionSystem`, and `LiveSelection`, `dev/DrawingStateJson`, `UserSettings`, `scenes/settings/SettingsScene.cpp`, `scenes/SceneLayout.test.cpp`, `assets/config/construction/rendering.xml` and `snapping.xml` with `ConstructionRegistry` and `ConfigValidator`, `assets/config/fields/fields.xml` with `FieldConfig`, `libs/sim/construction/SnapShapes`, `libs/sim/ecs/systems/NavigationSystem` for a point nobody has been near, `apps/world-sim/CMakeLists.txt`.
- **Tests:** each refusal and its words; row direction by longest edge and by keys; no Modify offered; drawing flush to a turned foundation. A new scenario, "Draw a field".
- **Benchmark:** a perf capture with a field of several hectares in view, when the machine is idle.
- **Depends on:** 3.

### 5. One clearing driver

**Refactor**, with foundations, floor removals, and doorways its only users. `RegionClearing` replaces the scan and marking code in `ConstructionSystem`, with every checksum as it was; then mark goals stop carrying outlines, which changes how goals hash. Players see the same clearing.

Keeping what was read and reading again only what changed was planned here; [rounds over the fields](#rounds-over-the-fields) took its place. What is in the way of work, and not only what is to be cleared, was left to the strips, the first to need it.

- **Files:** new `libs/sim/ecs/systems/RegionClearing.h/.cpp` and its bench. `libs/sim/ecs/systems/ConstructionSystem.h/.cpp`, `libs/sim/ecs/MarkRegistry.h/.cpp`, `GoalTaskRegistry.h/.cpp`, `SimulationChecksum.cpp`, `libs/sim/CMakeLists.txt`, and the tests that build a `MarkedThing`.
- **Tests:** the existing `ConstructionClearing`, `MarkedWork`, and `MarkRegistry` tests keep their intent, and each step's checksum equals the old code's. Covered: materials arriving while loose goods lie on a site; a stone marked once the blueprint needs no more; spots found again after a door locks; a floor removal that leaves plants alone.
- **Benchmark:** `RegionClearing.bench.cpp`, the old scan against the new for 1 and 10 sites with up to 2,000 piles.
- **Depends on:** the hauling work (WOR-1862, hauling priority) being in main. Not on 1 to 4.

### 6. Colonists clear fields

The field's region and root, the work texts, ranking by each thing's place, set-down spots off fields, the counts in the strip, and what is left in the panel.

- **Files:** `libs/sim/ecs/WhereItGoes.h/.cpp` for storage asked by definition, `GroundOffSites.h/.cpp`, `RegionClearing`, `ConstructionSystem`, `GoalTaskRegistry`, `MarkRegistry`, `GoalWorkRow.cpp`, `WorkRowStats.cpp`, `WorkRowNeeds.cpp`, `SimulationChecksum.cpp` for the new goal type, `systems/ChainOptions.cpp`, `libs/sim/fields/FieldStore` and `FieldEntity`, `systems/RegionClearing.bench.cpp` and `AIDecision.bench.cpp`. `libs/assets/assets/Entries.h` and `EntryLoading.h`. `assets/config/work/orders.xml`, and the nouns of the plants that give food in `assets/world/flora/`. In `apps/world-sim/scenes/game/`: new `world/CountedNouns.h/.cpp` and `world/construction/FieldClearing.h/.cpp`; `world/GameSimulation`, `world/placement/PlacementSystem`, `world/orders/OrderTool`, `world/construction/AreaTarget.h`, `FieldTarget`, `FoundationTarget`, `DrawingSystem`, and `DrawingStatusHint`, `ui/views/ConstructionConfigStrip`, `ui/adapters/SelectionAdapter`, `ui/models/EntityInfoModel`, `world/recording/OrderRecorder.cpp`.
- **Tests:** each kind of thing gets the mark and the row it should, and nothing else does; ordinary goods storage takes are left to hauling and the rest carried off, each turning into the other as a container fills or empties; what comes back makes one mark; removing a field releases its marks; nothing is dropped on a field from outside; what the strip and the panel read. The scenario is [Clear a field](../testing/scenarios/62-clear-a-field.md).
- **Benchmark:** a pass over fields of several sizes, and decisions with a field's marks against as many of the player's.
- **Depends on:** 3 for the store, 4 for the strip and panel, and 5 for the driver.

Items 5 and 1 to 4 can go side by side. [Paint for fields](#paint) followed as its own item after 4, and Modify for fields comes after that.

## Calls made in this design

Made here on 2026-12-27 from how foundations already work. They are not the owner's words.

- The panel lists what is left to clear, by kind and count, in the State row.
- A placed field always shows its outline and a faint fill, as an unbuilt foundation does. Its row lines show while it is selected or a field is being drawn.
- A field may be drawn over an installed item, as a foundation may. The item stays where it is until WOR-1231 (uninstall a placed item back into its packaged form) lets colonists move it out.
