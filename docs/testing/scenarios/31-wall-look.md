# Scenario 31: Wall look

**Status:** ready  
**Last verified:** 2026-12-11: steps 1 to 22 in order in one game by dev verbs, the look read from screenshots at zoom 3 (steps 1 to 7, steps 9 to 14 with each edit made in the source file and restaged, and step 18), zoom 8 (steps 3, 6, and 7), zooms 1.5, 3, 8, and 20 (step 19), and zooms 0.25, 3, and 20 (steps 20 and 21); steps 1, 3, 4, 6, 7, and 19 to 21 again the same day in a fresh game, on the build where a cap under a pixel wide has no highlight; steps 22 to 36 in a fresh game by dev verbs, the look read from screenshots at zooms 1, 3, and 20; 2026-12-12: steps 22 to 34 and 37 to 39 on another site in a fresh game by dev verbs, the counts read from `what=floors` and `what=walls` and the look from screenshots at zooms 3 and 20, the palette edit made in the staged file; steps 40 to 71 in a fresh game after steps 1 and 29, the strip's cards read from `/api/ui/tree`, the placements from `what=construction`, the refusal from `what=drawing` and a screenshot, with `/api/ui/lint` at 0 in the door and window tools; steps 72 to 87 in a fresh game by dev verbs, the look read from screenshots at zooms 3, 6, and 20 and the counts from `what=walls`

Built walls stand as short prisms: a cap inset along each wall's sides and square at a free end,
toned faces on the sides that face the viewer, mitres at corners and joins with no seam, a highlight
along the lit cap edges, an outline, and doors and windows across the cap, every line of it smooth at any angle at every zoom. A wall is drawn from a view built for the camera's zoom: far out it is its cap and its outline, and no line of it thins away. A wall draws in front of a colonist, a placed item, or a tree standing north of it and behind one standing south of it, and over the grass. Walls still being built stay flat. The look can be tuned while
the game runs. A door or window has its own thickness, picked in its tool from Thin, Regular, and Thick and kept through a split of its wall; one thicker than its wall is refused. An item taller than a wall is refused inside a room and stands outdoors. A built foundation is a floor in its own colour, laid in boards along its longest edge, with a step's thin face below its south edges; an unbuilt one is the wireframe of that slab over its faint fill. Spec: [walls-with-height.md](../../technical/rendering/walls-with-height.md).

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
stand over parts of it. Steps 77 to 79 move Bob (`<BOB_ID>`, his `id` in `what=colonists`, read after step 70). A colonist
is drawn centred on the point he is sent to, so his feet are about half a metre south of it, and it is
his feet a wall sorts him by: at `20.3,4.4` they are just north of the south wall's inner face (y 4.9),
at `20.3,4.8` south of its outer face (y 5.1). Step 80's storage container is 0.54 m deep, its body
flush with that inner face.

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
22. `camera&x=18&y=6&zoom=3`: the floor is one flat brown, darker and redder than the wall caps.
23. Same view: thin, smooth joint lines run east to west, each row's end joints off the next row's.
24. Same view: a darker band about a pixel deep below the south edge; the other edges are outline alone.
25. `what=floors`: one group of one foundation, `lift` 0.0525 (the unheld lift; the face draws 53 mm), `level` 24, `faceEdges` 1.
26. `what=construction`: the foundation's `floorBearingDegrees` is 90.
27. `camera&x=18&y=6&zoom=20`: the band is about 8 px deep, the rows about 40 px apart, `level` 160.
28. `camera&x=18&y=3&zoom=1`: the floor is one flat colour with its outline, no joints and no band.
29. `foundation?pts=22,0;25,0;25,6;22,6&material=Wood&built=1`, zoom 3: its joints run north to south.
30. Same view: a hairline along x 22 between the two floors, the first as it was, the band below both.
31. `what=floors`: one group of two foundations, `seams` 1; note `groupings` and `viewBuilds`.
32. `what=construction`: the new foundation's `floorBearingDegrees` is 0.
33. `foundation?pts=14,7;22,7;22,9;14,9&material=Wood&built=0`: a faint blueprint, blue outline, no joints.
34. `what=floors`: `groupings` and `viewBuilds` are as step 31 noted.
35. `camera&x=18&y=9&zoom=20`: a second blue line about 8 px below its south edge, closed at each end.
36. `camera&x=18&y=9&zoom=1`: the second line is gone and the outline stays.
37. Set the Wood `<Foundation>` palette colour to `#3060C0FF` in the source `materials.xml` and restage.
38. `view-config`: `"patternsChanged":["Wood floor palette"]`; the floors turn blue, the walls do not.
39. Restore the colour, restage, `view-config`: the floors are brown again.
40. `walls?pts=23.5,0.5;23.5,5.5&material=Wood&thickness=Standard&host=<id of step 29's foundation>&built=1&close=0`:
    a Standard wall stands north to south on the second floor.
