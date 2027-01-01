# Building & Construction

---

## Design Pillars

1. **Freeform, not grid-bound.** Buildings are drawn polygons on the map with no relation to terrain tiles. Straight lines only.
2. **Real-world construction order.** Foundation first, then walls, then openings. Each step is a blueprint that colonists supply with materials and then build with work.
3. **Materials matter.** Every structure is made *of* something, and the material drives appearance, insulation, flammability, beauty, hit points, movement speed (floors), cost, and work. All material data is config-driven.
4. **Work builds things, not materials.** Materials are a prerequisite. Construction progress comes from colonist work at the site, and the visuals literally render work invested.
5. **Procedural vector visuals.** Foundations and walls are procedurally drawn from material definitions. Doors and windows are parameterized vector assets that take their own thickness and adapt to the wall's material.
6. **Pathfinding-sound geometry.** The shape constraints exist for pathfinding. World entities must never get stuck in odd little pockets (the classic bait-an-enemy-into-a-gap exploit). Every gap the construction tools can produce is either fully sealed or wide enough to path through. Nothing in between.

## Units

All user-facing and config distances are real-world units: meters and square meters. Tiles are a rendering concept for terrain backgrounds, not a gameplay unit. No config value, readout, or constraint is expressed in tiles.

## Concepts

