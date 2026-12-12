# Scenario 31: Wall look

**Status:** ready  
**Last verified:** 2026-12-11: steps 1 to 22 in order in one game by dev verbs, the look read from screenshots at zoom 3 (steps 1 to 7, steps 9 to 14 with each edit made in the source file and restaged, and step 18), zoom 8 (steps 3, 6, and 7), zooms 1.5, 3, 8, and 20 (step 19), and zooms 0.25, 3, and 20 (steps 20 and 21); steps 1, 3, 4, 6, 7, and 19 to 21 again the same day in a fresh game, on the build where a cap under a pixel wide has no highlight; steps 22 to 28 in a fresh game by dev verbs, the look read from screenshots at zooms 1, 3, and 20, step 28's edit made in the source file and restaged

Built walls stand as short prisms: a cap inset along each wall's sides and square at a free end,
toned faces on the sides that face the viewer, mitres at corners and joins with no seam, a highlight
along the lit cap edges, an outline, and doors and windows across the cap, every line of it smooth at any angle at every zoom. A wall is drawn from a view built for the camera's zoom: far out it is its cap and its outline, and no line of it thins away. Walls still being built stay flat. The look can be tuned while
the game runs. An item taller than a wall is refused inside a room and stands outdoors. A built foundation is a floor in its own colour, laid in boards along its longest edge, with a step's thin face below its south edges; an unbuilt one is the wireframe of that slab over its faint fill. Spec: [walls-with-height.md](../../technical/rendering/walls-with-height.md).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Then
`curl.exe "http://127.0.0.1:<PORT>/api/dev/reveal?on=1"` and a built foundation east of the river:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/foundation?pts=14,0;22,0;22,6;14,6&material=Wood&built=1"
```

Look with `camera&x=18&y=3&zoom=3` (the default zoom) and `zoom=8`, and for steps 19 to 21 also the
closest zoom, `zoom=20`, `zoom=1.5`, and the farthest, `zoom=0.25`; screenshots from `/api/ui/screenshot`.
Steps 22 to 28 look at the floor, which the room's walls and step 15 to 17's boxes stand on; trees
stand over parts of it.

---

## Steps

1. `walls?pts=15,1;21,1;21,5;15,5&material=Wood&thickness=Standard&host=1&built=1&close=1`: a closed
   room. Each wall's cap is narrower than its base on every side; the south wall shows a darker face
   below its cap, and the north wall shows the same face on its inside; the corners are mitred with no
   seam or gap.
2. `what=walls`: `view` `short`, `lift` 0.08, `level` 24, `pending` 0, and one graph, its `level` 24 and
   `viewsResident` 1; in `levels` only the 24 entry has a view.
3. `walls?pts=15,5;17,3.5&material=Wood&thickness=Light&host=1&built=1&close=0`: a Light wall from the
   south-west corner, standing as tall as the room's walls: a narrow cap, a darker face below it along
   its south-east side, joined to the corner with no seam. Its free end inside the room is square: the
   cap runs to the end at its full width, with no taper there.
4. `walls?pts=19.5,1;19.5,5&material=Wood&thickness=Heavy&host=1&built=1&close=0`: a Heavy wall
   meeting the north and south walls in two T joins, its side faces wider than a Standard wall's.
5. At zoom 3, a Standard wall's east and west faces, its outline, and its highlight are each a pixel wide or more;
   the highlight runs along the north and west cap edges only.
6. `opening?type=Door&pt=16.5,1&built=1` and `opening?type=Window&pt=17.5,5&built=1` (by point: step 4
   split the north and south walls into new ids): the door and the window draw across the whole cap, the
   window's glass between its frame.
7. `opening?type=Door&seg=2&t=0.5&built=0` (segment 2 is the east wall, which step 4 left whole): an
   unbuilt door on the built east wall draws see-through over the cap.
8. Read `what=walls` twice a few seconds apart: `viewBuilds`, `levelBuilds`, and `viewKeys` hold still,
   and `pending` is 0.
9. In the source `assets/config/rendering/view.xml` set `walls taperFraction="0.35"`, restage it
   (`cmake --build build --config RelWithDebInfo --target world-sim`, which compiles nothing), and run
   `view-config`: it answers `"changed":["walls taperFraction"]`; the faces widen and the caps narrow.
   Steps 10 to 14 edit, restage, and run `view-config` the same way.
10. In the source `assets/config/construction/rendering.xml` set `<glassColor>#FF2020FF</glassColor>`:
    `view-config` answers `"renderingChanged":["Opening glassColor"]`; the window's glass turns red.
11. Set `taperFraction="0.9"` and `<glassColor>#FF20</glassColor>`: `view-config` is a 400 naming
    `taperFraction` and `glassColor`, saying each file kept its running config; the walls look as they
    did after step 10, and `viewBuilds` has not moved.
