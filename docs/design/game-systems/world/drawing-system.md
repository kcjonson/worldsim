# Drawing system

One set of drawing tools for everything the player draws on the ground, such as foundations, walls, fields, dumping zones, and paths, among others. Each of those is a **use** of the drawing system. The system owns how a shape is drawn (the modes, snapping, guides, rounding, the drawn feedback, the keys, Modify, and the player's Drawing Settings); each use owns what its shape is, what it refuses, and what happens once it's committed, in its own spec.

## Design pillars

1. **No grid, anywhere.** The world is deliberately not gridded. Nothing snaps to a grid and no tool offers one; a point lands on existing geometry when existing geometry is near, and otherwise where the pointer is.
2. **Three levels of drawing.** A new player meets the simplest tool first, a two-click rectangle. A brush is the next step up, for areas that follow the land, and freeform drawing, point by point, is the most control. A first colony shouldn't die, and a first-time player shouldn't leave, because the tools asked too much at once.
3. **Adjacency kept, style escapable.** Landing on an existing corner or edge is adjacency, and in Freeform and Polyline it holds under Alt. Everything else that moves the pointer (guides, angle steps, common lengths, rounding) is style, and holding Alt drops it. Rectangle under Alt takes the raw pointer with no adjacency, and Paint has no snapping at all.
4. **What the preview shows is what the commit makes.** A part the commit would refuse reads red with its reason as it's drawn, and the click places nothing. Nothing is refused after the fact, except where the world changes under a Polyline chain still being drawn.
5. **One model for every use.** The same modes, keys, snaps, and Modify work the same way wherever they appear. A use picks which modes it offers; it never redefines one.

## Concepts

| Term | Meaning |
|------|---------|
| Use | A thing drawn with the system (a foundation, wall, field, dumping zone, or path, among others). Declares its modes and rules (below) |
| Mode | How a shape is drawn: Rectangle, Freeform, Polyline, or Paint |
| Shape | What a mode produces: an area (a polygon: Rectangle, Freeform, Paint) or a chain of segments (Polyline) |
| Snap geometry | The existing shapes whose corners and edges a point can land on, which the use names |
| Catch | The distance within which the pointer takes something (a corner, an edge, a guide, a crossing, the close, a common length), in screen pixels |
| Guide | A line through a point along a direction, drawn while the pointer is on it |
| Helper | A Drawing Settings switch that turns on one kind of snapping together with what it draws |
| Commit | The moment a shape, a segment, or a painted area becomes the use's: a blueprint, a field, a zone |
| Modify | Changing an existing shape: select it, choose Modify, then draw to add to it or hold Ctrl to cut from it |

## Uses

The uses below are examples, not the whole list; any new thing drawn on the ground is another use, declaring the same things.

| Use | Modes | Snap geometry | Modify | A conflict | Spec |
|-----|-------|---------------|--------|------------|------|
| Foundation | Rectangle, Freeform | Foundations (blueprints included), fields, zones, stockpiles, and paths | Yes, by the foundation's rules | Refuses | [Building & Construction](./building-construction.md#foundations) |
| Wall | Polyline | Foundations (at the wall's inset) and walls | No | Refuses | [Building & Construction](./building-construction.md#walls) |
| Field | Rectangle, Freeform, Paint | Fields, stockpiles, zones, paths, and foundations | Yes | Refuses | [Farming](./farming.md#drawing-a-field) |
| Dumping zone | Rectangle, Freeform, Paint | Zones, stockpiles, fields, paths, and foundations | Yes | Refuses | This spec |
| Path | Rectangle, Freeform, Paint | Paths, zones, stockpiles, fields, and foundations | Yes | Refuses | This spec |

The [colony order](./colony-orders.md) tools borrow Rectangle's gesture to pick things on the map, but they draw no shape and aren't a use: nothing is placed, so none of this table applies.

Paint is for areas whose edges follow the ground (fields, dumping zones, and paths, for example), never for foundations, whose edges are walls.

Drawing makes new shapes only. No area is drawn on top of another area, of any kind: a field over a field, a field over a foundation, a dumping zone over a stockpile, and a foundation over a foundation are all invalid shapes, which read red with their reason ("Overlaps Field 2") and place nothing. An area that only shares an edge with another is a new area beside it; foundations of one material [become one](./building-construction.md#foundations-that-touch) there once built. Whether two areas may touch at a single corner is the use's: fields, zones, and paths may touch each other and a foundation at a corner, and a foundation's clearance rule refuses a corner touch with another foundation. No field, zone, or path has holes, and a shape of theirs that would enclose ground it doesn't cover (a Paint movement that closes a ring, say) is invalid ("Would enclose a hole"). Foundations that close a ring round open ground become [one foundation round a courtyard](./building-construction.md#foundations-that-touch). A wall is not an area: it stands inside its host foundation and meets other walls only at junctions, by the wall's own rules ([Building & Construction](./building-construction.md#walls)). An existing area changes only through [Modify](#modifying-a-shape); nothing drags an existing shape's points.

A use declares:

- Which modes it offers, and which one a new player meets first (Rectangle wherever it is offered; the wall's only mode is Polyline).
- Its snap geometry, and any extra snaps of its own, in its own order (the wall tool's wall endpoints, points along walls, and foundation corners and edges at the wall's inset).
- Whether it has Modify, and what a cut may and may not leave.
- What it refuses: other areas, and ground it can't stand on (water, for a foundation or a field). Every conflict refuses: the shape reads red with its reason and the click places nothing. Nothing is ever left out of a shape to make it valid.
- Its shape rules: the minimum area, the most points its outline may have, and any constraints of its own (a foundation's corner angles and clearances exist for pathing, and a field has none of them).
- What its config strip adds to the shared one: material, crop, readouts.
- Its own keys, if any (the wall tool's Ctrl+click edge fill, the field tool's Q and E for row direction).

## Levels of drawing

1. **Basic: Rectangle.** Two clicks, or a drag, make an axis-aligned rectangle. Each corner lands on existing snap geometry when it's near, and otherwise where the pointer is; the sides come out round.
2. **Paint**, where the use offers it. A brush follows the pointer and the area is what it passes over: one movement, nothing to place point by point, and nothing snaps.
3. **Freeform.** Any polygon, point by point, the most control. It starts with every helper in [Drawing Settings](#drawing-settings) on, each switching on one kind of snapping together with what it draws. They are independent: a player can take one, several, or all. With every helper off it still lands on existing corners and edges, closes on its first point, and rounds segment lengths; nothing else pulls the pointer.

A use without Paint, a foundation for one, goes from Rectangle straight to Freeform.

Polyline follows the same helper settings as Freeform, and with every helper off keeps its adjacency snaps and length rounding, which is its basic level. Paint has no helpers.

### Helpers

Each helper is a switch in Drawing Settings, on until the player turns it off, and turns on both its snapping and its drawing, in Freeform and Polyline.

| Helper | What it snaps to | What it draws |
|--------|------------------|---------------|
| Angle steps | A segment turns in 15 degree steps off the previous segment (for the first, off the edge it begins on, else off east), whenever no guide holds the cursor | A guide from the previous point along the step |
| Guides from the shape | Lines parallel and perpendicular to the shape's first edge through every placed point, and to its previous edge through the previous point; also squares a point that lands on an existing edge | Guides; a right-angle marker where a guide is square to an edge at its point |
| Align to existing buildings | The edge directions of nearby snap geometry, through the previous point and through its corners | Guides |
| Guides from north and south | North-south and east-west through every placed point, and through nearby corners when Align to existing buildings is on | Guides |
| Crossings | The point where two caught guides meet (needs at least one guide source on) | A dot on the crossing; both guides draw |
| Common lengths | A segment length equal to an existing edge, or to an earlier edge of the shape | `=` on the length label, a tick across the snapped end, equal-length ticks on the matching edges |
| Guide distances | Nothing; display only | Each guide's distance from its own point |
| Angle readout | Nothing; display only | An arc and the angle in degrees at a corner that is not square |

Length rounding is not a helper: it's basic behaviour, on by default, with its own switch (Round lengths).

### Modes per use

Each use opens in the mode the player last picked for it, kept between games in Drawing Settings; a new player starts each use in Rectangle, or the wall in Polyline, its only mode. The config strip's mode picker switches modes, and the [presets](#presets) set them.

Every mode pauses while the pointer is outside the game's window or the game is in the background: nothing follows the pointer and nothing reads refused, what is already placed stays, and the mode picks up from the pointer when it comes back.

## Modes

### Rectangle

1. Click one corner, then the opposite corner. Or press on one corner, drag, and release on the other: a release more than 4 screen pixels (logical pixels, before any HiDPI scaling) from the press finishes the rectangle, and a shorter one counts as a click, so the next click finishes it.
2. Each corner snaps, first that applies wins, with Freeform's adjacency catches:
   1. A corner of the snap geometry within the corner catch (16 px).
   2. An edge of the snap geometry within the edge catch (12 px), at the nearest point on the edge.
   3. Where the pointer is. For the second corner, with Round lengths on, the width and depth measured from the first corner each round to the zoom's step ([Length rounding](#length-rounding)); the first corner has nothing to measure from and is not rounded.
3. The rectangle spans the two corners, its edges running north-south and east-west. A foundation's side that lies along a neighbour turned a little from them (3 degrees at most) takes the neighbour's edge, so the two meet; its other corners stay where they were put. While the second corner is pending it previews as a faint fill and outline, and a label beside the pointer reads its size, `4 m x 3 m` (metres, to the millimetre, trailing zeros dropped).
4. A second corner level with the first in either axis (1 mm of width or depth or less) makes no rectangle: the click places nothing and the first corner waits.
5. The second corner commits.

Esc, Backspace, or right-click drops the first corner; Esc with nothing placed leaves the tool. Holding Alt places the raw pointer: no adjacency and no rounding. Rectangle has no guides, angle steps, or common lengths, and none of the helpers' drawings appear. It doesn't rotate; a rotated shape is Freeform work.

### Freeform

Polygon drawing as in design software:

1. The first click places the first point.
2. A line follows from the last point to the pointer, blueprint blue when the placement is valid and red when not, with a short reason beside the pointer and in the config strip.
3. Each click places a point.
4. From three points on, a faint fill previews the closed polygon, and a faint dotted ring the size of the close catch (20 px) circles the first point; inside it the pointer lands on the first point and a solid halo marks it.
5. Clicking the first point closes the shape and commits it. So does a point that lands on a foundation's edge again when the first point is on that foundation's edge: the stretch of edge between the two is the last side, as in [Modify](#modifying-a-shape), round a corner or on a courtyard's edge too, and the halo marks the first point there as well. A second point along the same edge encloses nothing and is an ordinary point. A shape the use refuses reads red there, and the click places nothing. Two foundations that touch count as one here once they have [become one](./building-construction.md#foundations-that-touch).

Backspace removes the last point. Esc or right-click drops the shape in progress; Esc with nothing placed leaves the tool. A label beside the segment being drawn shows its length to two decimals (`4.00 m`), and the config strip shows the use's running readouts (area, point count, cost).

### Polyline

A chain of segments that need not close. Walls are drawn with it.

1. Each click places a point, and the chain continues from it.
2. From three points on, the pointer lands on the chain's first point when it's within the close catch, and clicking it closes the loop and ends the chain. Holding Alt skips that snap, so a point near the start is an ordinary one.
3. Each segment is placed as it's drawn. A segment the use would refuse (it crosses ground the use can't stand on, or crosses or runs along something it may not) reads red with its reason, and the click places nothing. So ending the chain makes every segment the chain shows.
4. Esc, Enter, or a double-click ends the chain. A double-click's first click places the final point and the second places nothing. Esc with no chain in progress leaves the tool.
5. Right-click ends the chain and leaves the tool: every segment already placed commits, the segment following the pointer is dropped, and a chain with only its first point is dropped.

Backspace removes the last point. If something else commits across a placed segment before the chain ends, the end makes the rest and a toast says how many segments were not made and why. A change to the ground under the chain refuses all of it ("Can't build here").

### Paint

A brush swept over the ground. Paint suits areas that follow the land, like a field along a river bank that stops short of a stony patch.

- **Brush.** A circle or a square, picked in the config strip, the square's sides running north-south and east-west. Its size is its width (the circle's diameter, the square's side) in metres, from 1 m to 20 m, 4 m to start. The typed `[` and `]` characters (whatever keys make them on the player's keyboard) step it down and up by a tenth of its current size, rounded to 0.1 m, and the strip has a size readout with smaller and larger buttons. Shape and size are kept between games in Drawing Settings, with no control there of their own.
- **Cursor.** The brush is drawn at the pointer at its true size on the ground, an outline, so the player sees what a drag will cover at every zoom. Changing the size shows the previous outline briefly, fading.
- **One movement.** Painting is a single movement: press to start, drag, release to end. The ground the brush passes over fills as a preview while the button is held. A click without a drag paints one dab, the brush's own shape.
- **Commit on release.** Releasing the button commits what was painted. There is no accept step and nothing to build up before committing. What one movement paints is one new shape; painting over another area is refused, as any overlap is.
- **Cancel.** Esc or right-click while the button is held drops what this movement painted; with the button up, either leaves the tool. The window losing the focus while the button is held drops it too.
- **No snapping.** The brush follows the pointer. Snap geometry, guides, and rounding don't apply, and Alt changes nothing.
- **Clean outline.** What a movement paints becomes a polygon as the drag goes, not only at the release: the swept brush, simplified so no point sits closer to the line through its neighbours than 5 mm or 0.5% of the brush size, whichever is larger. A circle brush is a 32-sided polygon, which that tolerance keeps. The preview is that polygon, so the point count it holds is the one the release commits, and the shape after the commit is that polygon, never the dabs.
- **Following the path.** The pointer's path is followed to within one screen pixel's ground, no more than 5% of the brush's width and no less than half the outline tolerance above.
- **Misses are painted in.** Bare ground between two passes, up to a tenth of the brush's width across, is painted in, a hole no wider than that included, and round a bend a little wider: side by side passes make one area, with no slit between them. The preview shows it painted, and the release places what the preview shows. Where a slit widens, it's painted in as far as it is that narrow. A narrow way in to wider bare ground stays open, since shutting it would enclose a hole, unless it's narrower still: no more than 1% of the brush's width (at least 10 mm) is as good as shut.
- **Zooming.** The wheel, and Home, zoom while the button is held. The ground under the pointer stays under it, so the movement goes on from there and the zoom paints nothing by itself. A step that couldn't keep it there, beside a pole or past the closest or farthest zoom, does nothing. With the button up, a zoom is about the middle of the view.
- **Under the interface.** While the button is held the brush follows the pointer under the key guide, the strip, and the rest of the interface. A press on the interface starts nothing.
- **Point limit.** A field, zone, or path holds at most 1,000 points across its outline, in whatever mode it was drawn or modified; Paint is where it bites. Past it the shape is invalid, as any refused shape is: while the movement would take the shape past it, the preview reads red ("Too complex"); releasing places nothing, and a toast says why ("Shape too complex: 1,000 points at most"). Releasing over the interface or outside the window commits what the preview showed, as any release does.

The config strip shows the area painted so far (`Area 1,180 m²`), and the use's own readout under the brush (a field shows the ground's suitability there).

## Modifying a shape

Drawing makes new shapes. An existing shape is changed by selecting it and choosing **Modify** in its panel, which puts the drawing tool on that one shape: what the player draws then adds to it, and with Ctrl held cuts from it.

- **Starting.** Modify is in the panel of a field, a zone, a path, or a foundation, with exactly one of them selected. It opens the use's drawing tool in Freeform, the one mode Modify draws in, whatever the use's own mode, with the selected shape highlighted as the target and the config strip leading with it ("Modify Field 2", "Modify foundation (wood)"). Walls have no Modify; a wall segment is cancelled and drawn again.
- **Add.** An addition is a closed polygon outside the target, one side of which is the target's own outline: it attaches to the target at two points, and the stretch of outline between them closes it. It must not overlap the target or any other shape. It takes the target's settings: a foundation's material, a field's crop and schedule.
  - The first point lands on the target's outline (the first attach point); the points after it go outside; a point landing on the outline again is the second attach point, and that click closes the addition along the outline between the two and commits it. A first point off the outline reads red ("Start on Field 2's edge").
  - An addition that touches the target at a single point, meets its outline along more than one stretch, or wraps around it, reads red with its reason ("Must attach to Field 2 at two points") and places nothing. One drawn inside the target without Ctrl reads red with "Hold Ctrl to cut" and places nothing. The use's own refusals apply too (a foundation's are in [Building & Construction](./building-construction.md#editing-modify)). The strip shows the area the edit adds beside the target's total.
- **Subtract.** Holding **Ctrl** subtracts, and the config strip has an Add and Subtract toggle for a player who would rather click; Ctrl held subtracts whatever the toggle shows. A cut follows the addition's rule from the inside: it is a closed polygon inside the target, attached to the target's outline at two points, with the stretch of outline between them as one side, so it takes a notch from the edge and never makes a hole. The preview draws in the subtract colour.
  - The first point lands on the outline, the points after it go inside, and a point landing on the outline again closes the cut. The chain divides the target in two, and the smaller part is always the cut, so the result is predictable; the larger part can't be cut off in one go. On a foundation round a courtyard the parts are measured by their floor.
  - A cut wholly inside the target (a hole), one that meets the outline along more than one stretch, or one that would leave the target in two pieces reads red with its reason ("Would enclose a hole", "Would split Field 2") and places nothing. Ctrl's state at the commit, the click on the second attach point, is what counts. A subtract that misses the target reads red ("Nothing to remove") and places nothing.
- **A courtyard's edge** is an outline of its foundation like the outer one, and a chain starts and ends on the same one of them. An addition from it lies in the open ground, divides it, and fills the smaller part; a cut from it lies in the floor and enlarges the courtyard. A cut from the outer edge may take in a whole courtyard, or cross into it, which opens it to the outside; a point on the courtyard's edge is then one more point of the chain.
- **What a cut may leave** is one piece that still meets the use's shape rules; dividing a shape is the use's own action (a field's Split). A foundation's rules are in [Building & Construction](./building-construction.md#editing-modify): Modify grows and shrinks a blueprint and a built foundation, and a cut demolishes the walls over the removed part and uninstalls what stood on it. A cut on a built foundation is a pending removal the player can select and cancel until its floor is being taken up; cancelling withdraws the walls it ordered down that nobody has started on.
- **Each commit is one change.** The tool stays in Modify on the same target after each commit, so a player can add and cut several times. Esc or right-click drops what's in progress, and with nothing in progress leaves Modify, back to the selected shape.
- **Checks.** The edited shape must still meet the use's shape rules, the point limit included; an edit that would break one reads red with its reason and places nothing.
- **Snapping.** As in ordinary drawing, the target's own corners and edges included, a courtyard's too.
- **Alt.** Ctrl and Alt held together make AltGr on many keyboards, so the tools never read them as a pair: a subtract snaps as an add does.

## Snapping

Every catch is a distance on the screen, in window pixels, the same at every zoom and every Interface size: 16 px for a corner, 12 px for an edge, a guide, or a common length, 20 px for the close, 40 px for a crossing. At 40 px per metre they're 0.4 m for a corner, 0.3 m for an edge, a guide, or a common length, 0.5 m for the close, and 1 m for a crossing. At far zoom a catch is many metres: at 2 px per metre the 12 px common-length catch is 6 m. Everything else here measured in metres (a guide's range, a length) is a world distance.

Pure freeform drawing makes accidental 87 degree corners and 4.97 m sides that read as mistakes. The basic tools avoid them by construction (Rectangle's square corners, length rounding); the helpers are the precise version, and Alt escapes each of them.

### Priority order

Freeform, first that applies wins (the helper a step needs is in brackets):

1. The close onto the first point (three or more points placed, pointer within the close catch).
2. A corner of the snap geometry (within 16 px).
3. An edge of the snap geometry (within 12 px). Where a caught guide of the shape crosses that edge within 12 px of the pointer, the point lands on the crossing [Guides from the shape].
4. Guides, ranked as below. A guide result within the close catch of the first point closes there, as step 1 [Guides from the shape, Align to existing buildings, or Guides from north and south; a crossing also needs Crossings].
5. The angle step off the previous segment [Angle steps].
6. The raw pointer.

Then the length step, wherever the point can still slide along its direction (a single guide at step 4, step 5, or step 6): the segment's length snaps to a common length within its catch [Common lengths], or else rounds to the zoom's step [Round lengths]. Steps 1 to 3 and a crossing fix the point, so its length is whatever it comes out.

Polyline takes the same order, with the use's extra snaps interleaved among the adjacency steps in the use's own order (the wall tool takes a wall's endpoint before a foundation corner, and a point along a wall before a foundation edge); the wall tool's full order is in [Building & Construction](./building-construction.md#drawing-walls). Rectangle takes steps 2, 3, and 6 with rounding, as above. Paint takes none.

An existing corner beating a guide is intended: landing on it is adjacency. Landing on an edge is adjacency too, and taking the shape's guide where it crosses the edge keeps the corner square; without it, a corner drawn 0.2 m short of a neighbour's edge along its perpendicular would slide to the foot on the edge and come out at 91.69 degrees.

### Angle steps

Segments turn in 15 degree steps (so 90, 45, and 30 degrees are all reachable) off the previous segment; the first turns off the existing edge it begins on, or off east where it begins on none. The step has no catch: when it's on and no guide caught the pointer, it holds the direction and keeps the pointer's distance from the previous point, which the length step then rounds.

### Guides

A guide is a thin line through a point along a direction, and every direction comes with its perpendicular, so a guide means "parallel to" or "perpendicular to" something. The guides are exactly these, each from its helper, in priority order:

1. **The shape being drawn** (Guides from the shape). Its first edge's direction through every point placed so far (a long wall chain through its first point and its latest points, up to the shape's point limit). When the previous edge runs at another angle (more than 1 degree off, quarter turns equivalent), also the previous edge's direction through the previous point.
2. **Nearby shapes** (Align to existing buildings). The edge directions of the snap geometry nearest the pointer (within 8 m, at most 4 distinct directions; edges within 1 degree of an axis are left to the north and south guides). Each runs through the previous point, so the new segment can run parallel or perpendicular to that shape, and through the corners of every shape in range with an edge in that direction (within 1 degree, quarter turns equivalent), so a new corner can line up with any of their faces, even when two shapes share an angle and only one supplied it. Corners count only within 8 m of the pointer, the 16 nearest.
3. **North and south** (Guides from north and south). North-south and east-west, through every point placed so far and, with Align to existing buildings on, through those 16 nearest corners. Where an edge at the corner leans a little from the axis, as a building begun far off does near a pole, the guide runs along that edge instead.

A guide in line with, parallel to, or square to an existing edge runs along that edge's own direction, exactly, whichever building the drawing began at. A placed point that is on an edge, or in line with one, takes that edge's direction in place of an axis within 1 degree of it; on an edge it does so with Align to existing buildings off too, near the building or far from it. One point never has two guides within 1 degree of each other: the edge's own is the one kept. Edges that part by no more than the rounding of their ends (2 mm over their length) count as one direction.

When the pointer comes within 12 px of a guide it locks on and the guide draws. Guides of the shape through the previous point or the first point also catch by angle: seen from that point, a pointer within half an angle step (7.5 degrees) of the guide, on either side of the point, locks on at any distance. So a right-angle turn is as easy to hit 10 m out as next to the corner, and so is the closing corner of a rectangle.

**Crossings.** With Crossings on, when the pointer is on two guides that cross at 15 degrees or more, it snaps to the crossing and a dot marks it. This squares the last corner of a rectangle: the guide through the previous point parallel to the first edge crosses the guide through the first point perpendicular to it exactly at the fourth corner. A crossing more than 40 px from the pointer is ignored. So is a crossing on a corner both guides were drawn through (placed or existing), so a corner never pulls the pointer back onto itself. A crossing of guides drawn through different corners can land on a third corner: the last corner of a rectangle may fall on a neighbour's corner and still snaps there.

**Priority among guides.** Source first: the shape beats a nearby shape, which beats north and south, however close the lower-ranked guide is. Then a crossing beats a single guide, a guide through one of the shape's own points beats one through an existing corner, and the closest wins. Two near-parallel guides (within 1 degree) closer together at the pointer than the guide catch (12 px) count as one, the higher-ranked. So an incidental line-up with north and south never pulls a rotated shape off its own perpendicular.

**Squaring on existing edges.** With Guides from the shape on, a point that lands on an existing edge (step 3) moves along the edge to where a caught guide of the shape crosses it at 15 degrees or more, when that crossing is within the edge catch (12 px) of the pointer; the nearest such crossing wins, and the guide draws with its marker. Case: the shape at 30 degrees, an edge along y = 6, and the pointer 0.2 m short of it on the perpendicular from the second point: the point lands on (3.464, 6.000), square, rather than the foot at (3.580, 6.000), which would leave a 91.69 degree corner. A shape of one point begun on an existing edge has the guide square to that edge here, so a wall drawn straight across a room ends square to the wall it began on.

**Landing on the first point.** With three or more points placed, a guide result (a single guide's point or a crossing) within the close catch of the first point lands on the first point and closes, so the closing guide of a rectangle closes the shape even when the pointer is just outside the catch.

### Common lengths

With Common lengths on, a segment's length snaps to a length the player has already used. The case is a row of shacks: after the first, its two side lengths become lengths the next ones catch.

- *Sources.* The shape's own earlier edges, and every edge of each shape of the snap geometry (blueprints included) that has any edge within 30 m of the pointer. A use may read its snap geometry's lengths its own way (the wall tool reads a foundation's edges at their inset lengths). Edges under 0.5 m don't count.
- *Grouping.* Lengths within 5 cm of each other are one length, the length of the highest-priority edge among them (the shape's own edges first, then the most recently placed shape, then the nearest), so 4.03 m joins 4.00 m and the length is 4.00 m. A length within 5 cm of two groups joins the one formed first.
- *Ranking.* Lengths from the shape being drawn rank first, then those of the most recently placed shape, then the length more edges share, then the nearer shape's, then the shorter. The first 6 are kept.
- *Catch.* The point slides along its locked direction (the guide, the angle step, or the raw direction) to where the segment has a kept length. A length catches when that slide is 12 px or less on screen, and of those the shortest slide wins. On a guide through the previous point the slide is the length difference; on a guide through another point it's measured along that guide.
- *Where it applies.* Only where the point can still slide: a single guide, the angle step, or the raw pointer, and only once a point is placed. Never on the close, an existing corner or edge, one of the use's extra snaps, or a crossing, and never in Rectangle or Paint. A crossing keeps its point even when a common length would catch along one of its guides; a config switch lets the length win (the crossing then gives way to that guide alone), off by default.
- *Look.* The segment's length label reads `4.00 m =`, bold in the accent colour. A short tick crosses the segment at the snapped end, and every edge that shares the length gets a faint highlight and the drafting double tick at its middle. A label also reads `=` when another rule (a crossing, say) happens to land on a kept length.

### Length rounding

With Round lengths on (the default), a segment's length rounds to the nearest step wherever the length step applies, unless a common length caught. The step comes from the zoom in discrete bands, never in between: 0.1 m from 48 px per metre on screen (the closest zooms, and the finest the game rounds to), 0.5 m from 16, 1 m from 6, and 5 m below 6. A band changes only as the zoom crosses its start; points already placed stay, and only the next point rounds to the new step.

On a single guide through a point other than the previous one (an existing corner, an inset corner, the first point), the guide's own distance and the segment's length can't both be round, so the distance along the guide from its own point rounds instead, the number its label shows; before any point is placed that's the only one there is. The config can switch this to rounding the segment's length. Rounding never moves a fixed point and never applies under Alt. In Rectangle it rounds the second corner's width and depth from the first corner.

### Alt

Holding Alt is true freeform: no angle steps, no guides, no squaring, no common lengths, no rounding. The adjacency snaps (existing corners, edges, and the use's extra snaps) stay on, and so does Freeform's close onto the first point; Polyline's close is skipped, so a point can be placed near the chain's start. The use's refusals still apply. Rectangle under Alt takes the raw pointer, with no adjacency.

### Worked example: a rectangle at 30 degrees

Needs Angle steps, Guides from the shape, Guides from north and south, and Crossings on (Round lengths is on by default). A 6 m by 4 m rectangle whose long side runs at 30 degrees from east, starting at the origin, with nothing nearby. Corners land at (0, 0), (5.196, 3.000), (3.196, 6.464), and (-2.000, 3.464).

1. **Point 1.** Click anywhere.
2. **Point 2.** Move toward 30 degrees. The angle step catches the direction (30 degrees is a 15 degree step from east) and the guide draws from point 1. Click near 6 m; the length rounds to 6.0 m: (5.196, 3.000).
3. **Point 3.** The shape's direction is now 30 degrees, with its perpendicular at 120 degrees. Move the pointer up and left of point 2. Within 7.5 degrees of 120 degrees as seen from point 2, the pointer locks onto the guide through point 2 perpendicular to the first edge; it draws with a right-angle marker at point 2. A pointer half a metre off the corner in any direction still lands on the guide, and the length rounds along it. Click near 4 m: (3.196, 6.464).
4. **Point 4.** The guide through point 3 parallel to the first edge and the guide through point 1 perpendicular to it both catch by angle, so from above the corner and to its right, at (-1.6, 3.8) say, the pointer snaps to their crossing at (-2.000, 3.464). Both guides draw, with right-angle markers at point 3 and point 1, and a dot sits on the crossing. Click.
5. **Close.** Move to point 1; the halo lights and the pointer lands on it. Click to close. The corners are square to within a few hundredths of a degree (committed points are rounded to the millimetre); with the corners exactly as listed they read 90.00.

A Polyline squares a rotated chain the same way, and a closed loop is one chain: points 1 to 4, then point 1 again. With three or more points placed the pointer lands on the first point and the click closes the chain and ends it. Point 4 lands on the crossing of the two guides, as for the polygon.

### Worked example: four shacks

Four small shacks, each the size of the first.

*In Rectangle* (basic). The first shack is built from (0, 0) to (4, 3). A click at (6.3, 0.8) puts a corner there, where the pointer is; a click near (10.27, 3.84) puts the opposite corner at (10.3, 3.8), its width and depth rounded from 3.97 m and 3.04 m to 4.0 m and 3.0 m, and the label reads `4 m x 3 m`. Rounding makes the next shack the same size whenever the pointer comes within half the zoom's step of it. A shack meant to sit against the first starts on its corner: a click near (4.2, 0.25) lands on (4, 0), the existing corner, and a click near (8.04, 2.97) puts the opposite corner at (8, 3).

*In Freeform with helpers.* The first shack is 4 m by 3 m turned 20 degrees, corners at (0, 0), (3.759, 1.368), (2.733, 4.187), and (-1.026, 2.819). It offers exactly two common lengths, 4.00 m and 3.00 m, two edges each.

1. Click the second shack's first corner at (7.177, -2.177).
2. Move out along 20 degrees; the first shack's direction holds the pointer as a guide through point 1. At 3.85 m or 4.2 m out, at 40 px per metre, the length catches 4.00 m (a slide within the 12 px catch) and the label reads `4.00 m =`, with double ticks on the first shack's two 4 m edges. At 4.5 m it doesn't catch and the length rounds to 4.5 m. Click at 4.00 m.
3. Move up the shape's perpendicular (110 degrees); at 2.85 m it catches 3.00 m. Click.
4. Move back along 200 degrees; near the fourth corner the shape's two guides cross and the crossing fixes the point, 4.00 m from point 3. Click.
5. Close on point 1. The edges are 4.000, 3.000, 4.000, and 3.000 m and the corners 90.00 degrees.

A third shack turned to some other angle takes its directions from the angle step, and its lengths still catch 4.00 m and 3.00 m.

### Not in this design

- Guides from arcs or curves, tangent guides, midpoint guides, and equal-spacing guides.
- Locking a guide with a key (SketchUp's Shift lock).
- Guides from shape edges other than the first and the previous.

## Look

One rule: solid means geometry, dotted and part transparent means alignment, small solid markers state a fact.

- **Geometry, solid.** Placed edges, the segment being drawn, and existing shapes.
- **Alignment, dotted and part transparent.** Every guide, drawn from its point to the snapped pointer, over the segment being drawn where it runs along it; the pull line from the pointer to the snapped point; the close ring, which gives way to the halo once the click will close.
- **Facts, small and solid.** The right-angle marker (where a guide is perpendicular to an edge at its point, the shape's edge or that of the existing shape the corner belongs to), the crossing dot, the common-length ticks, and the close halo (a ring round the first point whose radius on screen is half the close catch, never so small that it falls inside the snapped-point marker's ticks, drawn when a click would close and commit; a close the click would refuse draws none, and the shape reads red).
- **The pointer.** Where the point will go, the snapped-point marker: a white dot with a dark outline and four short ticks. Where the pointer is, a hollow orange ring, and while a snap moves the point off the pointer, a dotted pull line from the ring to the marker. A ring round the marker states what the point landed on, in every mode that snaps: amber on an existing corner or a wall's end, cyan on an existing edge or along a wall. An edge hit a guide squared also rings, faintly, the spot on the edge it moved from. A use may draw its own marks here (the wall tool's short dash from a foundation corner to the inset point).
- **Guides** are one muted teal; colour by source (shape, nearby shape, world, common length) is the config alternative. Colours are written with an alpha of FF, and their opacity comes from the guide and marker opacity keys. Sizes are screen pixels and never scale with zoom; label text follows the Interface size.
- **Guide distances** (helper). Each guide drawn carries its distance from its own point to the snapped pointer, to two decimals, beside the guide's middle on the side away from the segment, nudged along so labels don't overlap. A guide from the previous point is not labelled, since that distance is the segment's own length and its label says it; at a crossing both guides are labelled (unless one runs from the previous point). A label reads `=` when the distance matches a kept common length. A guide under 40 px on screen goes without.
- **Angle readout** (helper). The corner at the previous point (and, from three points on with the pointer within twice the close catch of the first point, the closing corner there) shows its angle: a polygon reads its interior angle so far, an open chain the angle between its two segments. A corner within 0.05 degrees of square gets the right-angle marker; any other gets an arc and its angle to one decimal (`75.0` and a degree sign). Nothing shows on the first segment, or under Alt.
- **Modify.** The target draws highlighted, an addition previews in blueprint blue, and a cut in the subtract colour.

### Feedback while drawing

- Validity colours the shape in progress: blueprint blue when valid, red when the commit would refuse it, with the reason beside the pointer and in the config strip. A refused click also toasts the reason ("Invalid point: corner too tight"). A door or window with no wall in reach, and a wall not yet begun with the pointer on open ground off every foundation, say so only in the strip.
- A pointer that hasn't visibly moved since a click proposes nothing about what that click placed: no "points too close", nothing red, and the strip shows the mode's hint. A click there places nothing and says nothing. The first visible move, of the mouse or of the camera under it, brings back every refusal that applies.
- Freeform's faint fill from the third point, Rectangle's fill and outline while its second corner is pending, and Paint's fill under the brush's path.
- Freeform's close halo when the shape can close.
- The length label beside the segment being drawn (`4.00 m`, `=` on a common length), Rectangle's size label at the pointer (`4 m x 3 m`), and Paint's brush outline.
- The use's running readouts in the config strip.

## Config strip

A horizontal strip docked above the gameplay bar while a drawing tool is active. The shared parts, in order:

- **Mode picker**, for a use with more than one mode: Rectangle ("Two corners"), Paint ("Brush"), Freeform ("Point by point"), in that order. The pick is the use's mode in Drawing Settings, so the use opens in it next time, in this game and the next.
- **Add and Subtract toggle**, in Modify.
- **Brush**, in Paint: the shape (circle or square) and the size readout with smaller and larger buttons.
- **The use's own controls and readouts**: material and cost for a foundation, thickness for a wall, crop and predicted harvest for a field. Freeform adds the point count, which Rectangle and Paint leave out.
- **Message area**: a hint for the next step ("Click or drag from a corner", "Click origin to close", "Right-click / Enter to finish", "Drag to paint", "Ctrl to subtract" in Modify), or the reason the pointer's position is refused, which also shows beside the pointer.

## Drawing Settings

A Drawing Settings pane in the game's Settings holds the player's choices about drawing. Everything else (every catch, range, tolerance, count, the priority rule, the rounding bands, the brush's size range, and the look) is tuning, not a player setting. The defaults are what a new player meets: Rectangle for each use that offers it, and every helper on for Freeform and Polyline.

### Presets

Three preset buttons lead the pane, under its heading and above the first switch. They are not the three levels of drawing: each picks Rectangle or Freeform and sets Freeform's helpers in one press.

- **Basic**: Rectangle, every helper off.
- **Freeform**: Freeform, every helper off.
- **Freeform with helpers**: Freeform, every helper on.

Each sets the eight helpers, turns Round lengths on, and makes its mode the one every polygon use opens in, a use left in Paint included. It leaves Show key guide as it is. They are one-shot: no preset is stored, none stays highlighted, and changing a switch afterwards is ordinary. A line under them says what each does. A tool left on in the paused game with nothing placed takes the preset's mode on returning to it; one with a point, a corner, or a chain placed keeps its shape and its mode until that shape is placed or dropped, then takes the preset's mode.

### Settings

| Setting | Default | What the player reads |
|---------|---------|-----------------------|
| Angle steps | on | Turn segments in 15 degree steps. |
| Guides from the shape | on | Line up with the shape's own edges, parallel or square. |
| Align to existing buildings | on | Line up with nearby buildings' edges and corners. |
| Guides from north and south | on | Line up north-south and east-west with points and corners. |
| Crossings | on | Snap to where two guides meet. |
| Common lengths | on | Match the lengths of edges already built. |
| Guide distances | on | Show how far the cursor is along each guide. |
| Angle readout | on | Show the angle of a corner that is not square. |
| Round lengths | on | Segment lengths come out round: to 0.1 m up close, in coarser steps as the view zooms out. |
| Show key guide while drawing | on | A small panel with the keys and what the lines mean. |
| Each polygon use's mode | Rectangle | No control of its own: the presets and the strip's mode picker set it. |
| Brush shape and size | Circle, 4 m | No control of its own: the strip sets them. |

The first eight are the helpers; each turns on its snapping and its drawing together, in Freeform and Polyline. "Align to existing buildings" gates everything that comes from existing snap geometry: its directions, the guides through its corners, and the north and south guides through those corners. With it off, the shape's own guides and the north and south guides through the shape's own points remain. The "15 degree" and "0.1 m" in the lines come from the config.

## Key guide

While a drawing tool is active, a compact panel directly above the config strip, centred like it and stacked with it so the two never overlap, lists in a player's words the keys for that mode and use, then one legend line for each helper that is on. It's for new players: "Show key guide while drawing" turns it off. **?** or **H** collapses it to a small "Keys ?" chip and reopens it, and clicking the chip reopens it too; a foot line says so ("? or H hides this"). `?` is the typed `?` character, whatever keys make it on the player's keyboard. It starts open each time a game starts; collapsing it holds for the rest of that game, across tools, and is not saved. It takes clicks only inside its own box, never keyboard focus. Other tools that aren't drawing, the placement tool for instance, use the same panel with rows of their own.

Keys per mode:

| Mode | Keys |
|------|------|
| Rectangle | Click: place two opposite corners (or drag). Backspace / Esc / Right-click: drop the first corner. Esc again: leave the tool. Alt: hold to place the raw cursor (no snapping). |
| Freeform | Click: place a point. Click point 1: close the shape. Backspace: undo a point. Esc / Right-click: cancel the shape. Esc again: leave the tool. Alt: hold to turn snapping off. |
| Polyline | Click: place a point. Click point 1: close the loop. Double-click / Enter: end the chain. Right-click: end the chain and leave the tool. Backspace: undo a point. Esc: end the chain. Esc again: leave the tool. Alt: hold to turn snapping off. |
| Modify | Click the shape's edge, place points outside, click its edge again: add. Ctrl: hold to subtract (points inside). Backspace: undo a point. Esc / Right-click: cancel the edit. Alt: hold to turn snapping off. Esc with nothing in progress: stop modifying. |
| Paint | Drag: paint. Click: paint one dab. [ / ]: smaller or larger brush. Esc / Right-click: drop what is being painted. Esc again: leave the tool. |

In Modify the Modify row replaces the Freeform row, and keeps its Backspace, Esc, and Alt keys; Modify has no "Click point 1" close, since the second attach point commits. A use adds its own rows (the wall tool's Ctrl+click edge fill, the field tool's Q / E to turn rows).

The close is taught by the "Click point 1" row, and in Freeform outside Modify by the strip's "Click origin to close" once three points are placed and the shape is valid, or "Click the edge to finish" where a click on the first point's foundation would finish it (in Modify the strip reads "Click the edge to finish" once a point is outside); on the ground the close ring and halo are all that mark it.

Legend lines, in Freeform and Polyline only (Rectangle, Paint, and the opening tool draw no helpers), each with a small glyph painted the way the ground paints it, so it follows the look config:

| Shown when | Glyph | Line |
|------------|-------|------|
| Any of Angle steps, Guides from the shape, Align to existing buildings, Guides from north and south is on | A dotted guide | Lined up with something |
| Any of those, or Angle readout, is on | A right-angle marker | A square corner |
| A guide helper and Crossings are on | Two dotted guides and the crossing dot | Two guides cross |
| Common lengths is on | An edge with the double tick | = and ticks: same length as an edge already built |
| Angle readout is on | An arc between two edges | Arc and degrees: the corner's angle |

## Keyboard and mouse reference

| Input | Effect |
|-------|--------|
| Click | Place a point; in Rectangle, a corner; in Paint, one dab. With no tool active, select |
| Press, drag, release | Rectangle: the rectangle from the press to the release. Paint: one painted area, committed on release |
| Click the first point | Close a Freeform shape; close a Polyline loop |
| Click the edge the first point is on, again | Close a Freeform shape along that edge |
| Double-click, Enter | End a Polyline chain (a double-click's first click places the final point) |
| Esc | Drop what's in progress (a Freeform shape, Rectangle's first corner, what is being painted) or end a Polyline chain; again, with nothing in progress, leave the tool |
| Right-click | As Esc, except Polyline, where it ends the chain and leaves the tool |
| Backspace | Undo the last point; drop Rectangle's first corner |
| Ctrl (hold) | In Modify: subtract from the selected shape |
| Alt (hold) | No angle steps, guides, common lengths, or rounding; adjacency stays, except in Rectangle, which takes the raw pointer |
| [ / ] | Paint: smaller or larger brush |
| ? or H | Collapse or reopen the key guide |

## Config

The catches, ranges, tolerances, counts, priority rule, angle step, common-length rules, rounding bands, brush sizes, outline tolerance, and the look's colours and opacities are in the drawing config, which also supplies the Drawing Settings defaults. Each use's own constraints are in its own config. Every key, its default, and its meaning: [architecture D12 config](../../../technical/building-construction-architecture.md#config) and [D16](../../../technical/building-construction-architecture.md#d16-guide-rendering-look).


## Related documents

- [Building & Construction](./building-construction.md): foundations and walls, their constraints, the wall's snap order, edge fill.
- [Farming](./farming.md): fields, row direction, the suitability overlay.
- [Area clearing](./area-clearing.md): what a committed area clears.
- [Building construction architecture](../../../technical/building-construction-architecture.md): DrawingSystem, the snap engine, the config.

---

## Addendum: drawing system decisions

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. Earlier decisions about the drawing tools, made while they were foundations' and walls' alone, are in [Building & Construction's addenda](./building-construction.md#addendum-drawing-tool-decisions).

- **One drawing system for every use**, from the owner, 2026-11-30: "its not just area drawing. walls are drawing and they're single line segements. I want a generic spec on how the drawing system works." Walls are a use with the Polyline mode.
- **Paint for fields, dumping zones, and paths; Rectangle and Freeform only for foundations**, from the owner, 2026-11-30: "Foundation should not have 'paint' as a drawing mode. Rectangle and Polygon only." Polygon there is Freeform.
- **A painted area commits on release, with no accept step**, 2026-11-30, picked by the owner from the options offered ("Release commits, like foundations"), after asking of the accept step "how does it work for foundations?"
- **One add and subtract model, Ctrl held to subtract**, 2026-11-30, picked by the owner from the options offered ("Yes, one model" and "Ctrl held"), over the foundation's separate Add and Subtract tools. The wall tool's Ctrl+click edge fill is separate, and walls have no subtract.
- **No reshaping handles after placement in this spec**, from the owner, 2026-11-30, removing them from the mock: they "imply that the shape can be changed after painting, which we're not addressing." Point editing for areas and buildings is its own work.
- **No grid; helpers on by default; catches fixed on screen; rounding in zoom bands no finer than 0.1 m; the prototype is the reference, not redesigned; no settings migration**, all from the owner's playtest of 2026-11-30, recorded in [Building & Construction](./building-construction.md#addendum-playtest-decisions-2026-11-30).
- **Everything about Paint beyond its scope and its commit, and everything about the dumping zone and path uses**, 2026-11-30, chosen in this spec, not by the owner; built for fields, and not for the zone and path uses: the brush's sizes (1 m to 20 m, 4 m to start, steps of a tenth of the size), its square kept to north, the `[` and `]` keys (Shift and the wheel zoom the camera), the strip's brush controls and area readout, the true-size brush outline and its fade, the stroke preview, the one-dab click, Esc and right-click in Paint, no snapping and Alt inert in Paint, the outline tolerance, how closely the path is followed, the Brush label and hint, the Paint key guide row, and the zone and path rows of the uses table (their snap geometry, Modify, and paths drawn as areas with no Polyline or width).
- **A preset sets the mode of every polygon use, Paint included**, 2026-11-30, chosen in this spec, not by the owner; each use's mode and the brush are saved settings.
- **Snap geometry for fields, zones, and paths includes foundations, stockpiles, and each other**, 2026-11-30, chosen in this spec, not by the owner, so a field drawn in Rectangle or Freeform can be drawn flush against a building or a path.
- **Fields, zones, and paths align and snap to buildings in Rectangle and Freeform, not in Paint**, from the owner, 2026-11-30: "alignment guides and snap should account for buildings on rect and poly mode, not paint."
- **A painted area holds at most 1,000 points; a movement past it is dropped with a toast**, from the owner, 2026-11-30: "there should be a limit, but it should be high. if hit the shape should cancel and a toast about it being too complex. as painting happens the algo should be careful about how many geometry points its actually leaving. maybe 1000? pick a number." The number 1,000, the limit as a field, zone, and path shape rule in any mode, the red preview before the release, the 32-sided circle, and the simplification tolerance growing with the brush were chosen in this spec.
- **No shape on top of another use's shape; a foundation over one of another material is invalid; too many points is an invalid shape**, from the owner, 2026-11-30, asked whether a foundation drawn over another material's foundation adds in that material: "you cannot draw any areas/zones on top of other areas/zones for now. farmland cannot overlap a foundation. same behavior for too many points. invalid shape." This replaces the left-out conflict rule for fields, zones, and paths, a field cutting a foundation out, and a foundation add taking the overlapped foundation's material. Applying it to a foundation drawn over a field, and keeping an add over a shape of the same use, were read in this spec.
- **Drawing makes new shapes only; no area over any other area, of any kind; an existing shape changes through select, then Modify**, from the owner, 2026-11-30, correcting the reading above that drawing over a shape of the same use adds to it: "nope. it does not. can't draw a zone over a zone. period.", "there will be different mechanics for modifing an existing shape/zone", "it will probally be 'select it, then click modify' which will include add/subtract. think through that", and "this will apply to foundations as well, in blueprint and built." Walls are not areas and keep standing on their foundation, read in this spec from the owner's words in the construction session. This keeps the one add and subtract model and Ctrl held to subtract, above, inside Modify.
- **How Modify works**, 2026-11-30, chosen in this spec, not by the owner, and not built: Modify on one selected field, zone, path, or foundation and none for walls; the tool opening in the use's mode on the target; the per-mode reading of two attach points (Freeform committing on the second attach point, a Rectangle side along the outline, Paint along one stretch) and an addition overlapping nothing, the target included; it takes the target's settings (a foundation add the foundation's material); a cut ignores everything but the target; Ctrl's state at the commit decides; the strip's toggle as a click-only alternative to Ctrl; staying in Modify after each commit; a Freeform cut taking the smaller of the two parts; "Start on Field 2's edge", "Must attach to Field 2 at two points", "Would enclose a hole", "Would split Field 2", and "Nothing to remove"; Ctrl and Alt never read together (AltGr); the subtract colour, which has no config key yet.
- **An addition attaches to the shape at two points, a closed polygon one of whose sides is the existing shape**, from the owner, 2026-11-30: "note that adding must attach in two points to the current shape, must be a closed polygon where one segment is the existing shape." This replaces an addition that overlaps the target.
- **No holes; a cut attaches at two points too**, from the owner, 2026-11-30: "and since we don't allow holes, I guess that logic applies to remove/cut as well." This removes holes from fields and from every other use, and a cut that would split a shape.
- **Modify shrinks foundations too, blueprint and built, taking the walls and objects on the removed part with it**, from the owner, 2026-11-30: "modify should be able to shrink foundations (and blueprint foundations) and should demolish the walls that overlap the removed part and uninstall any objects that were installed in that part." This replaces "Built foundations never shrink" and a blueprint cut refused once materials are delivered or under a hosted wall. Chosen in this spec, not by the owner: whole wall segments go when their footprint overlaps the removed part, with their openings; the order objects, openings, walls, floor; the refund and the dropped materials as for demolition and cancellation; one pending change at a time; the strip's list of what a cut takes.
- **Paint is the second level of drawing and Freeform the third**, from the owner, 2026-11-30: "arguably paint is level 2 of complecity and poly is level 3". The mode picker lists Rectangle, Paint, Freeform in that order, chosen in this spec; the presets keep setting Rectangle or Freeform and the helpers.
- **The uses are examples**, from the owner, 2026-11-30: "and more, these are just examples for now don't imply this is the whole list".
- **Paint is one movement**, from the owner, 2026-11-30: "paint is a single movement, hold to start release to end. there are no "strokes" ...". The outline is simplified as the drag goes, read from his earlier "as painting happens the algo should be careful about how many geometry points its actually leaving."
- **Squaring on an edge and merging near guides use the 12 px catches**, 2026-11-30, chosen in this spec to match the code, over the 0.3 m the first draft carried over from the 40 px per metre tuning.
- **Every area use snaps to every other area use; corner-only touches by use; no shape encloses ground it doesn't cover; "Overlaps Field 2"; a smaller-part Freeform cut**, 2026-11-30, chosen in this spec, not by the owner.
- **A shape is valid or refused, never trimmed; a field takes a foundation's placement rules**, from the owner, 2026-11-30, asked whether deep water inside a field's outline should be refused or kept as unworkable ground: "A pond cannot be in a farm. A shape must be valid. Same placement rules as a foundation." This removes the left-out conflict rule and its hatched fill.
- **What a built-foundation cut does around the removed part**, 2026-11-30, chosen in this spec, not by the owner: wall and opening blueprints and walls still being built are cancelled rather than demolished; loose items are hauled off; a station mid-craft has its craft interrupted and a container's contents go to storage before it is packed; the floor's demolition waits on a colonist the player controls and steps other movers off; and the removed part refuses anything new until its floor is gone ("Being removed"). A field may touch a foundation at a corner.
- **No vertex dragging; a foundation blueprint's Edit shape goes**, from the owner, 2026-11-30, asked whether to drop it or keep it with a check that no wall is left off its foundation: "Drop vertex dragging".
- **Modify draws in Freeform only**, from the owner, 2026-11-30: "Modify is just polygon, not paint or rect". This replaces the Rectangle and Paint readings of an addition and a cut in Modify, and with them the question whether those should ignore the part drawn over the target.
- **A cancelled removal leaves the unstarted walls up**, from the owner, 2026-12-11, asked "when you cancel a floor removal after its walls have started coming down, do unstarted walls stay up, or do all ordered walls still come down?": "the unstarted walls still stay up". The rest of the removal's panel and its cancel is in [Building & Construction's addendum of that date](./building-construction.md#addendum-modify-cancelling-a-removal-2026-12-11).
- **A painted area can't be drawn flush against a neighbour**, 2026-11-30, read in this spec from the owner's "A shape must be valid": Paint doesn't snap, so a painted area that touches a neighbour overlaps it and is refused; flush edges are drawn in Rectangle or Freeform.
- **A Freeform shape that starts on a foundation's edge finishes on the click that lands on that edge again**, from the owner, 2026-12-26, of the click that put a shape's last corner back on the edge of the house it was drawn beside: it "should have finished the shape (not requiring clicking the 4th point)". Read in this spec from Modify: which way round the outline the last side goes, and that a refused finish places nothing.
