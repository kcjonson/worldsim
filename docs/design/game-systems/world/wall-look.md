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
- The **cap**, the wall's top: the drawn outline inset by `taper` on every side (see Joins for its corners), then lifted up the screen by `lift`. In the full-height views the cap keeps the footprint's unnotched shape, inset, and a notch is cut only into the faces and base between sill and head (see Doors and windows).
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

## Small sizes

No stroke draws thinner than one screen pixel. A wall face narrower than one screen pixel draws one screen pixel wide, as long as the cap beside it keeps at least two screen pixels of width. Where holding the faces at a pixel would leave the cap under two pixels, the faces are not drawn, and the wall is its cap, at the footprint's full width, and its outline; so at a far zoom a wall is its cap and its outline.

The notch at an opening is detail for close views. It draws only while its depth is at least two screen pixels. Farther out the drawn outline is the footprint's outline, straight across the opening, and the opening draws across the wall's whole thickness.

## Doors and windows

A door or window has its own thickness, independent of the wall it sits in. The player picks it from a few thickness presets, as a wall's thickness is picked, so a thin window can sit in a thick wall. An opening is centred in the wall's thickness and is never thicker than its wall: a preset thicker than the wall is not offered for it. Where it is thinner, the wall is notched: across the opening the wall's outline steps in to the opening's own thickness on both sides, with a jamb face at each end of the notch. In a notch the view passes down to whatever stands lower: beside a door, the leaf's own face and the ground; beside a window, the glass's own face and the top of the wall below the sill. The leaf or glass at the back of a notch stands straight and takes no taper; the jamb faces are wall faces and take the wall's taper. Because the cap is narrower than the wall, an opening can be thinner than its wall and still wider than the cap beside it (a Thick opening in a Light wall): the cap then has no notch, it ends at the jambs, and the leaf or glass stands a little proud of it on each side. In the full-height views the notch runs from the sill to the head and the cap stays whole. In the short-wall view it runs from the cap down to the sill.

In the full-height views an opening draws on the visible face as its elevation, between its sill and its head mapped onto the face as any height is. The cap, and the face above the head, run on over it, and the cap is plain. The notch shows as a recess in the face, with the leaf or glass set back in it.

The short-wall view shows the notch on the cap: the cap steps in to the leaf or glass, which draws there as its plan drawing. In the notch on the side toward the viewer, a door shows its leaf running down to the ground between its jambs, and a window shows its glass down to the sill, then the sill's top, then the wall below it running to the ground. The head is not drawn in this view: the glass runs from the cap to the sill, which sits 0.36 of the way up the face.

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

A closed door's leaf fills its opening on the face. An open door leaves its opening clear from the ground to its head, so what stands in it or behind it shows through. When a door is open or closed is the door's own design.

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

The cases a build shows clean, square to the screen and turned:

1. An L corner.
2. A T-junction.
3. An acute corner at 30 degrees.
4. A corner sharper than 30 degrees, where a new wall starts at an existing wall's vertex (20 degrees).
5. An obtuse corner (135 degrees).
6. A Light wall (0.15 m) meeting a Heavy one (0.30 m), in a straight run and at a corner.
7. A door next to a corner, at the least distance an opening may sit from a junction.
8. A free wall end, whose end edge is a face like any other.

## Unbuilt walls

A blueprint draws flat in plan as [Building & Construction](./building-construction.md) describes. As a wall is built its drawn height is `wallHeight` times its build progress, so its lift, its faces, and its shadow grow with the work and reach full at completion; the construction visuals that show the work invested draw on that rising cap and its faces. The base is full width, the blueprint's width, from the first moment of work. As the wall rises its cap is inset in proportion to its current height (`taper * height / wallHeight`), so the faces keep one slope all the way up. Deconstruction runs the same way down.

A door or window not yet built on a finished wall draws as a ghost of the opening on the wall's cap and on its visible faces, where the built opening will be, and sorts with the wall.

## The enclosed look

The enclosed look is a slight darker tint over an enclosed area in plan, as [Building & Construction](./building-construction.md) describes. Walls with height change nothing about it: a cap or face is tinted where it draws over that area and clear where it does not.

## Selection and tools

Selecting, hit-testing, snapping, and every drawing tool act on the plan footprint in every view, never on the lifted cap.

## Player visibility

The player visibility cover draws over walls as over everything else: lifted caps and faces are covered where they reach over ground the player has not seen. Sight is blocked at the footprint.