41. `camera&x=23.5&y=3&zoom=8`: the wall runs down the middle of the frame.
42. Build > Door: where the wall tool's thickness cards sit, the strip shows Thin 0.05 m, Regular 0.08 m,
    and Thick 0.12 m, Regular picked.
43. Click the Thin card: it is the picked one.
44. Click the wall at `23.5,1.5`: "Opening placed"; in `what=construction` that door's `thicknessPreset`
    is `Thin` and its `thicknessMeters` 0.05.
45. Build > Window: Thin is still picked.
46. Click the Thick card: it is the picked one.
47. Click the wall at `23.5,4.5`: that window's `thicknessPreset` is `Thick` and its `thicknessMeters` 0.12.
48. Same view: the door and the window each draw across the wall's whole cap.
49. `walls?pts=23.5,3;24.7,3&material=Wood&thickness=Standard&host=<the same>&built=1&close=0`: the wall
    splits at `23.5,3`; the door and the window are each on a new `wall` id, `Thin` and `Thick` as placed.
50. `opening?type=Window&pt=15,3&built=1` (no `thickness`): its `thicknessPreset` is `Regular`.
51. `opening?type=Window&pt=21,2&thickness=Huge`: a 400, "opening: unknown thickness 'Huge'".

No shipped preset is thicker than a shipped wall, so steps 52 to 68 make one by an edit to
`materials.xml`, and steps 69 to 71 put the file back.

52. Set the Thick `<Thickness>` to `0.18` in the source `assets/config/construction/materials.xml` and
    restage (build the `world-sim` target): the copy beside the exe reads `0.18`.
53. `control?action=reload`: a new game loads, which reads the presets; `what=scene` names `game` again.
54. `reveal?on=1`: the whole map shows.
55. The Preconditions' foundation call: the floor is there again, its id 1.
56. `walls?pts=15,2;21,2&material=Wood&thickness=Standard&host=1&built=1&close=0`: a Standard wall.
57. `walls?pts=15,4;21,4&material=Wood&thickness=Light&host=1&built=1&close=0`: a Light wall south of it.
58. `camera&x=18&y=3&zoom=8`: both walls cross the frame.
59. Build > Door: the strip shows Thin 0.05 m, Regular 0.08 m, and Thick 0.18 m.
60. Pointer on the Light wall at `18,4`: the Thick card is faded.
61. Pointer on the Standard wall at `18,2`: the Thick card is not faded.
62. Pointer on the Light wall at `18,4`: the Thick card is faded again.
63. Pointer onto the strip: there the Thick card is not faded.
64. Click the Thick card: it is the picked one.
65. Pointer on the Light wall at `18,4`: the preview is red and the strip reads "thicker than the wall".
66. Click there: nothing is placed, and a toast reads "Invalid opening", "thicker than the wall".
67. Click the Standard wall at `18,2`: a door is placed, its `thicknessPreset` `Thick`.
68. `opening?type=Door&pt=16,4&thickness=Thick`: a 400, "opening: thicker than the wall".
69. `git restore assets/config/construction/materials.xml` and restage: the copy beside the exe reads `0.12`.
70. `control?action=reload`: a new game loads.
71. Build > Door: the strip shows Thick 0.12 m.
72. `reveal?on=1`: the whole map shows.
73. The Preconditions' foundation call: the floor is there again.
74. Step 1's `walls` call: the closed room stands on it.
75. `time?speed=0`: the colonists stand still.
76. `camera&x=20.3&y=4&zoom=6`: the room's south wall crosses the frame.
77. `teleport?colonist=<BOB_ID>&to=20.3,4.4`: the south wall's cap hides Bob's feet.
78. `teleport?colonist=<BOB_ID>&to=20.3,4.8`: Bob draws over the south wall, feet and all.
79. `teleport?colonist=<BOB_ID>&to=20.3,1.4`: Bob stands inside by the north wall, his head drawn over it.
80. `spawn?def=StorageBox&at=20.3,4.63&n=1&scatter=0&turn=0`: the south wall's cap hides the lower front of
    the storage container.
81. `walls?pts=15,0.1;19,0.1&material=Wood&thickness=Standard&host=1&built=1&close=0`: a wall stands along
    the floor's north edge.
82. `camera&x=17&y=0&zoom=20`: that wall's cap is drawn over the grass north of the floor, no grass over it.
83. `camera&x=17.5&y=3&zoom=6`: the room and that wall are in the frame.
84. `spawn?def=Flora_TreeOak&at=18.5,0.8&n=1&scatter=0`: the oak's trunk draws over step 81's wall, and its
    foot is hidden behind the room's north wall.
85. `spawn?def=Flora_TreeMaple&at=16.5,5.3&n=1&scatter=0`: the maple's trunk and crown draw over the south wall.
86. `camera&x=18&y=3&zoom=3`: the room and step 81's wall are whole in the frame.
87. `what=walls`: two graphs, `strips` 4 and 1, `stripsDrawn` 5, `chunksDrawn` 2.
88. `control?action=exit`.