| Term | Meaning |
|------|---------|
| **Foundation** | A drawn polygon that becomes the buildable surface for a building. Required before any walls. |
| **Wall** | A drawn line (chain of segments) on a foundation. Has material and thickness. |
| **Opening** | A door or window placed on a wall. |
| **Room** | An enclosed region bounded entirely by built walls. Detected automatically, inspected via the rooms overlay. |
| **Blueprint** | Any structure that has been drawn but not yet built. A blueprint foundation shows as a ghost, and a blueprint wall, door, or window as a wireframe of the finished thing ([Wall look](./wall-look.md#blueprints)). Generates hauling and build tasks. |
| **Segment** | The span of wall between two junctions or endpoints. The unit of wall selection, demolition, and retrofit. |
| **Pathing clearance** | The config constant defining the minimum gap a world entity needs to pass through. Every distance constraint derives from it. |

---

## Foundations

### Purpose

A foundation is required to build a building, as in the real world. Terrain is flat (no height shown during gameplay, like RimWorld), so foundations are not about leveling; they are the structural prerequisite and the floor. The foundation material is the visible floor surface and contributes look, insulation, flammability, and beauty to the building and its rooms.

Floor surfaces also affect movement speed. Every surface a mover walks on has a speed modifier: the terrain's from its ground ([Biome ground covers](../../features/game-view/biome-ground-covers.md#movement-speed-modifiers): Rock 1.05 down to Mud 0.55, wading 0.50), a built foundation's from its material (Wood 1.15, faster than any ground). A built foundation wins over the ground under it, so a Wood floor laid over Sand walks at 1.15, not at Sand's 0.75.

Flooring overlays (a different surface laid on top of the foundation) are out of scope; foundation material is what you walk on.

### Materials

**Wood** and **stone**. A foundation is one material throughout; no mixed-material foundations. Each material defines, in config:

- Material cost per m²
- Work per m²
- Hit points per m² (structure HP)
- Insulation value
- Flammability
- Beauty contribution
- Movement speed modifier
- Visual pattern (procedural fill: plank direction and joints for wood, slab/course layout for stone)

### Drawing

Foundations are drawn with the [Drawing system](./drawing-system.md) in Rectangle or Freeform, never Paint, and Rectangle is what a new player meets. Their snap geometry is foundations (blueprints included), fields, zones, stockpiles, and paths, as the [uses table](./drawing-system.md#uses) gives it.

Select Foundation in the Build menu: it opens in the foundation's mode from Drawing Settings, Rectangle until the player picks another. The config strip adds material choices and a live cost readout ([Config strip](#config-strip)). Material is picked before drawing, and the ghost renders in that material's blueprint style.

Committing the shape (Rectangle's second corner, Freeform's close) creates the foundation blueprint. A shape over an existing foundation, or over any other area (a field, a zone, a stockpile, a path), is invalid; a foundation grows through [Modify](#editing-modify). The shape constraints apply to every drawn shape: an invalid one previews red with its reason and the commit is refused.

### Shape Constraints

**Why these exist:** pathfinding. Without them, freeform drawing produces slivers, knife-edge corners, and near-touching edges, exactly the pockets that trap wandering entities and enable bait exploits. The constraints guarantee that everything the tools produce is either solid and closed, or open by at least the pathing clearance.

All values live in the external construction config (see Config surface), so tuning never touches code. The pathing clearance constant (**0.7 m**, a colonist body plus working room) is the root from which the distance constraints derive. Clearance assumes colonists; larger animals are not sized for here. Violations colorize the preview red and block the click.

| Constraint | Rule | Value |
|------------|------|------------------|
| Minimum corner angle | No knife-edge corners | 30° |
| Minimum point spacing | Adjacent vertices can't be too close | 0.5 m |
| Minimum segment clearance | Non-adjacent edges of the same polygon can't pass closer than pathing clearance (no slivers) | 1.0 m |
| Self-intersection | Forbidden | — |
| Minimum points | A volume needs three | 3 |
| Maximum points | Soft cap to keep shapes sane | 32 |
| Minimum area | No micro-foundations | 4 m² |
| Clearance to other foundations | Either snapped exactly edge-to-edge (zero gap) or at least pathing clearance apart. Never a sliver between buildings. A gap or an overlap of 50 mm or less is closed as it is drawn, so foundations facing a little differently still meet: a Rectangle turns to face as its neighbour does, up to 3°, and between two that differ slightly each side is laid along its own. Two that touch must part at 30° or more, whether they touch along an edge or at one point | 1.0 m |
| Holes | Allowed: foundations closing a ring round open ground become one foundation round a courtyard. A courtyard's edges and corners keep the rules of the outer edge, its corners on both sides, the floor's and the open ground's. Between it and the outer edge, between two courtyards, and across it, edges keep the segment clearance, no two edges touch at a point, and it holds at least the minimum area of open ground. Its ground is not part of the foundation's area | 1.0 m, 4 m² |
| Joined outline | A foundation is judged with every one of its material it touches along an edge, blueprint or built, as the one foundation they [become](#foundations-that-touch): every rule above but the maximum points, which is for one drawing, holds for the joined outline too | the same |
| Reach | A building, everything that touches included, stays within 2 km of where it was begun | 2 km |
| Terrain | Buildable ground only (no water, and that includes a stream narrow enough for colonists to wade across: nothing is built in a stream, so walls, stations, and storage refuse it too). Trees, rocks, and loose items don't block placement; they generate clear tasks. Nothing is built within 50 km of either pole, furniture included; the tools say "the ground is unbuildable". | — |

What a foundation is refused for because of the ones it touches, each shown red beside the pointer as it is drawn, so nothing is placed that could not be joined later:

| Reason shown | When |
|---|---|
| "would meet itself at one point" | The joined outline would touch itself at a corner, as a ring closed corner to corner does |
| "open ground inside too small" | The joined foundations would close round less than the minimum area |
| "too far from where the building began" | The joined building would reach past 2 km |
| "corner too tight once joined" | A corner under 30° where the two meet, or a wedge under 30° of open ground between them, though they touch at one point only |
| "edges too close once joined" | The two touch along less than 1.0 m, or an edge is set back less than 1.0 m from its neighbour's |
| "area too large once joined" | Over the maximum area together |

Concave shapes are fine. L-shapes, U-shapes, long halls: all valid as long as the constraints hold.

### Obstacles: Auto-Clear

Drawing over trees, rocks, or loose items is allowed. A foundation clears its footprint with [Area clearing](./area-clearing.md), the clear-area behaviour fields, dumping zones, and paths share, through the ordinary task system (chop, mine, haul away). A foundation sets it this way:

- Region: the footprint, with anything standing outside whose body, as colonists walk round it, reaches over the edge, such as a trunk over it. A tree whose trunk stops short of the edge stays, whatever its crown hangs over.
- Release: the whole region. Foundation hauling and building begin only after the footprint is clear.
- Groundcover: bared. As construction starts, groundcover still on the footprint is removed with nothing to show for it.
- Yield and kept: the shared policy ([Area clearing](./area-clearing.md#yield)), keeping nothing. What is cut lies where it stood. What the build can use is delivered to it; anything else is a task of its own, carried to the nearest ground outside the footprint. That can go on while materials arrive, and building waits for it.
- Checks: the footprint is not assumed to stay clear. Until it is built, the blueprint is a [keep-clear area](./area-clearing.md#keep-clear-areas): a plant or item that arrives gets a clear order for that one thing. Build work also checks the footprint before starting and before each stretch of work, and does not start or continue while a colonist the player controls stands in it; any other mover in it is stepped out to the nearest ground outside, the way colonists step out of a finishing wall. Once built, the floor is the barrier and the keep-clear behavior ends.

The blueprint shows badges for outstanding clear work.

### Lifecycle

```
Drawn → Blueprint (editable) → Materials delivered → Under construction → Built
```

1. **Blueprint.** Selectable, has an info panel (material, area, cost, work estimate, clear-task status). Its shape changes only through [Modify](#editing-modify); there is no vertex dragging. While no build work has been done on it, it can be cancelled: it is removed at once and any delivered materials drop at the site. Once any work has been done it is demolished instead, like a built structure (see [Cancellation](#construction-loop-shared)).
2. **Materials delivered.** The blueprint advertises material needs; colonists haul using standard haul chains. Delivered materials appear visually staged at the site (procedural piles along the perimeter). All materials must be delivered before build work starts.
3. **Under construction.** Builders (Construction work type) work the site. Total work is computed from area × material work factor. Building skill affects speed only (no quality tiers). Multiple colonists can build simultaneously, spaced along the footprint (max concurrent builders scales with perimeter, config).
4. **Built.** The foundation is a walkable floor surface and a valid canvas for walls.

### Editing: Modify

A foundation is changed with the drawing system's [Modify](./drawing-system.md#modifying-a-shape), as a blueprint and once built: select it, choose Modify in its panel, then draw in Freeform to add to it, or hold Ctrl to cut from it. Drawing a new foundation over an existing one is an invalid shape.

- **Add**, blueprint and built: the drawn addition attaches to the foundation at two points, closed along its outline ([Modify](./drawing-system.md#modifying-a-shape)), and takes its material. On a blueprint whose shape is still editable (nothing delivered, no build work), it joins the blueprint's outline in place. On a built foundation, the new region becomes a blueprint extension attached to it; when built, the two merge into one foundation, as any two that touch do. The merged outline must satisfy all shape constraints. An addition may be drawn in a courtyard from its edge back to its edge: it divides the open ground, and the smaller part is filled.
- **What an add refuses**, red with its reason: a blueprint with materials delivered or build work done ("materials already delivered"); a built foundation that already has a pending extension (one at a time); a pending extension itself; a foundation being demolished; a shape that adds nothing ("nothing to add"). How an addition must attach, and its messages, are the drawing system's.
- **A different material** stays a foundation of its own: draw it snapped edge to edge. A stone wing on a wood house is two foundations, each with its own entity, info panel, and demolition, each drawn in its own floor pattern up to the shared edge. A wall along that edge belongs to one side (see Host Foundation under Walls).
- **Subtract**, blueprint and built: the cut is a notch from the edge, attached at two points ([Modify](./drawing-system.md#modifying-a-shape)). It may start and end on a courtyard's edge instead of the outer one, which enlarges the courtyard, and one from the outer edge may take in a whole courtyard or run into one, which opens it to the outside. It is refused if it would split the foundation ("would cut the foundation in two"), take off two separate parts ("would take off two separate parts"), remove it whole, or leave an outline that fails a shape constraint, while the foundation is being demolished, or while it has another change pending (one at a time). Before the click commits, the config strip lists what the cut takes with it (`Demolishes 3 wall segments, 1 door; uninstalls 2 items`).
  - *On a blueprint*, the outline shrinks at once. Build work done on the removed part is lost, and materials delivered beyond what the smaller foundation needs drop at the site, as when a blueprint is cancelled. Wall and opening blueprints whose footprint overlaps the removed part are cancelled with it, and placed objects standing in it are uninstalled.
  - *On a built foundation*, the removed part becomes demolition work, done by builders like any demolition and refunding the same share of its materials. First every placed object installed in the removed part is uninstalled (packed and moved out, as clearing moves a placed item; a station mid-craft has its craft interrupted, and a container's contents are hauled to storage first), then every opening on an affected wall and every wall segment whose footprint overlaps the removed part is demolished, then the floor of the removed part. Wall and opening blueprints over it, and walls still being built, are cancelled instead: delivered materials drop at the site and partial work is lost, as for any cancelled blueprint. Loose items on the removed part are hauled off it before the floor goes. The floor's demolition waits on a colonist the player controls standing on it and steps any other mover off it, as build work does. Rooms update as the walls go.
  - *Until its floor is demolished*, the removed part is no foundation for anything new: walls, openings, and placed objects drawn or placed on it read red ("Being removed").
  - *A pending removal* is selectable on its own, with its own panel, and can be cancelled until builders start on its floor. Cancelling withdraws the demolition orders the removal itself placed on walls, doors, and windows nobody has started on, and those stay up as they were. Anything a builder has started on finishes coming down, and nothing already down comes back. A wall or opening the player ordered down himself stays ordered. Wall and opening blueprints, and walls still being built, that the cut cancelled stay cancelled: their delivered materials were dropped at the site at the cut. Once the floor is being taken up the removal finishes. After Cancel nothing is selected.

When an Add extends past an exterior wall, that wall simply becomes an interior wall. Nothing moves.

### Foundations that touch

Two built foundations of one material that touch along an edge become one foundation, however far apart they were begun and whichever was drawn or built first. It is one thing to select, with one panel, and there is no line where they met. A blueprint joins when it is built.

- **The older one stays.** It keeps its name, its place in the building order, and the way its boards run; the younger one's boards turn to match. What the two cost, the work in them, and their hit points are added up, and everything on either (walls, doors, windows, items, orders) carries over where it stands. A selected foundation or wall stays selected as what it became.
- **Walls that meet across the old line share a corner**, by the ordinary wall rules: two that run on in one line are one wall, and one that ends against the other's side makes a T-junction with it. No wall moves: where two don't quite line up, a short wall joins them. A wall split in two keeps its order, its work, and its damage, each piece its share. Doors and windows stay where they are.
- **Two walls back to back along the old line become one wall**, since one foundation holds no two walls nearer than the clearance. The one that stays is the one more of which is built, then the one whose work is further along, then the longer, then the thicker, then the older foundation's. A built wall's materials go into the one that stays, so nothing is lost when it is demolished; what was delivered for a wall that is planned twice is dropped at the site. A wall ordered down gives way to the one beside it, as if it had come down before the foundations joined, and the other stands as it did.
- **A change waiting on either holds the join back** until it is done: an extension, a removal, or a demolition.
- **A ring round open ground** becomes one foundation round a courtyard. Snapping, walls, and Modify take the courtyard's edges as they take the outer ones, and a new foundation drawn in the courtyard fills all or part of it once it is built.
- **Touching at a corner only** is no shared edge: the two stay two foundations (see Host Foundation).
- **Taking a part off again** is Modify's cut, as on any foundation. A cut can't split one in two.
- Whatever could not become one outline is refused as it is drawn ([Shape Constraints](#shape-constraints)). So is a wall, a door, or a window that would not carry over whole ([Seam](#wall-constraints)). The same check decides both: a join that would lose a room, a wall, or an opening, put two walls into each other or a wall over the edge, or leave a gap too narrow to walk through, isn't made, and the two stay two foundations of one building.

### Demolition

A whole foundation demolishes only when no walls or openings stand on it; a part of one is taken off with a cut in [Modify](#editing-modify). Two paths, both from the foundation's info panel:

- **Demolish foundation:** enabled only when the foundation is already clear of structures.
- **Demolish building:** the cascade. Queues demolition of all openings, then all walls, then the foundation itself, as ordered work.

Demolition is work, performed by builders, and refunds a configurable percentage of materials (50%).

---

## Walls

### Prerequisites

Walls require a foundation. They can be **drawn** on a foundation blueprint or a built foundation, but colonists only **build** walls once the foundation beneath them is complete. Wall blueprints on an unbuilt foundation wait, and their hauling tasks activate when the foundation finishes.

Freestanding walls, fences, and defensive perimeters on bare ground are a separate tool, out of scope here.

### Materials and Thickness

Material is picked before drawing, same config-strip pattern as foundations. Each material offers discrete **thickness presets** (e.g., light / standard / heavy), and each material+thickness combination defines:

- Material cost per meter
- Work per meter
- Hit points
- Insulation value
- Flammability
- Beauty contribution
- Visual pattern for the wall top

### Alignment

A wall is drawn as a mathematical line; its thickness has to sit somewhere relative to that line. Design tools offer inner/outer/center alignment. We don't expose the choice:

- **Walls center on their line** everywhere in the interior.
- **Exception: walls snapped to a foundation edge align outer-face-flush** with the edge, so the wall's full thickness sits on the foundation and the foundation never lips outside the building.

### Host Foundation

Every wall has exactly one **host foundation**: the foundation containing its full thickness footprint. The host gates the wall's build order, counts it in the foundation's panel summary, blocks foundation demolition while the wall stands, and includes it in the Demolish building cascade.

Foundations of one material that touch along an edge are one once built ([Foundations that touch](#foundations-that-touch)). What follows is for two that are still two: of different materials, touching at a corner only, not both built yet, or with a change waiting on one.

On a shared edge between two foundations there is no co-ownership. The wall snaps flush to the side the cursor approaches from and hosts there. (Co-owned walls would make build gating and demolition cascades ambiguous for no player-visible benefit.) Rooms and walking go by the walls around a space, whichever foundation they stand on, so the neighbouring building gets enclosure from a wall it doesn't own.

Each foundation's walls are inset from its edge, so two walls meeting across the line where two foundations touch (the **seam**) never quite touch: they stop a wall thickness or so apart. Where they meet as a player means them to, the gap between them is **closed** and is solid, for rooms and for walking, though nothing is drawn there and sight passes through it. Four meetings close:

- Two wall ends facing each other across the seam, each at the seam on its own foundation: two squares walled on their three outer sides make one room, the top walls ending 0.204 m apart under 0.2 m walls. A square walled on three sides beside one walled on all four makes two rooms the same way, its wall ends meeting the neighbour's corners, and a door in the wall between them joins them.
- A wall end against the side of the neighbour's wall along the seam: a square walled on its three outer sides, beside a neighbour whose one wall runs along the seam, is a room, the neighbour's wall its fourth side.
- Two walls back to back along the seam, one on each side: two rooms, and the few millimetres between the walls are solid, closed off at both ends of the stretch the walls share, so it opens no room onto another and is no room itself.
- Two foundations touching at a corner only, each with a wall ending at that corner: the pinch between the two corners is solid. Two by two, or three foundations at a point, every corner closes and each foundation walled whole is its own room, whichever walls the player draws first.

With neither foundation walled on the seam the two make one room. Only walls on different foundations close this way: an extension waiting to merge is part of the foundation it extends. Nothing stores a closure. It is worked out from the walls standing (built walls, for rooms and walking), so the same walls give the same rooms whatever order they were built or demolished in, and demolishing either wall takes its closure with it.

### Drawing walls

Walls are drawn with the [Drawing system](./drawing-system.md#polyline)'s Polyline mode: a chain of segments that need not close, each placed as it's drawn, ended with Esc, Enter, or a double-click, and ended with the tool left by right-click. Walls have no Rectangle, no Paint, and no subtract.

A segment is placed only where ending the chain would build it. One that crosses water, a stream, or other ground a wall can't stand on (a tree, rock, or loose item on the foundation is not that ground, since the foundation clears it before anything is built on it), crosses or runs along another wall (blueprint or built), or meets a placed item reads red with its reason, and the click places nothing.

The wall tool follows the same Drawing Settings as Freeform: with every helper off it keeps its adjacency snaps (steps 1 to 5 below) and length rounding, which is the basic level for walls, since walls mostly go onto foundations whose corners and edges are already snaps. With helpers on, the same angle steps and guides apply for every chain, along a foundation edge or standing mid-floor. Its snap geometry is walls and foundations, a drawn chain counting as one building, and it takes foundation corners at their outer-face-flush inset, so a guide through a corner lines up with the walls there. Whole priority order, first that applies wins (the helper a step needs is in brackets):

1. The chain's first point (closes the loop; once the chain has three points, and skipped while Alt is held)
2. Wall endpoints (continue or join a wall)
3. Foundation vertices (inset so the wall sits outer-face-flush)
4. Points along existing walls (T-junction anywhere along a wall's length); where a caught guide of the chain crosses that wall near the cursor, the point lands on the crossing [Guides from the shape]
5. Foundation edges (slide along the edge, inset outer-face-flush); likewise squared by a guide of the chain [Guides from the shape]
6. Guides, ranked as for any shape; a guide result within the close catch of the chain's first point closes there [the guide helpers]
7. Angle step off the previous chain point [Angle steps]
8. The raw cursor

The length step follows at steps 6 (a single guide), 7, and 8. Common lengths in the wall tool read walls as well as foundations, and read a foundation's edges at their inset lengths, the length between the inset corners a wall's points land on (a 4 m by 3 m foundation offers 3.796 m and 2.796 m under a 0.2 m wall), so a wall drawn to match an outer-face-flush perimeter wall comes out the same length. A short dash joins a foundation's corner to the inset point a wall lands on.

A guided point is not offset afterwards: the wall's centerline lands on the guide, which already runs through the inset corners.

A wall end blocks a wall flush along a foundation edge when it isn't on the edge's inset line and either sits nearer the edge than that line, where its band hangs over the edge or leaves a stub (beside the edge, or past its end at a reflex corner where its band meets the flush wall's), or sits past it with the wall's band meeting the flush wall's body (from the edge's one inset corner to the other) away from its centre line. That is the edge's band. A wall that already meets the flush wall at its start counts only its end. A point that a foundation edge hit, a guide, an angle step, or the length step leaves in a band moves along the same line onto that edge's inset line, where a wall along the edge can start or end, and where the wall along the whole edge, drawn later, joins it. An end left in the band, one inside the inset line whose wall meets the flush wall's body or one nearer the edge kept where it is by the inner-corner rule below, is more than the millimetre's rounding from the edge's wall, so the wall along the whole edge, from inset corner to inset corner, is refused where it passes it (Walls, Joining). The foundation is the one whose edge was hit, else the one under the point, else, for a point a helper carried just off it, the one under the pointer; an edge the line runs along doesn't count. A guide crossing that its first line can't take out tries its second. A point in the bands of two adjoining edges that no line clears goes to their inset corner, as if the corner had been caught. So near a corner a wall ends on the inset corner: an edge hit slides along its edge to it, even where the hit lands just past an acute corner, and a common or rounded length that would stop a few centimetres short of it or past it gives way to it. The band move leaves where they are: wall endpoints, points on existing walls, the close onto the chain's first point, and a raw pointer that no length step moved. It also leaves a point it can't place on that foundation, out of every band, within what an edge hit at the sharpest allowed corner or junction needs (3.73 times the flush inset at 30 degrees), and ahead of the chain's previous point by at least the shortest segment. Staying on the foundation is a rule, not a helper, and it outranks the angle step and the guides: whatever the helpers are set to, Alt held included, a point left on the foundation nearer its edge than the inset line (a corner clicked by hand a few centimetres off, a rounded length a few millimetres past the line, or an angle step or guide that carries the point into the strip beside the edge where sliding along its line can't reach the inset line) goes straight onto that line, or onto the inset corner where it is past both lines, so the next wall along that edge fits. A wall moved off its angle step that way leaves the step by a small amount, and the readout shows its true angle. Where moving straight across would make the wall being drawn no longer fit, as when it would swing that wall over an inner corner of the foundation, the end goes back along the wall's own line onto the inset line instead, no farther than the 3.73 flush insets a band move may go, and if that can't place it, the end isn't moved at all. A point inside the inset line stays where the pointer put it, and one off the foundation is refused. Every way of meaning a foundation corner, the corner caught, an edge hit slid to it, a band move or a guide arriving at it, gives the same millimetre point, and a point that ends up within half the new wall's thickness of an existing wall's corner or end on the same foundation (a room corner, a T's junction, a free end) goes onto it, since a wall ending that close either overlaps that wall or leaves a gap nothing fits through. Neither of these undoes a move onto the inset line: where going on to the corner or the wall end would make the wall being drawn no longer fit, the end stays on the inset line where the move put it.

Alt drops guides, angle steps, squaring, and the length step and keeps 2 to 5 (the close onto the chain's first point is skipped too). Walls may be drawn anywhere on the foundation, not just at edges: a wall in the middle of a foundation touching nothing is valid, subject to clearance constraints.

#### Which foundation a chain belongs to

A chain belongs to one foundation, and every point of it snaps to that foundation alone: its corners, its edges, and the walls on it. A neighbouring foundation's corners, edges, and walls never catch the pointer, however near they are, and a guide or angle step that carries the point over the neighbour leaves it there rather than pulling it onto the neighbour's walls.

Before the first click the pointer picks the foundation: the one it is over, else the one whose corner is nearest, else the one whose edge is nearest. A pointer exactly on the line where two foundations meet is over both, and the tie goes to the foundation with the lowest id, the one placed first. Where two foundations meet, a player aiming at the shared corner lands a pixel or two to either side, so that click can't be trusted to name the building. The chain stays open to every foundation its points can sit on, and shows on the side the pointer is on, or on another open one when the pointer's side would refuse the point. When every open foundation would refuse it, the chain shows on the side the pointer is on, so the reason given is about the building under the pointer. The first point only one of them can take decides the foundation, and the earlier points move onto it: on screen they hop across the shared edge, about a wall's thickness, as the pointer heads for a corner only that building has. Backspace past that point opens the others again. Escape, Enter, or a right-click ends a chain of two or more points and builds it on the foundation it is shown on. The rule holds at any rotation, and the walls built never depend on which foundation was placed first.

### Edge Fill

**Ctrl+click on a foundation edge** instantly places a wall blueprint along that entire edge, no dragging. If the edge is partially walled already, the fill covers the remaining gaps. Right-click is reserved for ending/canceling the chain, which is why Ctrl+click gets the job. A Ctrl+click exactly on the line where two foundations meet fills the edge of the one with the lowest id, the same tie as the wall chain.

### Wall Constraints

Same pathfinding rationale as foundations. The open ground between two walls on one foundation is either none or at least the clearance, at any angle and at any rotation: walls join, touch, or stand the clearance apart. Ground another wall stands in is not open, so partitions meeting a wall from either side may land as near each other as they like, so long as some of the wall is left between their two joins (Room for the joins, below), and a room may be built against another room's wall right beside its corner. A wall end stopping short of another wall leaves a crack, even a few centimetres short, and two walls side by side nearer than the clearance leave a slot; both are refused ("walls too close"), so draw the wall onto the other one or keep it the clearance away. A chain is judged as one set of walls, its own with the ones it meets, so the order and direction its points are clicked in never change the verdict. A room's last point may stand near its first wall only while the room could be closed from there right now; a point that couldn't is refused, and a chain ended on one that could leaves its last wall unbuilt. Once such a point is placed, closing the room is the only way on from it. To go anywhere else, or when the close is refused after all (a wall back too short, or across water or unexplored ground, once something changed under the chain), take the point back with Backspace. That allowance is for closing the room only. A short leg onto some other wall can't be drawn as the end of a chain: the point a few tenths of a metre short of that wall is refused, so draw onto the wall directly. A corner can be cut by a short wall inside a room drawn as one chain. Against a wall already standing, end that wall where the cut will meet it and start the room from its end (or draw the cut first), or make the cut's legs 0.9 m or longer: a short cut across a wall that runs on past it leaves a slot behind the cut and is refused. Walls on foundations that meet may come nearer than the clearance only where the gap between them is closed (Host Foundation, above). A point that would leave a gap open anywhere but at the chain's own end is refused at the click, so a chain shown valid at every click is placed whole. A click that would close the chain where it can't close is refused with the reason and places nothing.

| Constraint | Rule | Value |
|------------|------|------------------|
| Minimum segment length | No stub walls | 0.5 m |
| Minimum junction angle | Walls meeting at a point can't form knife-edges | 30° |
| Room for the joins | The corners and junctions at a wall's two ends can't take up the whole of it. A short wall at a sharp corner is refused as "wall too short to join here"; a wall landing so near a corner or another join that nothing is left of the piece of wall between the two, as "too close to another join"; one landing so near a wall's free end that nothing is left past it, as "too close to the wall's end". The thicker the walls and the sharper the angle, the more the joins take: square partitions on either side of a wall, all of one thickness, need just over 0.15 m between their centre lines for Light, 0.2 m for Standard, and 0.3 m for Heavy. A piece of 1.2 m or more always has room | none |
| Minimum clearance | Open ground between wall faces (thickness included) on one foundation is none or at least pathing clearance, at any angle (above) | 0.8 m face-to-face |
| Overlap | Walls can't overlap other walls; they may only meet at junction points | none |
| Containment | The wall's full thickness footprint must lie within the foundation | none |
| Crossing | Drawing across an existing wall snaps to a junction on it rather than crossing (no X-crossings; make two T-junctions) | none |
| Opening clearance | An opening keeps its clearance from a wall junction whichever is placed first: a wall can't end on, or run through, a wall or vertex where it would leave a door or window nearer a junction than an opening may sit | none |
| Seam | A wall on a foundation that meets another can't come within the clearance of a wall on the other ("doesn't meet the neighbour's wall"), at any angle, unless the gap between them is closed (above). The rest of the ground between the two walls keeps the clearance rule ("walls too close"): one that closes against the neighbour's wall and runs on beside it at under 30° is refused. What the foundations will become counts too: a wall their joining would lose, or leave a gap at, reads "doesn't meet the neighbour's wall". A blueprint wall counts as built here | none |
| Opening at a seam | A door or window can't sit, opening margin included, where a closure meets its wall: where the neighbour's wall end closes against it, along the stretch it runs back to back with the neighbour's wall, or at a corner closed against a neighbour's corner ("opens onto a wall"), nor where joining the foundations would leave it no room. Either order: a wall whose closure would meet an existing opening is refused ("an opening is in the way"). Blueprint walls and openings count as built here | none |

### Joining

Walls join at a shared point: a corner where two ends meet, or a T-junction where one wall's end lands on another wall, which is split there into two segments. A point the player places is rounded to the millimetre, so an end placed on a wall at an angle almost never sits exactly on that wall's centre line; an end within the rounding of it (1.41 mm, the square root of 2) joins it all the same, at any rotation. The same holds the other way round: a wall drawn along a line that passes within the rounding of another wall's end joins that wall there, so a partition drawn out to an edge's inset line first is joined by the wall drawn along that edge afterwards. The join is always at a point that already exists, the arriving end or the end passed through. A wall is measured against the line it was drawn as, from one of its original ends to the other, and keeps that line however many walls join it, so every point along it stays within the rounding of that line (the snap puts an end on the line itself, within 0.71 mm once rounded), which nobody sees. An end that close to another wall's end without being on it joins neither, since a junction there would leave a piece of wall no longer than the rounding. Walls that join make at least the junction angle, 30 degrees as drawn, with each wall meeting there, both pieces of a wall split at the join included, or the join reads as a corner too tight; a wall continuing straight on from another's free end is fine. A join that would leave a piece of either wall over its foundation's edge is refused. Beyond the rounding, a wall that crosses another is a crossing, one that stops short of it overlaps its band, and two walls running along each other overlap.

A wall under construction that a new wall joins keeps what was delivered to it and the work done on it, shared between its two pieces by length; a built wall splits into two built pieces. A wall marked for demolition can't be joined ("the wall is being demolished").

### Lifecycle

Same as foundations: blueprint → haul → build → built. Work is length × thickness × material work factor. Wall blueprints do not block colonist pathing; built walls do. A wall segment completes only once no colonist the player controls stands in its footprint; any other colonist in it is stepped out, to a side its builders use, as it completes. Builders stand beside the wall, never on its line, and when the segment would close a room with no way out (no built door to open ground, room to room), on the outside. It does not complete while one of its builders, a builder of another wall, anyone else on their way out of such a room, or someone who has ended one task and not yet picked the next is still inside it; someone whose task keeps them inside is not waited for.

### Segments and Demolition

A drawn chain is split into **segments** at junctions. Segments are the unit of selection, demolition, and retrofit. Demolishing a segment is work and refunds a percentage of its materials (same config as foundations). Demolishing or cancelling a wall takes the openings on it down too, and a cancelled blueprint wall returns what was delivered to its openings to the ground. Demolition can split a room or unmake it; room detection updates automatically.

---

## Rooms

When built walls (with the foundation boundary playing no part: enclosure must be walls) form a closed polygon, the enclosed region becomes a **room**. A seam the walls close between two foundations that are still two (Host Foundation, above) counts as wall, so walls on two foundations make one room, and it is the same room when the foundations become one. Doors and windows count as part of the wall for enclosure: a room with a doorway is still a room.

Only **built** walls count. The room appears at the moment the closing wall segment completes, with a small notification ("Room formed") and a brief highlight pulse on the new room.

A room built inside another room, its walls standing free of the outer room's, is a room of its own. The outer room's area no longer counts the floor inside it, and the outer room keeps its name; clicking inside the inner room selects the inner room.

Rooms are an abstract concept, not clickable world objects. They are inspected through a **rooms overlay**, like RimWorld or Going Medieval. The overlay tints, outlines, and names each room.

- Toggled from the HUD (and a hotkey). While active, room interiors tint and show name labels ("Room 1", renamable).
- Clicking a room while the overlay is active opens its **room info panel**: area (m²), bounding wall materials, opening count, average insulation, floor material, name.
- With the overlay off, rooms have no click presence; clicks fall through to whatever structure or entity is under the cursor.

Beyond the overlay, a room darkens its area ([Enclosed Look](#enclosed-look)) and has no other effect. Room types from contents, ownership, adjacency bonuses, and material effects are out of scope; see [Rooms](./rooms.md).

### Enclosed Look

A room reads as indoors at a glance, overlay on or off. One flat, hard-edged darkening lies over the room's whole area, and everything in the room darkens with it, the floor and all that stands on it. It is one layer over the room, not a tint on each thing, so whatever is drawn over the room's area is darker and whatever is drawn outside it is not. The step is small, a black fill at about 5%, and the same for every room whatever its size, material, or openings; it is a named value in the construction config, so tuning it is a data change. Mechanism and draw order: [architecture D6, Enclosed shade](../../../technical/building-construction-architecture.md#enclosed-shade).

Every closed room is shaded, doors and windows included; a closed room is exactly what room detection calls a room. Roofs add the open-air distinction: a walled space with no roof is open-air ([Roofs](./roofs.md)).

The shade is the same whether the room is in a colonist's sight or not; it knows nothing of player visibility. The out-of-sight darkening draws over it as over any other ground, so a room out of sight reads darker than the out-of-sight open ground beside it by the same small step, and unexplored ground stays hidden, room or not. Night changes nothing about it either: the shade lies over the night's darkening, so a room is darker than the ground outside it by the same step at every hour.

The shade appears the moment the closing wall segment completes, with the "Room formed" notification, and goes the moment the loop breaks. It does not wait for the formation pulse: the pulse is a notification, the shade is the room's light.

Cases:

- **Under construction.** While any wall of the loop is a blueprint or under construction there is no room and no shade; the floor looks like any other foundation.
- **A wall removed.** When a wall in the loop is demolished (the segment leaves the building when its demolition work completes), the room is gone and its shade goes with it in the same update. A wall that splits a room gives two shaded rooms; removing a wall between two rooms gives one, still shaded.
- **A room inside a room.** Each floor is shaded once: the outer room's shade has the inner room cut out of it and the inner room carries its own, so the inner room is no darker than the outer one.
- **The rooms overlay.** Its tint, outline, and name draw over the shade. Turning the overlay off leaves the shade.
- **The walls.** The shade's edge follows the wall centrelines in plan. Walls draw with height, so a cap or face is darker where it draws over that area and clear where it does not ([Wall look, The enclosed look](./wall-look.md#the-enclosed-look)).
- **Across the edge.** Something straddling the edge, a colonist in a doorway, is darker on the part drawn over the room and as bright as outside on the rest. A tree or other tall thing outside whose drawing reaches over the room is darker where it does; a thing inside drawn out past the wall line is bright beyond it.
- **Building inside a room.** A blueprint, a foundation edit, or anything else placed inside a room darkens with it, and so does a selected thing's outline, which draws with the things themselves. The drawing preview, the placement ghost, the outline of a selected foundation, wall, or opening, and the rooms overlay's selected-room highlight draw over the shade and stay bright. An outline drawn with the things themselves darkens with them; one drawn with the construction overlays does not.

---

## Doors & Windows

### Placement

Doors and windows place onto walls, blueprint or built. The cursor slides along the wall, showing a ghost of the opening at the snapped position, colorized for validity.

An opening **sits on the wall** as its own blueprint with its own materials and work; it does not cut, consume, or modify the wall (deliberately unlike the real world, where a door needs a hole framed for it). The wall and the opening are independent: placing an opening adds no wall work and costs no wall material, there is no cut-and-patch step, and removing an opening leaves the wall fully intact. Openings can be added to a wall (blueprint or built, except one being demolished) at any time, so buildings stay renovatable forever.

### Sizes

Fixed widths per type:

| Type | Width | Notes |
|------|------------------|-------|
| Door | 0.9 m | Pathable by colonists |
| Window | 0.6 m | Not pathable |

Double doors and other widths would be new types, not stretchable assets.

### Constraints

| Constraint | Rule | Value |
|------------|------|------------------|
| Distance from wall end / corner / junction | Openings keep clear of structural points, measured from where the wall's band ends: the vertex at a free end or a straight join, the edge of the corner or junction piece otherwise (that piece reaches further along the wall the sharper the corner) | 0.3 m |
| Distance from other openings | Openings can't touch | 0.3 m |
| Wall length | The segment must be long enough to honor the margins | derived |
| Thickness | A door or window is centred in its wall and never thicker than it: a thickness preset over the wall's is refused, "thicker than the wall" | derived |

### Materials and Properties

Doors and windows have their own material choice (wood, stone...) and properties: hit points, insulation, flammability, beauty. A door in a wall affects the wall's effective insulation; a cheap door in a thick stone wall is the thermal hole you'd expect.

Doors are pathable. Windows block movement. A shut door stops sight, and a locked one is no way through: opening, closing, and locking are in [Doors](./doors.md).

### Visuals

Doors and windows are vector assets in the asset management system, but **parameterized**: one asset per type adapts to where it sits. The asset takes the opening's own thickness, from its thickness presets, and recolors/retextures from the material definition. There are explicitly not separate assets per thickness and material combination. (The asset system needs parameter slots for this: a thickness dimension and a material palette. Design requirement here; mechanics in the technical docs.)

---

## Construction Loop (Shared)

Every structure follows the same loop:

```
Blueprint placed
  → prerequisite clear tasks (foundations only)
  → haul tasks: deliver full material list to the site, from loose piles, storage, and fresh cuts
  → build tasks: colonists with Construction work type perform work
  → built
```

- **Deliver all, then build.** Build work cannot start until the structure's full material requirement is on site. Staged materials are visible at the site.
- **Work score.** Each structure's total work is computed from its size (area for foundations, length × thickness for walls, constants for openings) times the material's work factor. All config.
- **Skill: speed only.** Building skill scales work rate. Outcome is identical regardless of who builds. Quality tiers are out of scope.
- **Multiple builders.** Concurrent builders allowed, capped by structure size (config), positioned around the work.
- **Cancellation.** A blueprint nothing has been built on reads Cancel: it is removed at once, and what was delivered drops at the site. Once any build work has been done on it, it reads Demolish (Demolish foundation or Demolish building, Demolish segment, Demolish), builders take it down as demolition work, and it refunds the same percentage of its materials as any demolition.
- **Placed items.** Furniture, storage, and stations are taken apart by the same work, with the same refund: [Rotatable placed items](./rotatable-placed-items.md#placing-an-item).
- **Task integration.** Hauling uses the standard haul chains ([Task Chains](../colonists/task-chains.md)); build tasks flow through the global task registry and work priorities like any other work.

---

## Visuals

### View

The world is seen from above in a planometric oblique view: the ground plan undistorted, things with height rising straight up the screen. How built walls show their height, and a built foundation its one-step slab and its floor: [Wall look](./wall-look.md).

### Procedural Construction

Foundations and walls are procedurally drawn from material definitions, not hand-authored sprites. This is where the vector pipeline gets to show off:

- **Blueprint state:** a wireframe of the finished structure, its height's edges included, in desaturated blue ([Wall look](./wall-look.md#blueprints)); a foundation's, the one exception, keeps a fill over its floor (not its step), a faint base in the blueprint tint with the floor colour over it deepening with build progress, since a slab has no height to rise as a wall's does; and material icon badges showing delivered vs. required counts.
- **Staged materials:** delivered materials render as procedural piles at the site.
- **Build progress renders work invested.** The construction visuals advance with build work, deterministically (seeded per structure, so progress never reshuffles between frames or saves). Material-specific progressions, for example:
  - *Wood foundation:* perimeter sill beams appear → joists span the interior → deck planks lay in rows, sweeping across the footprint as work completes.
  - *Stone foundation:* corner stones set → perimeter courses build up → slab infill spirals inward.
  - *Wood wall:* studs appear along the segment → planking fills between them.
  - *Stone wall:* stones place one by one in courses along the length.
- **Built state:** the completed procedural pattern (plank runs with seeded joint offsets, stone courses with varied block sizes), continuous across junctions and mitered at corners so chains read as one wall, not overlapping pieces.

### Drawing feedback

What the drawing tools draw while a shape is in progress (validity colours, the snapped-point marker, guides, labels) is the [Drawing system](./drawing-system.md#look)'s.

---

## UI & Selection

### Build menu

The gameplay bar's [Build▾] menu gets a **Structure** category: Foundation, Wall, Door, Window. Selecting one activates its tool and opens the config strip. Foundation opens in the foundation's mode from Drawing Settings; the strip's mode picker switches between Rectangle and Freeform.

### Config strip

The [Drawing system's config strip](./drawing-system.md#config-strip) while a structure tool is active, with its mode picker for Foundation, and its Add and Subtract toggle in Modify, plus:

- **Material cards:** icon, name, per-unit cost (per m² or per m). One selected at a time; each tool keeps its own selection for the session. Modify shows none, since it keeps the foundation's material.
- **Thickness presets** (Wall tool): the selected material's presets, each its name over its thickness in meters, with their stat summary (HP, insulation, cost) on hover.
- **Thickness presets** (Door and Window tools): the same row of cards as the Wall tool's, holding the door and window thicknesses (Thin 0.05 m, Regular 0.08 m, Thick 0.12 m; Regular to start), each its name over its thickness in meters. The Build menu picks the type; one thickness pick serves both tools and is kept for the game. With the pointer on a wall, a preset thicker than that wall is faded and cannot be picked; at these sizes every preset fits every wall.
- **Live readouts:** running area or length, total material cost, work estimate, updated as the cursor moves. Modify leads with the edit and the foundation's material ("Modify foundation (wood)") and reads the area of the outline the edit would leave and how much it changes by. The wall tool's length is the chain's with the segment being drawn, beside that segment's own length (`Len: 7.5 m  (seg 2.5 m)`). The door and window tools show the type and its width.

Changing material or thickness mid-session applies to the next shape, not shapes already drawn. A placed door or window keeps the thickness it was placed with, through any split of its wall.

### Drawing Settings and key guide

Drawing Settings, the presets, and the key guide panel are the [Drawing system](./drawing-system.md#drawing-settings)'s. The choices a player makes in Drawing Settings are kept between sessions of play. The construction tools add these rows to the key guide:

| Tool | Keys |
|------|------|
| Wall | Ctrl+click a foundation edge: wall the whole edge. |
| Door or window | Click a wall: place it. Esc / Right-click: leave the tool. |

The selection keys (Shift+click adds to the selection; double-click a wall selects its run) work only with no tool active, so they are in the reference below but not on the panel.

### What Is Selectable

Foundations, wall segments, openings, and a foundation's pending removal are first-class selectable entities, in both blueprint and built states, through the existing selection system. Rooms are not (overlay only, above).

**Click priority** when overlapping things sit under the cursor, most specific first:

1. Colonists
2. Crafting stations
3. Furniture, storage containers, and other placed objects
4. Loose items
5. Trees, rocks, and other things that stand in the world
6. Openings (doors/windows)
7. Wall segments
8. A pending removal (the part a cut is taking off)
9. Foundation

Clicking again in the same spot cycles down the stack (click a door, click again to get the wall, again for the removal, again for the foundation). Standard colony-game behavior, and it resolves the "everything is stacked on a foundation" problem without modifier gymnastics.

**Multi-select:** Shift-click adds to the selection. Mixed selections reduce the action set to what's shared (e.g., Demolish). Double-clicking a wall segment selects the whole connected run of the same material and thickness, the common case for "demolish this wall, all of it."

### Selection Visuals

Selected structures get an outline highlight. A blueprint foundation is already ghosted; selection brightens it and shows its outline dashed. A blueprint wall, door, or window is a wireframe of light lines with nothing filled ([Wall look](./wall-look.md#blueprints)), and takes the outline highlight a built one does. The info panel opens on selection as with any other entity.

### Info Panels

Per structure and state. All panels show name/type, material, and dimensions in real units.

| Selection | Shows | Actions |
|-----------|-------|---------|
| Foundation blueprint | material, area, delivered/required materials, clear-task status, work remaining | Modify, Cancel (Demolish foundation, or Demolish building with walls on it, once any work is done) |
| Foundation (built) | material, area, HP, insulation, beauty, speed modifier, walls/rooms summary, a pending extension or removal | Modify (not while a change is pending), Demolish building (cascade), Demolish foundation (enabled when clear) |
| Pending removal | area, the foundation, state ("Waiting on walls (2 walls, 1 door left)", or "Removing floor" with its work), what comes back | Cancel (until the floor is being taken up; it brings back no wall or opening blueprint the cut cancelled) |
| Wall blueprint segment | material, thickness, length, required materials | Cancel (Demolish segment once any work is done) |
| Wall segment (built) | material, thickness, length, HP, insulation, flammability | Demolish segment |
| Opening blueprint | type, material, host wall | Cancel (Demolish once any work is done) |
| Opening (built) | type, material, HP, insulation, flammability | Demolish |

Foundations and walls have no vertex editing: a foundation changes through Modify, and a wall segment is cheap to cancel and redraw.

### Keyboard and mouse reference

The drawing keys are in the [Drawing system](./drawing-system.md#keyboard-and-mouse-reference). The construction tools add:

| Input | Effect |
|-------|--------|
| Click (no tool active) | Select; click again in the same spot to cycle down the stack |
| Double-click a wall | Expand the selection to its connected run |
| Ctrl+click foundation edge | Fill edge with wall |
| Shift+click | Add to selection |

---

## Config surface

In the spirit of everything else in the game, no magic numbers in code. Constraints, snap behavior, and construction tuning live in an external config file (`assets/config/construction/`, following the `assets/config/work/` pattern); material definitions live in their material asset XML. The player's own choices about the drawing tools are not config: they are Drawing Settings ([Drawing system](./drawing-system.md#drawing-settings)), whose defaults the config file supplies.

| What | Examples |
|------|----------|
| Material definitions (per structure type) | cost rate, work rate, HP, insulation, flammability, beauty, movement speed modifier, visual pattern |
| Wall thickness presets | per material: thickness values (meters) and their stat multipliers |
| Pathing clearance | the root constant the distance constraints derive from |
| Shape constraints | min corner angle, min point spacing, segment clearance, min/max area, max points |
| Drawing | snapping, common lengths, rounding, Drawing Settings defaults, and the look, all the [Drawing system's config](./drawing-system.md#config). The placement tool's flush slide shares the edge catch |
| Construction | refund percentage, max concurrent builders per size, work formulas' factors |
| Opening types | widths (meters), thickness presets, margins, materials allowed |

Every key, its default, and its meaning: [architecture D12 config](../../../technical/building-construction-architecture.md#config) and [D16](../../../technical/building-construction-architecture.md#d16-guide-rendering-look).

---

## Out of scope

- Curved walls and foundation edges
- Freestanding walls / fences / defensive perimeters (separate tool)
- Flooring overlays distinct from foundation material
- [Roofs](./roofs.md), and with them open-air enclosures and temperature/insulation actually mattering per room
- Lighting
- Door ownership (opening, closing, and locking have their own doc: [Doors](./doors.md))
- Double doors and other opening widths
- Glass as a window material
- Build quality tiers from skill
- Multi-story
- Room functions (types from contents, ownership, adjacency bonuses, material effects): designed in [Rooms](./rooms.md)
- Paths (laid surfaces outside a building) and their speed modifiers
- Route choice by travel time: a route is the shortest, and does not seek out faster ground or floors
- X-crossing walls
- Larger-creature pathing clearance class (clearance assumes colonists)
- Structure damage and repair (everything has HP; the damage dealers, repair tasks, and damaged-state visuals belong to threats and combat, and raiders breaking doors depends on them)

---

## Related Documents

- [Drawing system](./drawing-system.md): the shared drawing tools, snapping, Drawing Settings, and the key guide
- [Rooms](./rooms.md): room types, ownership, bonuses
- [Doors](./doors.md): when a door is open or closed, and the settings to keep it open or lock it
- [Crafting](./crafting.md) — material production chains
- [Entity Capabilities](./entity-capabilities.md) — capability advertising
- [Task Chains](../colonists/task-chains.md) — hauling and build task flow
- [Work Priorities](../colonists/work-priorities.md) — Construction work type
- [Vector Graphics](../../features/vector-graphics/README.md) — procedural vector pipeline

---

## Addendum: drawing tool decisions

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What the drawing tools settle, over what, and why, where the sources give a reason.

- **"The perpendicular from the first point."** The owner's words, read as the guide perpendicular to the first edge: through point 2 it places point 3, and through point 1 point 4.
- **A rectangle tool, as the default.** Chosen over freeform-only drawing, which an earlier draft had: a first-time player draws a square building in two clicks, and freeform is one choice away.
- **Common lengths.** Chosen over an earlier draft in which lengths did not match: a row of shacks needs the first one's sides again.
- **Walls take the same guides as foundations**, mid-floor chains included, and wall corners are guide points: walls square a rotated chain as a foundation does.
- **Alt drops every guide**: one key is true freeform; the adjacency snaps stay, since they are adjacency, not style.
- **"Align to existing buildings"**, over "Align to existing foundations": the one switch gates everything that comes from existing structures, walls included, nearby directions as well as corners.
- **The shape's guides through the first point catch by angle**, as those through the previous point do, over distance only: it is what makes the closing corner of a rotated rectangle as easy to hit as a right-angle turn.
- **A crossing beats a common length**, over letting the length win (the config switch `commonLengthBeatsCrossing`, off): a crossing fixes the point.
- **The rectangle tool cannot rotate**, over a rotated rectangle: rotated buildings are Freeform work.
- **The close hint is the key guide's "Click point 1" row and the strip's "Click origin to close"**, over a hint drawn on the canvas.
- **The key guide starts open in each game, and collapsing it is not saved**, over remembering the fold: the panel is for new players.
- **Walls match a foundation edge's inset length** (4.796 m off a 5 m edge under a 0.2 m wall), over the edge's own length: a wall drawn to match an outer-face-flush perimeter wall comes out the same length, at the cost of an odd-looking number.

## Addendum: drawing presets decisions

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What the Drawing Settings presets settle, over what, and why, where the sources give a reason.

- **The prototype's three presets, as they behave there**, from the owner: "whatever we had in the html/js demo I approved. we want the same behavior." and "Add the presets". Of snapping he also said "no key to toggle, just hold to disable", so the presets add no key.
- **One-shot, with no highlight**, chosen in the build, not by the owner, as in the prototype: a preset is a shortcut to a set of switches, not a mode, so nothing remembers which was pressed.
- **The tool a preset sets is a saved setting**, chosen in the build, not by the owner, over a tool remembered within one game: the preset changes the tool from Settings, where no game may be running, so the tool lives with the other Drawing Settings, and the tool last picked persists between games and launches.
- **A shape in progress survives a preset**, chosen in the build, not by the owner, over the prototype, where a preset press drops it: here Settings is a full screen that hides the game and holds it paused underneath, so the shape is kept with its tool, and the preset's tool comes on when that shape is placed or dropped.

## Addendum: playtest decisions, 2026-11-30

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What the owner's playtest of the drawing tools on 2026-11-30 settled, over what, and why, where the sources give a reason.

- **Right-click keeps the wall chain's placed segments**, from the owner: "when building wall segments, after the first segement is placed, right click should exit and leave the previously placed segements, not remove them". Right-click already ended the chain as Esc does; what changed is the exit, and the segment check below.
- **A wall segment is checked along its length when it is placed**, chosen in the build, not by the owner, over checking the whole chain only when it ends: the owner's "not remove them" reproduced on a blueprint foundation not yet cleared of trees, where each point stood between trees and was placed, but a segment crossed a trunk, so ending the chain refused all of it and every placed segment went. A segment that would be refused is now refused as it is drawn, and what the chain shows is what it builds. The same holds for every refusal the end of the chain makes, a crossing or an overlap with another wall included: the tester's chain over a foundation holding ten wall blueprints showed green and built nothing.
- **Right-click leaves the wall tool at every stage**, chosen in the build, not by the owner, over leaving only once a segment is placed: with only the first point placed it drops the point and leaves, and with nothing placed it leaves, as it did. Esc keeps its two steps, ending the chain and then leaving, so a player who wants another chain has Esc or Enter.
- **No grid in the Rectangle tool**, over the prototype's grid (1 m, or 0.5 m in Drawing Settings), from the owner: "when in square mode, it should not snap to a grid on the first point (or any point)", and "we are deliverately non grided, thats the whole point of this engine!" Both corners go where the pointer is unless existing geometry catches them; the grid spacing setting and the cross drawn on a grid point went with the grid.
- **The Rectangle tool takes the Freeform tool's geometry snaps**, from the owner: "yes, the rectangle snap should snap to the same geometry snaps that freeform does if they exist." Read in the build, not by the owner, as the adjacency snaps to existing corners and edges, with the Freeform tool's radii, on both corners, and not the helper guides: the rectangle still takes no guides, angle steps, or common lengths. An edge catches the corner at the nearest point on the edge, as in the Freeform tool, and the rectangle has no switch of its own for these snaps.
- **The rectangle's sides round to the zoom's step from the first corner**, chosen in the build, not by the owner, over leaving the second corner where the pointer is: with Round lengths on, the width and depth round as a Freeform segment's length does, and an existing corner or edge wins over the rounding, as adjacency does in the Freeform tool. The first corner has nothing to measure from and is not rounded.
- **The drawing shows what the prototype draws**, from the owner, who wants it "exactly as it was in the prototype" and saw no guides in the test runs. Three departures from the prototype are withdrawn: guides along the segment being drawn now draw over it, the angle step's ray and guides through the previous point included, over leaving the solid line to show them; the corner and edge rings mark what the point landed on in every tool, over the wall and rectangle tools alone; and the pointer's ring and pull line draw, over the operating system's pointer alone. The foot of a squared edge hit and the wall tool's raw-corner dash came with them, as the prototype draws both.
- **Catch distances are screen distances**, from the owner: "the catch distances should be zoom-level adjusted". Each is the metres tuned in the prototype at its 40 px per metre, held as that many window pixels at every zoom; the game's default view is 24 px per metre, where the metres had made every catch 2.5 to 3.3 times smaller on screen than tuned. Not scaling them by the Interface size was chosen in the build, not by the owner: the pointer and the world are not scaled by it either. The close radius's own floor at far zoom went with the rule. The placement tool's flush slide shares the edge catch; its alignment range stays a world range, like the guide range.
- **The rounding step comes from the zoom, in bands**, from the owner: "the snap 0.1m should essentially just be the minimum at max zoom, we never need to be more precise than that. as you zoom out, it could snap to 0.5m then 1m, then 5m as you get further away. not a sliding scale, but discrete snap points along the zoom band". The band starts (48, 16, and 6 px per metre) were chosen in the build, not by the owner. This reverses "The length increment is in meters, the same at every zoom" above.
- **The helpers default on**, from the owner: "note, I didn't change any settings at all. I expected the default settings to have the snap behavior on like the prototype, not opt in". This reverses the earlier off defaults for every helper, Angle steps included: a new player's Freeform and wall tools start as the prototype's Freeform with helpers, and the Basic and Freeform presets turn them off. Defaulting the two readouts, Guide distances and Angle readout, on along with the six snapping helpers was chosen in the build, not by the owner, to match that preset. A settings file saved before keeps the helper values it stored: there is no migration, by the owner's word ("we don't need backwards compat for settings, this game is pre-release").
- **At far zoom a catch is many metres**, an observation, not a choice: a fixed-pixel catch is that many pixels at every zoom, so at 2 px per metre the 12 px common-length catch is 6 m. The prototype behaves the same.

## Addendum: enclosed look decisions

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What the enclosed look settles, over what, and why, where the sources give a reason.

- **Everything in the room darkens**, over the floor alone with colonists and furniture left bright: "everything. we'll do lighting later."
- **Every closed room, doors and windows included**, over only rooms with no windows.
- **About 5%, one layer independent of sight**, over a stronger floor shade and over a look that differs from the out-of-sight darkening: a small tunable darkening that adds with player visibility as its own layer.
- **At once when the room forms, the pulse separate**, over appearing with the formation pulse: the shade is the lighting changing, the pulse a notification, and they have different reasons.
- **Open-air enclosures wait for roofs**, over leaving courtyards and pens out by some other rule: walled courtyards, animal pens, a courtyard inside a building, and roofs over spaces walls do not enclose all come with the roof tool ([Roofs](./roofs.md)).
- **A flat fill over the room**, over a dark band along the inside of the walls (needs a general polygon inset the geometry library does not have) and over a shadow cast outside the walls (reads as wall height more than enclosure).

## Addendum: closing wall decisions

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What keeps a builder from shutting himself in, over what, and why, where the sources give a reason.

- **Both protections, no rescue**, over the stand side alone and over a rescue for a colonist found shut in: the builder of a closing wall stands outside the room it closes, and a wall does not complete while a colonist the player controls stands in it; "same intent, different mechanisms. good to have both as protection. no rescue though, worst case is the player destroys the wall."
- **The builder ends outside the room**, from the owner: "we want to make sure the final "work" location that the colonist stands is outside the shape, so that when it finishes they're not trapped." Read as: outside whenever the room it closes has no way out, either side when it has one.
- **The closing wall waits for its builders, for builders of other walls inside, and for anyone inside on the way out**, chosen in the build, not by the owner, over waiting for its own builders only: a free builder going out, or the builder of a partition inside, would otherwise be shut in by the last wall. So would the builder of the wall beside it, when both finish at once, so it waits until he has picked what he does next. It does not wait for someone whose task keeps them inside (crafting, eating, or sleeping there), under "no rescue".
- **A way out is a built door to open ground, room to room**, over any opening: a window does not let a colonist through, and a door blueprint is no door until it is built.
- **Only a colonist the player controls holds the wall; anyone else steps out of it**, chosen in the build, not by the owner, and narrowing the spec's earlier "no colonist in its footprint": a colonist left to themselves in the band could otherwise hold the wall without end, and one the player placed there is the player's to move.

## Addendum: walls over clearable ground, 2026-11-30

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. Why a wall is no longer refused for a tree, from the owner's playtest on 2026-11-30.

- **A wall has no ground of its own; its foundation answers for it**, from the owner: a wall drawn along a foundation's edge, a tree standing just outside the corner with its trunk over the edge, read red, "shows this is not buildable", then "maybe this tree overlap? too close?". On the cause he said: "the wall is on/within the foundation. walls by the definition need to be within the foundation footprint, never beyond." Read in the build from that correction: a wall segment reads only the terrain under it (water, a stream, unexplored ground), is never refused for what stands there, and never orders clearing itself.
- **The foundation clears a trunk over its edge**, chosen in the build, not by the owner: the trunk's collider reached about 0.1 m over the edge, so the fault was the foundation's, which took only what stood with its centre on the footprint. A thing outside now counts when its collider, as the nav mesh holds it (its 50 mm pad included, so nothing colonists walk round is left inside the floor), meets the footprint; one that stops short of the edge stays. A wall builds only once its foundation is built, so its band is clear by then.
- **A built floor is not kept clear**, chosen in the build, not by the owner: a wall blueprint on a built foundation is built through anything that arrives in its band later (a tree or rock the dev tools put there), since keep-clear ends at Built and nothing in the game puts one there today.

## Addendum: Modify, the first piece, 2026-12-03

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What Modify chose where the spec and the owner's rulings were silent.

- **Ctrl confirms the side the chain is drawn on**, chosen in the build, not by the owner: the side the chain runs on already tells an addition from a cut, so points go down on either side while the chain stays on one, the chain draws in the current mode's colour, and the commit click refuses a mode and a side that disagree, with "hold Ctrl to cut" for an addition drawn inside (the owner's wording, 2026-12-11) and "must attach to the foundation from inside" for a cut drawn outside.
- **The reasons say "the foundation"**, chosen in the build, not by the owner: foundations have no number names, so "Must attach to Field 2 at two points" reads "must attach to the foundation at two points", and "Start on Field 2's edge" reads "start on the foundation's edge", in the code's lower-case reason style.
- **Refusals the two-point model cannot produce are not built**, chosen in the build, not by the owner: a chain attached at two points cannot cut a new hole or remove the foundation whole, so "Would enclose a hole" has no code. On a foundation without a courtyard it cannot split it either; round a courtyard it can, which reads "would cut the foundation in two" or "would take off two separate parts". The one way it adds or removes nothing is a chain running along the outline, which reads "nothing to add" or "nothing to remove".
- **An addition wraps around when it leaves none of the foundation's corners on the new outline**, chosen in the build, not by the owner, for the drawing system's "or wraps around it": the stretch of outline the addition replaces holds every corner of the foundation, and neither end of the chain landed on one. It reads "must attach to the foundation at two points". A bump on one edge, and an addition round one, two, or three corners, stay valid. The rule catches only a chain that goes round the whole foundation from one edge back to the same edge with both ends off its corners; one that ends on a corner, or whose ends are on adjacent edges, is accepted as an ordinary addition (it never accepts an invalid shape).
- **A chain crossing the foundation's edge says so**, chosen in the build, not by the owner: a segment crossing the outline to its other side reads "crosses the foundation's edge"; one that only touches it keeps "must attach to the foundation at two points".
- **An end beside a corner lands on the corner**, chosen in the build, not by the owner: an end on the edge closer to a corner than the minimum vertex spacing (0.5 m) would leave the outline two points too close together, so it takes the corner, caught out to the larger of the corner catch and that spacing. Where nothing catches it (the dev verb), it reads "too close to the foundation's corner".
- **The piece added or cut takes Freeform's faint fill**, read in the build from the drawing system's look ("From three points on, a faint fill previews the closed polygon", and Modify draws in Freeform): the closed polygon the chain makes with the outline fills faintly in blueprint blue for an addition and in the subtract colour for a cut. A commit refused for its shape draws no piece; one refused for the ground it adds (unexplored or not buildable) draws it red.
- **The strip reads the outline the commit would leave and the change**, chosen in the build from the config strip above ("Modify foundation (wood)", then the area and how much it changes by), over the drawing system's "the area the edit adds beside the target's total". Until the click would commit, it reads the target's own area.
- **Ctrl and Alt held together are neither read**, read in the build from the drawing system's "the tools never read them as a pair": with both down, the mode follows the toggle and the point snaps.
- **A cut that halves the foundation exactly keeps the half holding the corner, other than the chain's ends, with the least y, then the least x**, chosen in the build, not by the owner: the smaller part is always the cut, and a tie has none, so the rule picks the same half whichever way the chain is drawn.

## Addendum: Modify, the blueprint cut, 2026-12-04

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What the cut on a blueprint builds, and what it chose where the spec and the owner's rulings were silent.

- **Built**: a cut on a foundation blueprint goes through once materials are delivered or work is done, and a cut over wall and opening blueprints goes through and cancels them. "materials already delivered" refuses an addition alone. The blueprint keeps what the smaller foundation needs and the rest drops on the ground; the wall blueprints whose band does not lie wholly inside the outline the cut leaves are cancelled in the same commit, with the openings on them, under the owner's "walls by the definition need to be within the foundation footprint, never beyond".
- **The strip says "Cancels"**, chosen in the build, not by the owner: a cut on a blueprint cancels and demolishes nothing, so in place of the spec's `Demolishes 3 wall segments, 1 door` the strip's hint line reads `Cancels 2 wall blueprints, 1 door` in the warning colour while the click would commit a cut that takes walls, the openings counted by type. A cut that takes nothing keeps "Click the edge to finish".
- **A wall goes when its band leaves the outline**, chosen in the build, not by the owner, for the spec's "whose footprint overlaps the removed part": a wall goes exactly when its full-thickness band is not wholly inside the outline the cut leaves, the complement of a wall still on its host, so a wall whose band straddles the new edge goes and one the cut passes near with its whole band inside stays. A kept wall meets every wall rule still, since the only one a foundation answers for is that containment, and a wall cancelled beside it only frees an opening's room at the junction.
- **The excess drops on the ground the cut freed**, chosen in the build, not by the owner: "drop at the site" read as a point inside the removed part, so the piles never land on a floor still being built.
- **The work done keeps the share of the area the cut leaves**, chosen in the build, not by the owner: work is spread over the floor, so the work done on the removed part is lost and the work bar keeps its fraction, with less work done of less to do.
- **The blueprint keeps its phase**, chosen in the build, not by the owner: a cut only shrinks the footprint, so clearing that was done stays done, and the next construction tick decides the phase again (a site whose deliveries now meet the smaller need checks its footprint and starts building). An addition still goes back to clearing for the ground it adds.
- **No placed object stands on a blueprint's removed part**, read in the build: furniture is never set up on an unbuilt foundation, and ground drops keep off one, so the spec's "placed objects standing in it are uninstalled" has nothing to act on for a blueprint and is built with the cut on a built foundation.
- **Wall blueprints on a blueprint foundation hold nothing in play**, read in the build: their hauling waits on a built host. One the dev tools supplied drops what it holds at its site when the cut cancels it, as any cancelled blueprint does, and loses the work done on it.

## Addendum: Modify, the built cut, 2026-12-04

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What the cut on a built foundation builds, and what it chose where the spec and the owner's rulings were silent.

The owner's words that govern it:

- "modify should be able to shrink foundations (and blueprint foundations) and should demolish the walls that overlap the removed part and uninstall any objects that were installed in that part."
- "the wall is on/within the foundation. walls by the definition need to be within the foundation footprint, never beyond."
- "I don't understand. Walls must be demolished before deconstruction begins. Deconstruction is a task just like construction and starts as a blueprint / pending order"
- On a wall that runs across the cut line: "Yes, whole segment"

- **Built**: a cut on a built foundation goes through. The click places a pending order to remove the part, the mirror of a blueprint: the outline stays whole, and keeps hosting its walls, until the order's floor work is done. Every wall on the foundation whose band does not lie wholly inside the outline the cut leaves comes down first, the whole segment, its stretch on the kept floor included: a built one is marked for demolition and its openings go with it, and a wall blueprint or a wall still being built is cancelled at once, its delivered materials dropped at the site and its work lost. Once no such wall stands, builders take the floor of the part off as demolition work; the outline becomes what the cut left, and the part's share of the floor's materials refunds as any demolition refunds, the rest refunding with the foundation's own teardown. Before the click the strip lists what the cut takes, what is built as demolished and what is not as cancelled ("Demolishes 2 wall segments, 1 door; cancels 1 wall blueprint"). While the order is pending the part is drawn over the floor in the cut's colour and takes nothing new: a wall drawn or edge-filled onto it, an item placed or moved onto it, a ground drop or a crate set down on it, a new foundation flush against its outer edge, and another Modify of that foundation are refused ("being removed", "Being removed" on an item's ghost, "finish the pending removal first"). Demolish and Demolish building on the foundation cancel the order outright, and the whole floor refunds once with the foundation. The panel hides Modify while a removal is pending.
- **Fixed with it**: a wall drawn to end on the middle of a wall marked for demolition split that wall into two unmarked halves with all their work, cancelling the demolition and holding a removal waiting on it for ever. The join is refused, "the wall is being demolished", the words the opening tool uses.
- **Loose items and crates on the part are carried off it before its floor work opens**, the spec's "hauled off it before the floor goes", the way a new building site is cleared of them. The work is Hauling, starts once no wall reaches over the part, and goes to the nearest ground off every site, off the floor that stays too where there is such ground. With nobody let to haul, the floor waits.
- **A cut over an installed item is refused**, chosen in the build, not by the owner: until uninstalling exists, a cut whose part meets an installed item or a pending install target by its body or flat footprint reads "an item is installed there".
- **A new foundation flush against the outer edge of a part being removed is refused while the removal is pending**, chosen in the build, not by the owner: once the floor is gone it could leave a gap narrower than pathing clearance that the clearance rule never judged. One flush against the floor that stays, touching the cut's ends, is fine.
- **Colonists standing on the part are neither waited on nor stepped off**, chosen in the build, not by the owner, for the spec's "as build work does". When the outline shrinks, a colonist standing there is on open ground.
- **The order is a record of its own beside the foundation, not a second foundation**, chosen in the build, not by the owner: a removal record holds the part and the outline it leaves and an order entity carries its demolition work and its share of the materials, so no two foundations overlap and the drawing tools can refuse "being removed" from the record. It is selectable, as the [addendum of 2026-12-11](#addendum-modify-cancelling-a-removal-2026-12-11) says.
- **The two refunds sum to the whole floor's**, chosen in the build, not by the owner: the part's refund is the whole floor's refund less the refund of what is left, so rounding down each half never loses a unit of material across a cut and a later demolition.
- **Modify closes after a cut on a built foundation**, chosen in the build, not by the owner: the foundation takes no other change until the removal is done, so the tool goes and the foundation stays selected. A cut on a blueprint and an addition keep the tool open as before.
- **A neighbour already flush against the part may still change**, chosen in the build, not by the owner: only a new touch of the part's outer edge is refused, judged as the stretch of the edge touched, so a foundation already against it keeps that stretch through any other change, or touches less of it, but may not touch more.

## Addendum: Modify, cancelling a removal, 2026-12-11

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What the next piece of Modify builds: a pending removal on a built foundation can be selected, has its own panel, and can be cancelled.

The owner's ruling, asked "when you cancel a floor removal after its walls have started coming down, do unstarted walls stay up, or do all ordered walls still come down?": "the unstarted walls still stay up".

- **Built**: a click on the part being removed selects the removal; a click again on the same spot goes down to the foundation. Its panel reads the area, the foundation it comes from, its state ("Waiting on walls (2 walls, 1 door left)", or "Removing floor" with a work bar), what comes back, and Cancel. The foundation's panel reads the pending removal the way it reads a pending extension ("Removal: 16.0 m² (waiting on walls)"). Cancel withdraws the orders the removal placed on walls, doors, and windows nobody has started on; anything started finishes, and nothing already down comes back.
- **The removal records the orders it placed**, chosen in the build, not by the owner: the built walls the cut took that were not already ordered down, and the doors and windows on them that were not. Cancel withdraws only those, so a wall the player ordered down himself, before the cut or after it, stays ordered: his own Demolish on a wall or opening the removal ordered takes it off the removal's list.
- **Started means work has gone into taking it down**, chosen in the build, not by the owner: a wall, door, or window whose teardown has had any work keeps its order and finishes. A colonist who has only stepped up to it has not started it. One whose order is withdrawn keeps every bit of its build work.
- **A colonist on his way to a wall whose order is withdrawn lets it go**, chosen in the build, not by the owner: the teardown is no longer offered, so at his next decision, or at once if he has arrived, his chain ends and he takes other work. Teardown holds no claim, so nothing is left held.
- **A door already coming out of a wall nobody had started on finishes, and the wall stays**, chosen in the build, not by the owner, from the same rule: the player is left with a whole wall where the door was.
- **Cancel is offered until the floor is being taken up**, chosen in the build, not by the owner: once builders have put work into the floor the removal finishes, and the panel has no Cancel. Demolish and Demolish building on the foundation still cancel it at any stage; Demolish building cancels it first, so its own orders on every wall stand.
- **After Cancel nothing is selected**, chosen in the build, not by the owner, with a toast, "Removal cancelled: The floor stays". Selecting the foundation put its panel where the removal's had been, with Demolish building where Cancel was, so the second click of a double-click on Cancel ordered the whole building down. A selected removal that finishes, or that a demolition of its foundation cancels, leaves nothing selected the same way.
- **Cancel brings back nothing the cut cancelled**, chosen in the build, not by the owner: a wall or opening blueprint, or a wall still being built, that the cut cancelled stays cancelled; its delivered materials were dropped at the site at the cut, not lost.
- **The panel's fields**, chosen in the build, not by the owner: the title "Wood Floor Removal", "From" naming the foundation, "Returns" the part's share of the floor's refund as it stands, "nothing" when it is none.

## Addendum: walls join on rounded ends, 2026-12-11

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What changed: a wall end that lands on another wall to within the millimetre's rounding joins it, at any rotation, where before only an exact touch did, so a rotated room could not be partitioned and a flush wall drawn after a partition was refused. The owner made no decision on this piece.

- **The tolerance is 1.41 mm (the square root of 2), from the centre line**, chosen in the build, not by the owner: one rounding to the millimetre moves a point up to 0.71 mm, and a junction carries two, the arriving end and the rounded ends of the wall it lands on (or, for a flush wall drawn after a partition, the partition's end and the flush wall's own corners, each up to 0.71 mm off the one inset line). It welds nothing a player meant to keep apart: the thinnest wall is 0.15 m, so two walls whose centre lines come within 1.41 mm already overlap each other's bands and were refused before; the shortest wall is 0.5 m, far more than twice the tolerance, so an end can't rest near both ends of a wall at once.
- **The join is at an existing point, never a computed one**, chosen in the build, not by the owner: the arriving end, or the end the new wall passes through. The wall it lands on is split there.
- **A wall keeps the line it was drawn as**, chosen in the build, not by the owner: each piece of a split wall carries the two original ends of the wall it was cut from, the snap puts an end on that line, and an end rests on the wall when it is within the tolerance of that line, not of the piece the last split left. So every point along a wall stays within 1.41 mm of the line between its original ends however many walls join it, and within 0.71 mm when the snap placed the ends. Measured against each piece instead, bends added up: up to 15 mm off the line with partitions 1 to 0.25 m apart along 10 and 20 m walls, past the 2 mm of the flush inset that keeps a wall's band on its foundation.
- **A join makes the junction angle with every wall at the join**, chosen in the build, not by the owner: at least 30 degrees with each wall meeting at the join point, both pieces of a split wall, and both sides of a new wall an existing end rests on. A straight continuation from a free end is fine. Below it the join reads as a corner too tight. The angle is the walls' as drawn, measured along each wall's line rather than a short piece of it, and a corner or join is refused only when it is tighter than 30 degrees by more than rounding to the millimetre can turn it on the shortest wall (a third of a degree), so one drawn at 30 degrees is never refused for where its rounded ends land, and one at 29 is. A chain's own corners are held to the same limit and allowance. Before, any exact touch joined at any angle and skipped the overlap check, so this also refuses exact touches under 30 degrees, which the spec's junction angle meant to refuse all along.
- **A join that would leave a piece outside its foundation is refused**, chosen in the build, not by the owner: it reads as wall off the foundation and nothing is placed. The flush inset's 2 mm doesn't rule it out by arithmetic for snapped ends (three roundings of up to 0.71 mm each leave -0.13 mm at worst), but a sweep of 4.32 million snapped joins on flush walls refused none, the smallest margin 0.23 mm; a raw pointer can reach it.
- **An end within the tolerance of another wall's end, not on it, joins neither**, chosen in the build, not by the owner: a junction there would leave a piece of wall no longer than the rounding. The bands overlap, so it is refused as overlapping. This also refuses an exact T-junction within 1.41 mm of a free wall end, which used to leave a 1 mm wall; a 1 mm stub is not a wall.
- **An end resting on two walls at once joins neither**, chosen in the build, not by the owner: it sits within millimetres of where they meet, and the bands decide as they did for an exact touch there.
- **A split wall costs what the wall cost**, chosen in the build, not by the owner: the pieces need, of each material, what the wall needed, shared by length in whole units that add up to it, rather than each priced and rounded up on its own, which made a 7 Wood wall cost 8 once split. What was delivered is shared the same way, capped at what each piece needs, and the work done by length, so a fully delivered wall's pieces are fully delivered. A built wall splits into built pieces holding exactly what they need, so taking both down returns no more than the wall would. Before, a split dropped the wall's entity and its pieces started from nothing, losing what had been delivered; it showed only for an exact T-junction then, and every rotated partition makes one now.
- **A selection of a wall that a join splits goes away**, chosen in the build, not by the owner: the wall is gone, replaced by its pieces, so its panel closes rather than showing a wall that no longer exists, as it did for an exact T-junction before.

## Addendum: wall clearance at any angle

A supplement, not part of the spec. Where it and the spec disagree, the spec is right.

- **The clearance holds at any angle**, chosen in the build, not by the owner: it used to be checked only between walls exactly parallel to the millimetre, so on a rotated foundation two opposite walls closer than the clearance were often taken (rounding leaves them a hair off parallel), and a wall end stopping 0.1 to 0.7 m short of another wall's face was always taken. Both are refused now, inside a room too.
- **Ground a wall stands in is no gap**, chosen in the build, not by the owner, because there is nothing to pass through there: where every short run of open ground between two walls' faces passes through a third wall, the gap is none, at every angle, exactly parallel included. Partitions meeting an 8 m wall from either side 0.3 to 0.9 m apart are taken, in either order and at every thickness, as long as some of the wall is left between their joins (Room for the joins): the joins of Heavy ones take 0.3 m, so those need to be a little farther apart than that; on the same side of it they leave a slot and are refused. A room drawn from a point on another room's outside wall a few tenths of a metre off its corner, its first wall in line with that room's wall, is taken: the wall the two meet stands between them.
- **A corner of walls is not a gap**, chosen in the build, not by the owner: two walls nearer than the clearance with open ground between them are still fine when they meet at the junction angle or more and either touch, to within the rounding allowance below, or are connected by walls that stand beside where the two come near, with neither ending free within the clearance of the other. Walls that connect them only somewhere else, round the far side of a room, close nothing there. A wall end that stops a few centimetres short of the next corner is a crack and is refused, even though a colonist could not pass it. Walls side by side under the junction angle with open ground between them are a slot whatever joins them.
- **Measured as drawn**, chosen in the build, not by the owner: two walls drawn exactly the clearance apart are never refused for where rounding to the millimetre puts their corners; the allowance is the 4 mm the seam rule takes for the same roundings.
- **One set, one verdict**, chosen in the build, not by the owner, so a verdict never hangs on drawing order: the chain so far with the point being placed, and the walls it meets, are judged together at each hover and click, and the same walls get the same answer whatever order and direction they are clicked in. Whatever a commit stores passes the rule as a set.
- **The open end waits only for a close that would build now**, chosen in the build, not by the owner, so a point drawn valid is never one the close then refuses: the wall back to the first point must be at least the shortest wall, meet the walls at both its ends at the junction angle, cross no wall, stand on buildable explored ground, and leave every wall the clearance. A Heavy room with one corner cut by a 0.5 m wall closes from every one of its six corners either way round, its last point beside the first wall valid because the wall back to the first point would build. A chain whose last point is 0.4 m from its first wall where the wall back would meet that wall at 11 degrees is red, and so is a sloppy last click 0.14 to 0.35 m short of the first point, whose wall back would be under the shortest wall. The wait is for closing on the first point only: a cut corner onto some other wall, or a dog-leg drawn 0.5 m short of a wall to turn onto it, is refused at the point that stops short.
- **A first point is judged with its wall**, chosen in the build, not by the owner: a first point is legal wherever it was before, and its wall's verdict is the same whichever end it is drawn from, so a 0.7 m stub from open floor into a wall is taken drawn either way. The wall's own judgement refuses any slit a free start would leave.
- **A cut corner against a wall that runs on past it is a slot**, chosen in the build, not by the owner, because the stretch beyond the cut is open ground narrower than the clearance: cutting the corner of a 6 by 4 m room whose side wall already stands to the corner, with legs of 0.6 or 0.8 m, leaves that wall's end beyond the cut 0.6 to 0.8 m from the end of the other side's wall, in any drawing order. Legs of 0.9 m and more leave the clearance and build in either order. With the standing wall ending where the cut meets it, a 0.6 m cut builds with the room started from the wall's end or with the cut drawn first; drawn toward the wall, the cut's start is a short leg's turn and is refused.
- **Across a seam**, the spec's own rule (Host Foundation), restated: the seam rule decides where two walls on foundations that meet are closed, where they meet each other or through walls joined to them that are themselves within the clearance of both. Everywhere else between them the clearance holds, as on one foundation, since one foundation is what they become.

## Addendum: click priority, 2026-12-14

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What the click priority list settles, from the owner.

- **Placed things and loose items take a click before the door or wall they stand against**, from the owner: "its better that loose items select over doors." The list puts colonists, stations, furniture and other placed objects, loose items, and trees and rocks above openings, wall segments, a pending removal, and the foundation. Among creatures only colonists are selectable, and terrain is not selectable. The reason, chosen in the build, not by the owner: the small thing in front is what the player is aiming at.

## Addendum: cancel and demolish on a blueprint, 2026-12-14

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. What a blueprint's button does once colonists have started on it, from the owner: "demolish" if some work has been done "cancel" if no work has been done.

- **The button names what it does**, from the owner: a foundation, wall, or opening blueprint with no build work done reads Cancel, and is removed at once, paused or not, with its delivered materials dropped at the site (in a paused game the materials appear when time runs). One with any work done reads the built structure's button (Demolish foundation or Demolish building, Demolish segment, Demolish), and builders take it down as demolition work, refunding the same percentage of materials as any demolition. Delivered materials alone, with no work done, still cancel.
- **The toast says which happened**, chosen in the build, not by the owner: "Blueprint cancelled" ("Blueprints cancelled" for a building) after Cancel, the demolition toast after Demolish.
