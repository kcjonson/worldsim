# Wall look

**Related:** [Building & Construction](./building-construction.md) (walls, their materials, thicknesses, and openings), [Rotatable placed items](./rotatable-placed-items.md) and its [technical design](../../../technical/rendering/rotatable-placed-items.md) (the projection, the light, outlines, and depth strips walls share), [Roofs](./roofs.md), [Walls with height](../../../technical/rendering/walls-with-height.md) (the technical design), [Sight softening](../../../technical/sight-softening.md) (vector feathers)

A built wall shows its height. It is drawn in the planometric oblique view placed items use: the plan stays undistorted, and a point at height `z` draws `z * wallLift` up the screen. The wall's faces slope from a base at the wall's full width up to a narrower cap, the light comes from the upper left, and the wall sorts back to front with colonists, items, and trees by where it stands on the ground. Walls are freeform polygons at any angle, and every rule here holds at every angle. Every number in this document is a config value and the figures given are its defaults; the [technical design](../../../technical/rendering/walls-with-height.md#35-tunables) lists them.

Screen directions below are the plan's: x right, y down the screen, so south is down the screen. `toLight` is the plan vector toward the one light, `(sin a, -cos a)` for the light's azimuth `a`; at 315 degrees it is `(-0.7071, -0.7071)`, the upper left.

## The look

The three views of one building, in the order the Views section gives them. The figures show the look these rules produce; where a figure and a rule differ, the rule is right. The trees, placed items, and colonists in them are stand-ins for the game's own art.

![Short walls: a house with a door and a window and an angled yard wall, drawn with short walls: caps with a sliver of south face and a thin strip on each side of walls running north to south](./mocks/wall-look-short-walls.png)

*Short walls.*

![Full-height walls: the same house and yard wall with walls at the placed items' height scale: tall south faces with the door and window set back in them](./mocks/wall-look-full-height.png)

*Full-height walls.*

![Full-height walls with roofs: the same house and angled yard wall at full height, with a thatched gable roof over the house, west slope lit and east slope shaded](./mocks/wall-look-roofs.png)

*Full-height walls with roofs.*

## Wall height

One height constant in config, `wallHeight`, is 2.5 m. It is the height of every wall and the most anything placed indoors may stand; an item may be exactly as tall as the wall. An item taller than `wallHeight` can stand only outdoors; that follows from its height, and nothing in its definition says it.

A wall's drawn `height` is `wallHeight`, or less while it is being built or taken down (see Unbuilt walls). The lift, the faces, and the shadow all come from `height`.

## The prism

A wall is drawn from its **footprint**: the union of a connected run of walls' bands and junction polygons, the shapes the plan draws, with no gaps cut at openings. It is one shape with one outline. Openings never cut the footprint: shadows, sorting, selection, and sight use it uncut.

The **drawn outline** is the footprint's outline with the notches that openings add (see Doors and windows). From the drawn outline come three things.

- The **base**, where the wall meets the ground: the drawn outline itself. It is the blueprint's width, the widest the wall ever is.
- The **cap**, the wall's top: the drawn outline inset by `taper` along the wall's sides (see Joins for its corners), then lifted up the screen by `lift`. A wall tapers across its thickness and not along its length: where a wall ends in the open, the cap runs to the end, square. In the full-height views the cap keeps the footprint's unnotched shape, inset, and a notch is cut only into the faces and base between sill and head (see Doors and windows).
- A **face** on each edge of the drawn outline: the quad, or at a dropped edge the triangle, between that edge on the base and what it maps to on the cap.

`taper` is a fraction of the wall's own thickness, one config value: 0.2 per side, so the cap is 0.6 of the wall's thickness. A Standard wall is 0.20 m wide at the ground and 0.12 m across its cap. Light, Standard, and Heavy walls (0.15, 0.20, and 0.30 m) have tapers of 0.03, 0.04, and 0.06 m and caps of 0.09, 0.12, and 0.18 m.

`lift = height * wallLift`, and `wallLift` is the one number the view changes (see Views).

With `n` an outline edge's outward unit normal in the plan, its face shows on the screen with a width of

```
faceWidth = taper + lift * n.y
```

measured across the edge. A face with `faceWidth <= 0` is hidden. A face looking south shows `taper + lift`, and one looking due east or west shows `taper`: on a Standard wall a side strip of a wall running north to south is 0.04 m. A side strip narrows as its wall turns: a face whose normal tilts north of east or west by an angle `t` shows `taper - lift * sin t`, and is gone at `sin t = taper / lift`. On a Standard wall that is 11.5 degrees off north to south in the short-wall view (asin(0.04 / 0.20)) and 2.6 degrees in the full-height views (asin(0.04 / 0.875)). A face whose normal tilts south of east or west widens. The inner ring of a closed room is outline like any other, so the inside of a north wall shows its south-looking face into the room.

A point at height `z` on a face sits `z / height` of the way from the base to the cap. A face is the wall's elevation squashed to its width, and anything on the wall at a height (an opening's sill and head) lands on the face at that fraction. The face reaches only to `height`, so the part of an opening above it is not drawn.

Visible faces draw first, then the cap over them, then the outline.

## Views

The view is one setting with three states. The player changes it with a button in the game HUD that steps through the views. Until roofs draw, the button steps between the first two. A new game opens in the short-wall view.

The widths are for a Standard wall (taper 0.04 m). The floor hidden behind a south wall is `lift - taper`, from the footprint's north edge to the lifted cap's.

| View | `wallLift` | `lift` | South face shows | Floor behind a south wall hidden by its cap |
|---|---|---|---|---|
| Short walls | 0.08 | 0.20 m | 0.24 m | 0.16 m |
| Full-height walls | 0.35, the placed-item `heightRatio` | 0.875 m | 0.915 m | 0.835 m |
| Full-height walls with roofs | 0.35 | 0.875 m | 0.915 m | the whole room, under its roof |

In the short-wall view almost nothing of the floor plan is hidden. In the full-height views a wall stands at the placed items' scale. In the roofs view, roofs draw on the full-height walls and cover the rooms; what a roof is, how it is drawn over a freeform plan, and its materials belong to [Roofs](./roofs.md). Roof slopes take the same light as wall faces.

The view changes how walls and roofs are drawn and nothing else. Shadows, sorting, collision, and sight are the same in all three.

## Items and wall height

The short-wall view draws walls compressed, at a `wallLift` of 0.08, while placed items keep their lift of 0.35, so most items stand taller on the screen than the short wall behind them. That is the look of the view; it says nothing about real heights. A workbench's 0.8 m worktop lifts 0.28 m, against the wall's 0.20 m.

A placed item meant to stand inside a building is at most `wallHeight` tall (see Wall height), and furniture and almost everything else stays under it. So in the full-height views nothing indoors rises past the walls around it, and everything indoors fits under a roof.

## Light and tone

There is one light, the one placed items are shaded by: azimuth 315 degrees, in the rendering view config.

The cap carries the wall material's wall-top look, the procedural pattern a built wall shows in plan (plank runs, stone courses), continuous across junctions, unshaded.

A face is the material's colour times a tone set by the plan bearing of its outward normal (degrees clockwise from north). The rule is the same for wall faces and placed-item sides, so a workbench's front and the wall behind it, facing the same way, are the same shade.

| Face looks | Bearing | Tone |
|---|---|---|
| West | 270 | 0.88 |
| South | 180 | 0.56 |
| South-east | 135 | 0.44 |
| East | 90 | 0.44 |

Between neighbouring anchors the tone is linear in bearing. A face looking anywhere north of west takes 0.88 and one looking anywhere north of east takes 0.44. Tone changes only where the face direction changes: collinear outline edges (a face broken by a junction's vertex) are one face and one tone. The four anchors are for the light at 315 degrees and turn with it.

## Outline and highlight

Walls take the placed-item part outline from the rendering view config: the silhouette stroke `partOutline color` #33241A at `widthMeters` 0.03 m round the cap and the visible faces together, and the top stroke `topColor` #33241A at `topWidthMeters` 0.025 m and `topOpacity` 0.8 round every edge of every cap ring. The whole outline draws with the wall's depth strips (see Draw order).

A highlight line a quarter of the cap's width, the cap colour lightened by about 18%, runs with its centre 0.3 of the cap's width in from each cap edge whose outward normal looks toward the light (`n . toLight > 0`, the north and west edges of a wall square to the screen).

No line is drawn across the footprint where a band meets a junction, and none along the mitre between two faces; the change of tone marks it.

Every line and edge of a wall is smooth at any angle. A wall drawn on a diagonal has no stair steps along its outline, its cap, its faces, its highlight, or its doors and windows: the game is drawn from vectors and a wall reads that way.

## Small sizes

A wall face narrower than one screen pixel draws one screen pixel wide, as long as the cap beside it keeps at least one screen pixel of width, so a wall three pixels wide or more is drawn whole: every wall is at the default zoom, the thinnest included. From the default zoom in, no stroke of a wall draws thinner than one screen pixel.

A wall narrower than three pixels is a line: one band along its centre, as wide as the wall and never under a pixel, in a colour part way from the wall's own to the outline's (60% of the way by default, which makes a Wood wall's line #6F5034). It has no cap, no highlight, and no outline, and in the short-wall view no faces, so far out a building reads as lines in the colour of its walls, not as a block of outline. A built door or window on such a wall is a break in the line in the door's or the glass's colour; one not yet built draws nothing, and neither does one a wall still being built has not risen to. Where a line meets two or more walls that stand, it stops at their edge. Where one standing wall ends on a line, the line runs on through and the wall stands from the line's edge, so no stub of it shows past the line. Two lines alike at a corner are one line round it, coming to a point as the wall's own corner does; three or more at a point, or two of unlike width or colour, each run on far enough to cover it.

In the full-height views the line is the wall's top, as far up the screen as a standing wall's cap, and the wall stands under it: each side that faces the viewer is a plain face from the ground up to the line, in the wall's colour at that side's tone, with no outline, wherever it would be a pixel wide or more. A wall running north to south shows the face of its south end and nothing else under its line. A corner of two lines has its faces meet at the corner, and a line ending on a wall that stands leaves that end to the standing wall's faces. A built door or window whose head is under the wall's top leaves the line whole, as a cap runs over one, and shows on the long face between its sill and its head: a window in the glass's colour, and a door darker than the face, part way to the outline's colour as the line is, since a leaf in the wall's own material would not show on its face.

Farther out than the default zoom, a wall that still stands draws its outline and its cap's top line thinner and fainter: at most 11% of the wall's width on the screen, so the outline never outweighs the wall it runs round. Walls joined in one standing stretch share the thinnest one's outline. The three pixels, the 60%, the 11%, and the zoom the thinning starts under (24 px a metre, the default zoom's level) are the config's defaults, as every number here is; with the default zoom levels a Light wall is a line from the 16 px a metre level out and every wall from the 8.

The notch at an opening is detail for close views. Its depth is how far the wall steps in on each side, half the wall's thickness less half the opening's, and it draws only while that depth is at least one screen pixel. Each opening is judged alone, so two in one wall can differ. At the default zoom, 24 px a metre:

| Wall | Thin opening | Regular opening | Thick opening |
|---|---|---|---|
| Light, 0.15 m | 0.05 m deep, 1.2 px: notched | 0.035 m, 0.84 px: flat | 0.015 m, 0.36 px: flat |
| Standard, 0.20 m | 0.075 m, 1.8 px: notched | 0.06 m, 1.44 px: notched | 0.04 m, 0.96 px: flat |
| Heavy, 0.30 m | 0.125 m, 3.0 px: notched | 0.11 m, 2.64 px: notched | 0.09 m, 2.16 px: notched |

An opening with no notch drawn is flat: the drawn outline is the footprint's outline, straight across the opening, the opening lies on the wall's faces as its elevation, and in the short-wall view its plan drawing lies across the cap's drawn width.

## Doors and windows

A door or window has its own thickness, independent of the wall it sits in. The player picks it from a few thickness presets, as a wall's thickness is picked, so a thin window can sit in a thick wall. An opening is centred in the wall's thickness and is never thicker than its wall: while the pointer is on a wall, the card of a preset thicker than that wall is faded, and placing one there is refused with the reason, "thicker than the wall". With the presets below and the stock wall thicknesses (0.15 m, 0.20 m, and 0.30 m) every preset fits every wall. Where it is thinner, the wall is notched, in every view close enough that the notch is at least a screen pixel deep (the table above): across the opening the wall's outline steps in to the opening's own thickness on both sides, with a jamb face at each end of the notch. In a notch the view passes down to whatever stands lower: beside a door, the leaf's own face and the ground; beside a window, the glass's own face and the top of the wall below the sill. The leaf or glass at the back of a notch stands straight and takes no taper; the jamb faces are wall faces and take the wall's taper. Because the cap is narrower than the wall, an opening can be thinner than its wall and still wider than the cap beside it (a Thick opening in a Light wall): the cap then has no notch, it ends at the jambs, and the leaf or glass stands a little proud of it on each side. In the full-height views the notch runs from the sill to the head and the cap stays whole. In the short-wall view it runs from the cap down to the sill.

In the full-height views an opening draws on the visible face as its elevation, between its sill and its head mapped onto the face as any height is. The cap, and the face above the head, run on over it, and the cap is plain. The notch shows as a recess in the face, with the leaf or glass set back in it. An opening as thick as the cap beside it or thicker (a Thick opening in a Light wall) has no recess in these views and draws flat on the face.

The short-wall view shows the notch on the cap: the cap steps in to the leaf or glass, which draws there as its plan drawing. In the notch on the side toward the viewer, a door shows its leaf running down to the ground between its jambs, and a window shows its glass down to the sill, then the sill's top, then the wall below it running to the ground. The head is not drawn in this view: the glass runs from the cap to the sill, which sits 0.36 of the way up the face.

![Doors and windows up close: a door and a window in a Standard wall, short view on the left and full-height view on the right. In the short view the cap steps in on both sides to the leaf or glass, with a jamb at each end; the door's leaf runs down to the ground, and the window shows its glass, its sill top, and the wall below. In the full-height view the cap runs over each opening and the leaf or glass sits back in the face](./mocks/wall-look-openings.png)

*A door and a window in a Standard wall: short walls on the left, full-height walls on the right.*

| Opening | Sill | Head |
|---|---|---|
| Door | 0 (the ground) | 2.0 m |
| Window | 0.9 m | 2.0 m |

Doors and windows share one set of thickness presets, Regular the default:

| Preset | Thickness |
|---|---|
| Thin | 0.05 m |
| Regular | 0.08 m |
| Thick | 0.12 m |

A closed door's leaf fills its opening on the face. An open door leaves its opening clear from the ground to its head, so what stands in it or behind it shows through. When a door is open or closed is in [Doors](./doors.md) (not built); until then every door is drawn closed.

## Shadows

A wall casts a shadow along the one light and away from it (toward the lower right). The shadow is 0.66 m long per metre of height, 1.65 m for a wall. Placed-item shadows are the shadow system's, by the same rule, so heights read by comparing shadows. The 0.66 is a look value, not derived from the light's elevation.

A wall's shadow is its footprint swept along the shadow direction, `-toLight`, from 0 to `height * 0.66`. A window lets light through only where both faces of the opening are cleared: the patch is the intersection of the two lines where the opening meets the wall's two faces (the light side and the far side, the footprint's, not the notch's), each swept from `sill * 0.66` to `head * 0.66` along the shadow direction, and it is taken out of the wall's shadow. A closed door casts as wall; an open door lets light through by the window rule with a sill of 0.

Shadows are the same in all three views. A wall contributes its swept shape and its openings' patches; how shadows are drawn (soft vector-feathered edges, and how they stack with the player visibility cover and the enclosed look) is the shadow system's, shared with placed items and sight edges.

## Draw order

Walls sort back to front with colonists, placed items, and trees by ground position, by the rule placed items sort by. A wall draws in front of anything standing north of it and behind anything standing south of it, along its whole length, at any angle.

To hold that along an angled or bent wall, a wall enters the order the way a placed item does: its footprint is cut into depth strips by the rule an item's collider is cut by (the [technical design](../../../technical/rendering/rotatable-placed-items.md), sections 6.7 and 8). Each strip is one interval of the footprint within one vertical screen band, anchored at its southern edge. A band across a room holds two intervals, the north wall and the south wall, each its own strip, so a colonist inside the room sorts after the one and before the other.

Nothing of a wall lies outside its footprint on the ground, so the whole wall (its faces, its cap, and its outline) sorts as its depth strips.

A storage container against the inside of a south wall is partly covered by that wall's cap, and a shelf against the inside of a north wall draws over that wall.

## Joins

Walls meet at any angle: corners, T-junctions, a thin wall meeting a thick one, acute and obtuse corners. At every join:

- The base is the drawn outline, which is the footprint everywhere but at a notch, and the footprint tiles each band and junction polygon with no gap or overlap, so a joint clean in plan is clean at the base. It needs no offset rule.
- The cap is the drawn outline inset by the taper with mitre joins: every cap corner takes the mitre point, where its two inset edges meet, so a sharp inner corner stays as sharp as the footprint's. Where an outline edge is too short to survive the inset it drops from the cap, and its face is the triangle from its base edge to the shared cap vertex. The cap never crosses itself, and since both sides of a band inset by 0.2 of its thickness, a band's cap cannot collapse. Where walls of different thicknesses meet, each insets by its own taper, and the cap steps at the junction as the footprint does.
- The caps form one continuous shape with one outline and no seam line across the joint.
- Neighbouring faces meet edge to edge, along the line from a base vertex to the cap vertex or vertices it maps to, with no gap, overlap, or sliver between them.

Foundations of one material that touch become one once both are built ([Foundations that touch](./building-construction.md#foundations-that-touch)), and their walls then share corners as any walls do. Walls on two foundations that are still two are joined the same way. A wall belongs to one foundation and stands just inside its edge, so two walls that meet across the line between two foundations stop short of each other: end to end, an end against the side of the neighbour's wall, two walls back to back along the line, or the corners of two rooms that touch at a point. Where the game counts that gap as closed (a room sealed, no path through), the gap is drawn as wall, and the pair reads as one wall: one cap, one outline, faces that run on, and no line across the join, at every zoom and in every view. A wall that meets the line at a slant is joined the same: it turns at its end to meet the other wall, and far out its line does too. Where the two walls differ, the gap is the less finished wall's: between a finished wall and one half built it stands half built and rises with the work, the finished wall's end showing above it; between a finished wall and one being taken down it comes down with that wall. Only wood walls exist, so two materials cannot meet yet.

The cases a build shows clean, square to the screen and turned:

1. An L corner.
2. A T-junction.
3. An acute corner at 30 degrees.
4. A corner sharper than 30 degrees, where a new wall starts at an existing wall's vertex (20 degrees).
5. An obtuse corner (135 degrees).
6. A Light wall (0.15 m) meeting a Heavy one (0.30 m), in a straight run and at a corner.
7. A door next to a corner, at the least distance an opening may sit from a junction.
8. A free wall end: square, with no taper, its face standing straight under the cap's end where it looks toward the viewer.
9. Walls on two foundations that meet: end to end, an end against a wall's side, back to back, and corner to corner.

## Blueprints

A blueprint is a wireframe of the finished object: the edges the built thing will show in the current view, its height included, drawn as lines in the blueprint's line style, with no pattern, no highlight, and no tone. Every line of a wireframe, its height edges included, is the same line as its plan outline. A blueprint wall or door or window has no fill at all; a blueprint foundation is the one exception. A wall shows its progress by the solid rising inside its wireframe, but a slab is one step high and has nothing to rise, so a blueprint foundation keeps a fill under its wireframe in two layers: a faint base in the blueprint tint, and over it the floor colour, which deepens with build progress. That fill covers the floor alone: the step's face stays unfilled, and there are no joints.

- **A blueprint wall** is the wireframe of the built wall in the current view: the cap's outline, and the outline of each face the built wall shows (its foot along the base, its top along the cap, and the lines between them at its ends), so in the short-wall view the short prism's edges and in the full-height views the full-height prism's. It shows exactly the edges the built wall would at that zoom: where the built wall is a line (Small sizes), the blueprint is one line along its centre, where the built line is. In the full-height views the built line wall stands under its line, so the blueprint is that line at the finished height and the outline of each face the built wall shows: the face's foot on the ground and the line up each of its ends, with nothing filled between them. A face too narrow for its two end lines to stand apart, as the south end of a wall running north to south is, is one line from the end of the wall's line down to the ground. It sorts with colonists, items, and trees as a built wall does.
  A blueprint wall that will close against a wall on the next foundation is the wireframe of the joined shape: its lines run across the gap to that wall and close on it, and two such blueprints are one wireframe with no line between them.
- **A blueprint door or window** is the wireframe of the built opening on its wall, the built wall's or the blueprint's: its outline across the cap, the notch's edges where the notch draws, and its outline on each visible face between its sill and its head.
- **A blueprint foundation** is the wireframe of the built slab over its progress fill: see Foundations.

The drawing tools' placement ghost, which follows the pointer before anything is placed, is a preview rather than a blueprint, and stays a filled, see-through drawing of the thing.

## Unbuilt walls

As a wall is built its drawn height is `wallHeight` times its build progress, so its lift, its faces, and its shadow grow with the work and reach full at completion; the construction visuals that show the work invested draw on that rising cap and its faces. The base is full width, the blueprint's width, from the first moment of work. As the wall rises its cap is inset in proportion to its current height (`taper * height / wallHeight`), so the faces keep one slope all the way up, and the rising wall is the lower part of the finished prism. Its blueprint wireframe stays drawn round it until it is complete: the solid wall grows inside the wireframe, whose lines below the solid cap lie on the solid's own edges. A wall drawn as a line rises the same way: its line stands as high as the work, over its faces in the full-height views, inside the blueprint's lines. Deconstruction runs the same way down, with no wireframe: a wall being taken down is not a blueprint.

## Foundations

A built foundation is a low slab, one step high: `foundationHeight`, 0.15 m, the same for every foundation and every material. Its floor is its own colour, laid in its material's pattern, so a room reads as floor, wall, floor.

### The step

The slab is drawn by its edge only. The floor stays exactly on the plan footprint, so walls, placed items, colonists, and anything else standing on it draw where they would on flat ground, and nothing on it is lifted. What shows the height is a face hanging from the floor's edge down the screen, over the ground just outside the footprint, by `foundationHeight * heightRatio`, the lift placed items use: 0.0525 m, drawn to the whole millimetre, 53 mm. The slab draws the same in every wall view; switching the view changes nothing about it.

With `n` an edge's outward unit normal in the plan, the face below it shows `53 mm * n.y` across the edge, and it shows only where `n.y > 0`:

- An edge facing south shows the whole 53 mm.
- An edge turned toward the south shows less: one facing south-east or south-west (45 degrees) shows 37.5 mm across, still 53 mm deep straight down the screen.
- An edge facing due east or west shows no face at all. In this view a rise along such an edge goes straight up the screen along the edge itself and has no width; the outline is all the edge has. In general an edge whose outward normal points `t` south of due east or due west shows `53 mm * sin t` across (`t` is 90 degrees for a south edge): 9.2 mm at 10 degrees, 26.5 mm at 30.
- An edge facing anywhere north shows nothing; the floor's edge is the step's top, seen from above.

A face is the floor's colour times the tone of its bearing, by the table in Light and tone: a south face 0.56, a south-east one 0.44, a south-west one 0.72. It is plain, with none of the floor's pattern on it.

The step is much less than a wall. In the short-wall view a Standard wall's south face shows 0.24 m and the step 53 mm, under a quarter of it; in the full-height views the wall shows 0.915 m.

### What meets the step

- **Ground.** The face lies on the ground south of the edge. Short flora and groundcover rooted there draw over it, as anything standing south of the step stands in front of it, and so do walls, items, and colonists; the player visibility cover draws over it as over everything.
- **Another built foundation.** Two of one material that meet edge to edge are one foundation, with nothing between them. Where two of different materials meet, there is no step between them: both are at the same height. No face draws along the part of an edge another built floor covers, and no face ever lies on another foundation's floor. Where an edge is only partly covered, the uncovered part keeps its face. The two floors meet at a hairline seam (see Outline), each with its own boards up to it, which may run different ways.
- **A blueprint foundation, or a pending extension.** It is still ground, so a built neighbour's face draws on its side as on any ground, under the blueprint's faint fill. When it is built, the face between them goes. Its own wireframe step (Unbuilt foundations) is the step it will have when built, so it shows none along an edge a built floor already covers.
- **Ground enclosed by foundations.** A foundation can stand round a courtyard, and so can several of different materials. The courtyard's north side is the southern edge of the floor beyond it and shows the step; its south side faces north and shows none.
- **Concave and convex corners.** At a convex corner between two edges that both show a face, the two faces meet along the line straight down the screen from the corner, with no gap or overlap. Where a south-facing edge ends at a concave corner, its face ends at the floor beside it and never lies on that floor.
- **A wall on the edge.** A wall along a foundation's edge stands over it, on its own footprint, as it would on flat ground. Its base reaches past the edge by half its thickness, which covers the step's face there.

### The floor

A built floor's colour is its material's floor colour, set apart from the same material's wall colour: a Wood floor is #A8764B, a deeper, redder brown than a Wood wall's cap at #C8915A. It is darker than the wall cap and lighter than wet soil and grass; against the driest soils, near its own lightness, it stands apart by hue (warm red-brown against olive) and by its outline alone. Every value here is the material's own, and the figures are Wood's.

Wood is laid in floorboards, drawn by their joints alone: the floor is one flat colour, and the joints between boards are lines in a darker #7A5536. No board has a tone of its own.

- Each board is 0.25 m wide and 1.8 m long, with a 0.01 m joint between boards.
- Boards run along the foundation's longest edge. Its direction is taken when the foundation is placed (and again while a blueprint's shape is changed with Modify), and kept from then on: a built foundation's boards never turn when it is cut, extended, or merged. A straight run of the outline counts as one edge. Edges within a board's width (0.25 m) of the longest count as equally long; of those the one closest to east to west wins, and of two equally close, the one running north-east to south-west. So a square's boards, and those of an L with two equal runs, run east to west, and once taken the direction never changes, so no later edit of a millimetre turns them. Where no straight run is as long as a board (1.8 m), as on a curved or freeform outline of many short edges, the boards run along the long side of the smallest rectangle that encloses the outline; where that rectangle's sides are within 0.25 m of each other (a near-round or square-ish outline), they run exactly east to west, so a small edit never swings them. An unbuilt outline's direction is taken again each time it is reshaped, so a freeform blueprint's boards can turn as it is edited; once it is built the direction is fixed. The 0.25 m and 1.8 m here are placement rules, set apart from the boards' look, so retuning the boards never changes which way the next foundation's run.
- The end joints of neighbouring rows are staggered: they never fall closer than 0.54 m (0.3 of a board's length) to the joints of the row beside them.
- Boards are laid on a pattern fixed to the world, turned to the foundation's direction: the rows are lines through one fixed point of the world, so a board is the same board whatever outline it lies in. Boards are cut by the foundation's outline wherever it crosses them, at any angle. Two foundations whose boards run the same way have their joints in line across their seam; two that run different ways meet at the seam with their boards at an angle, the seam's hairline between them.

Nothing about a floor's boards changes when a neighbour is built, demolished, or snapped on. When foundations that touch become one, the younger's boards turn to the older's direction (an extension's run that way already), the seam between them goes, and nothing on the older floor moves.

### Outline

The slab takes the placed-item part outline, as walls do: the silhouette stroke round the floor and its faces together, so on a south edge the outline runs along the bottom of the face, and on the other edges along the floor's edge. A built foundation has no edge drawing of its own besides. Where two built foundations meet, the seam between them is the top stroke, a hairline in the outline's colour. No line is drawn between a floor and its own face; the change of tone marks it.

### Zoom

- At the default zoom (24 px a metre) a south edge shows a pixel of face (1.27 px) above a one-pixel outline; the joints between rows are one-pixel lines 6 px apart, and an end joint comes every 43 px along a row.
- Close up (160 px a metre) the face is 8.48 px deep, the rows 40 px apart, and the joints 1.6 px.
- The floor is drawn at the wall detail levels (2, 4, 8, 16, 24, 48, 96, and 160 px a metre), each zoom taking one of them, as walls do.
- At the 16 px a metre level the face is held at one pixel (it would be 0.84 px) and the rows are 4 px apart, with one-pixel joints.
- At the 16 px a metre level the edge is lighter than at the default zoom, as a wall's is (Small sizes): the face is no darker than the floor's line colour (the floor's colour 60% of the way to the outline's), which is what a south face is drawn in, and the outline round the floor and its faces is a trace, 11% of the face's height. The seam between two built foundations is its own width, under half a pixel.
- At the 8 px a metre level and every level farther out, the floor is its flat colour with one line round it: no face (0.42 px and less) and no joints (rows 2 px apart and less). The line is a pixel wide in the floor's line colour, in place of the outline. A seam between two built foundations fades out with distance, so a far floor of several foundations reads as one.

### Unbuilt foundations

A blueprint foundation, and one under construction, is the wireframe of its built slab (Blueprints): its outline, in the blueprint line style, and the edges of the step's faces it will have when built: each face's lower edge, the floor's edge moved straight down the screen by the face's depth, and the short line at each end of it. The step's lines follow the built face's sizes: they draw where the built face would, held at a pixel deep at the 16 px a metre level and gone from the 8 px a metre level out, where the wireframe is the outline alone. Under the wireframe the blueprint keeps its fill, a faint base in the blueprint tint and over it the floor colour deepening with build progress, the one exception to the wireframe rule (Blueprints), as [Building & Construction](./building-construction.md) describes. The fill covers the floor only; the step's face has no fill, and the floor has no joints. The floor's colour, its joints, and its faces' tone appear when the foundation is built; what the work on a foundation shows (sill beams, joists, then the deck boards in rows) is the construction visuals' design in [Building & Construction](./building-construction.md), whose last state is this floor.

### What the step does not change

The step is drawn and nothing else. Movement, nav, sight, collision, placement, selection, hit-testing, and every drawing tool act on the plan footprint as on flat ground; a click on a face is a click on the ground it lies on. A wall's height and an item's height are both measured from the floor they stand on, so the indoor height rule (Wall height) is unchanged. The rooms overlay and the enclosed look are unchanged.

## The enclosed look

The enclosed look is a slight darker tint over an enclosed area in plan, as [Building & Construction](./building-construction.md) describes. Walls with height change nothing about it: a cap or face is tinted where it draws over that area and clear where it does not.

## Selection and tools

Selecting, hit-testing, snapping, and every drawing tool act on the plan footprint in every view, never on the lifted cap.

## Player visibility

Sight is blocked at the footprint, and the player visibility cover draws over walls as over everything else: lifted caps and faces are hidden where they reach over ground the player has not seen.

On seen ground, a wall is lit or dark by who sees it now, not by the ground it is drawn over:

- A face is one surface, the same from its foot to its top. It is lit where a colonist on its side sees it, and dark as the ground before it when the only colonists who see the wall are behind it.
- The glass of a window, and a doorway, are lit when a colonist sees the wall from either side. From inside, the light on the ground outside starts under them.
- The cap is lit when a colonist sees either side of the wall.