12. Restore both files: the walls look as they did before step 9 (the shipped taper, blue-grey glass).
13. In `view.xml` set `walls capMinimumPixels="2"`: `view-config` answers
    `"changed":["walls capMinimumPixels"]`. At zoom 3 the Light wall has lost its taper and kept its
    height: a box, its cap as wide as the wall, the same darker face below it. The Standard and Heavy
    walls look as they did.
14. Restore `view.xml`: at zoom 3 the Light wall has its narrow cap again, a thin darker strip along
    its south-east side.
15. `spawn?def=TestOverWallBox&at=18,3&n=1&scatter=0&turn=0` (a plain box 1.2 m square and 3 m tall, half a
    metre over the walls' 2.5 m), in the larger room west of step 4's Heavy wall: a 400 naming "Too tall
    for indoors".
16. `spawn?def=TestOverWallBox&at=25,3&n=1&scatter=0&turn=0`: placed, outdoors east of the foundation.
17. `spawn?def=TestTallBox&at=18,3&n=1&scatter=0&turn=0` (the same footprint, 2 m tall): placed where
    step 15 was refused, so an item no taller than a wall stands indoors.
18. `place?def=TestOverWallBox` and move the pointer to the world point `16.3,2` in the same room, clear
    of its walls and of step 17's box (world points here are turned into the window pixels `ev=move` takes
    with `what=camera`, [the camera view](../README.md#the-camera-view)): the ghost is red with "Too tall
    for indoors" beside it, and `what=placement` reads `valid` false with that `reason`. Move it to
    `23.5,5.2`, open ground east of the foundation and clear of step 16's box: `valid` is true and no
    `reason` is given. Right-click to leave: `what=placement` reads `state` `none`.
19. Look at the Light wall of step 3 with `camera&x=16&y=4.2` at `zoom=3`, `zoom=8`, and `zoom=20`: its
    outline, the edges of its cap and its face, and its highlight are smooth diagonal lines at each zoom,
    with no stair steps, and crisp at each, a line's soft edge a pixel or two wide and at none of them a
    blur. At `zoom=1.5` the wall is a dark band two or three pixels across with no cap or face to tell
    apart, its two edges smooth. After each zoom `what=walls` reads `level` 24, 48, 160, and 8, and once
    `pending` is 0 the graph's `level` is the same.
20. `camera&x=18&y=3&zoom=0.25`, the farthest zoom: the room is a dark rectangle of lines a pixel or
    more wide on the lighter foundation, the Heavy wall a line across it and the Light wall a short
    diagonal inside; no wall is missing, and no line runs off across the map. `what=walls` reads `level`
    2. Back at `zoom=3` the walls look as they did after step 14 and `level` reads 24.
21. At `zoom=20`, once `pending` is 0, read `what=walls` twice a few seconds apart: `level` 160, and
    `viewBuilds`, `levelBuilds`, and `viewKeys` hold still.
22. `camera&x=18&y=6&zoom=3`: the floor is one flat brown, darker and redder than the wall caps, crossed
    by thin joint lines running east to west along its 8 m sides, with staggered end joints, every line
    smooth. Below the south edge (y 6) a thin darker band about a pixel deep, then the outline; the
    north, east, and west edges show the outline alone.
23. `what=floors`: one group of one foundation, `lift` 0.0525, `level` 24, `faceEdges` 1;
    `what=construction` gives the foundation `floorBearingDegrees` 90.
24. `camera&x=18&y=6&zoom=20`: the band below the south edge is about 8 px deep and plain; the rows are
    about 40 px apart. `what=floors` reads `level` 160.
25. `camera&x=18&y=3&zoom=1`: the floor is one flat colour with its outline, no joints and no band.
26. `foundation?pts=22,0;25,0;25,6;22,6&material=Wood&built=1` at zoom 3 (a 3 by 6 m neighbour, its long
    sides north to south): its joints run north to south and meet the first floor's at the seam along
    x 22, a hairline between them, and the first floor looks as it did. The band shows below the new
    floor's south edge (y 6, x 22 to 25), in line with the first's. `what=floors`: one group of two
    foundations, `seams` 1; `what=construction` gives the new one `floorBearingDegrees` 0.
27. `foundation?pts=14,7;22,7;22,9;14,9&material=Wood&built=0`: a blueprint 1 m south draws faint, with
    its blue outline and no joints and no band of colour. At zoom 20 (`camera&x=18&y=9`) a second blue
    line runs about 8 px below its south edge, closed by a short line at each end, with the ground
    showing between the two. At zoom 1 the second line is gone and the outline stays.
28. In the source `assets/config/construction/materials.xml` set the Wood `<Foundation>` palette colour
    to `#3060C0FF`, restage, and run `view-config`: it answers
    `"patternsChanged":["Wood floor palette"]`, the floors turn blue, and the walls keep their colour.
    Restore it, restage, and run `view-config`: the floors are brown again.
29. `control?action=exit`.
