# Scenario 20: Drawing tools

**Status:** ready  
**Last verified:** 2026-12-26, a RelWithDebInfo build by injected input: steps 1 to 32, 36 to 88 and 93 to 321 (33 to 35 and 89 to 92 are person-only; the walls of steps 195 to 275 finished by the dev verb). 2026-12-25, a later build on the round planet: step 84 now passes (five 1 m steps at different spots of two foundations placed, a 0.7 m step refused "edges too close"). Earlier that day, on the round planet, a RelWithDebInfo build by injected input: steps 1, 11, 19 to 32, 36 to 88, 93 to 135, 136 to 313 (walls in steps 169 to 275 were finished by the dev verb rather than by running time). Step 84 fails on this build: a 1 m step left exactly at the clearance is refused "edges too close" in some games. Steps 33 to 35 and 89 to 92 are person-only and were not run. Earlier: 2026-11-30, a Debug build by injected input, in one fresh Quick Start game from step 1: steps 1 to 32 and 36 to 56 and the expected state, every helper on by default before the setup's Basic. Steps 12 and 13's strip and key guide were read from the screen, since the ui tree also lists the hidden picker. Steps 51 to 53 were rerun in a fresh game after step 51 moved to x = 28. Steps 33 to 35 are person-only and were not run. Steps 15 to 18, rewritten for Modify, were run in sequence on 2026-12-03, and steps 57 to 88, added for Modify, the same day by injected input in a Debug build, in a fresh Quick Start game with reveal on rather than after step 56; steps 89 to 92 are person-only. Steps 93 to 120, added for the blueprint cut, were run on 2026-12-04 by injected input in a Debug build, in a fresh Quick Start game with BUILT_ID made by the dev verb. Steps 121 to 126, added for closing a room on a rotated foundation, were run on 2026-12-11 by injected input in a Debug build, on their own in a fresh Quick Start game with every helper on and reveal on. Step 127 was run the same day by injected input in a Debug build, in a fresh Quick Start game whose other foundations were 40 m or more away. Step 128 was run the same day by injected input in a Debug build, every helper on and reveal on, on copies of ROOM and of step 127's rectangle with their neighbours, at zoom 20 and 12: all 75 hovers of each of the four sweeps valid. Steps 129 to 134, added for walls joining on rounded ends, were run the same day by injected input in a Debug build, in a fresh Quick Start game with every helper on and reveal on, and step 135 in another; both were rerun the same day after the junction angle began allowing for rounding. Steps 136 to 275 were run on 2026-12-13 by injected input through the dev server in a Debug build of 8793ffd6, with the default drawing settings (every helper on) and the coordinates shifted to free ground. Steps 299 and 300, added for walls with no room for their joins, were run on 2026-12-22 by injected input in a RelWithDebInfo build, every helper on, and so was step 301 (the door tool's reason).

Verifies what scenarios 03 and 04 leave out of the drawing tools: the Rectangle tool's quieter edge cases, Freeform with every helper off, each Drawing Setting no other scenario turns on, the three Drawing Settings presets, the key guide's rows for the opening tool, Modify, and the helper legend, and Modify on a blueprint and a built foundation.

---

## Preconditions

A fresh launch of world-sim with no game started, with `--no-settings` (see Setup): a launch without it starts from whatever Drawing Settings were saved, not the defaults. The scenario relies on the defaults, which are every helper on (Angle steps, Guides from the shape, Align to existing buildings, Guides from north and south, Crossings, Common lengths, Guide distances, Angle readout), Round lengths on, Show key guide while drawing on, and the Rectangle tool opening from Build > Foundation. The steps change them from the pause menu, which keeps the game running. No colonist or item is needed.

---

## Setup

Launch without `--scene=game`, so the splash and main menu show:

```
build\apps\world-sim\RelWithDebInfo\world-sim.exe --http-port <PORT> --background --no-settings
```

Pick Enter Expedition, then Quick Start. The menus' controls have ids in `/api/ui/tree`: `btn_enter_expedition` on the splash, `menu_quick_start` on the main menu, `top_bar_menu` in the game, `pause_menu_settings`, `pause_menu_resume` and `pause_menu_main_menu` in the pause menu, and in Settings `settings_back`, the presets `drawing_preset_basic`, `drawing_preset_freeform` and `drawing_preset_helpers`, a switch per `drawing_<name>_toggle` (`drawing_align_existing_toggle`, `drawing_round_lengths_toggle`, `drawing_guides_from_north_and_south_toggle` and the rest, each reading its state as `value`). A switch's row spans the width, so click the switch at the row's left. The settings list scrolls on a short window: to reach a row below its bottom, move the pointer onto the list and scroll (`ev=move,x,y`, then `ev=scroll,x,y,-10`). Poll `?what=colonists` until it answers 200, then centre the camera and read it:

```
curl.exe "http://127.0.0.1:<PORT>/api/control?action=camera&x=40&y=10&zoom=3"
curl.exe "http://127.0.0.1:<PORT>/api/state?what=camera"
```

Every helper starts on; the steps up to 44 assume them off. Open the top bar's Menu, then Settings, pick Basic (`settings` reads every helper false), then Back and Resume.

In every fresh game from step 137 on, also collapse the key guide, which covers points the steps click, and give each colonist who is to build an axe: a fresh one has none, and a site under a tree waits at "Clearing site" for it. With a drawing tool picked, press `?` (`char,63`) if `keyGuide.collapsed` is false; and `/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=hands&at=<his spot>`.

Every point below is a world point (x, y in meters) on dry ground: up to step 120 east of the river, and from step 121 on north of it (steps 285 to 288 south of the creek). On the round planet a point can read back 1 or 2 mm off, and an area 0.01 m² off. Convert it to the pixel `/api/input` takes with the formulas in [the camera view](../README.md#the-camera-view), and read `?what=drawing` after each step. Compare readbacks as numbers (the view prints three decimals: 36 reads 36.000). A tool's click lands on its snap, so a point with a fraction in it reads back to the nearest millimeter, or rounded where a step says so.

---

## Steps

1. Pick Build, then Foundation, and move to (40, 10) (the menu pick leaves the pointer over the river): `tool` is `rectangle`, `status.hint` is "Click or drag from a corner".
2. Click (40, 10), then press Backspace: `rectangle.firstCorner` is null and `points` is empty.
3. Click (40, 10), then right-click open ground, say (44, 12): the same.
4. Click (40, 10), then click (44, 10), level with it: no rectangle, the first corner waits, no toast, nothing red (`rectangle.corners` empty, `rectangle.firstCorner` still (40, 10)).
5. Click (40, 13), level with the corner the other way: the same.
6. Press Esc: `rectangle.firstCorner` is null and `tool` is still `rectangle`.
7. Pick Freeform in the strip's picker: `tool` is `freeform`, `status.hint` is "Ready".
8. Click (40, 10), then move to (45.37, 10.31): `lengthIncrementMeters` is 0.500 at the default zoom, `snap.lengthSnap` is `Rounded` and `snap.segmentLengthMeters` is 5.500. Zoom in to 6 (`control?action=camera&x=40&y=10&zoom=6`) and move there again: `lengthIncrementMeters` is 0.100 and `snap.segmentLengthMeters` 5.400; zoom back to 3.
9. Click there, then press Backspace: `points` has two points, then one.
10. Click (46, 12) and (44, 15): `status.pointCount` is 3, and the points, the edges, and the faint fill are light blue, not green. Press Esc: `status.pointCount` is 0 with `tool` still `freeform`. Press Esc again: `tool` is `none`.
11. Pick Build, then Foundation (Freeform opens again). Click (40, 10), (46, 10) and (43, 14), then move to (40.2, 10.2): `snap.closesShape` is true and `status.hint` is "Click origin to close". Click: `?what=construction` lists only that one foundation, with `"area":12`.
12. Pick Build, then Wall: the strip shows the material and thickness cards and no Rectangle or Freeform cards.
13. Pick Build, then Door, and move the pointer to (45, 12): the strip reads "Opening: Door" with no Rectangle or Freeform cards, the key guide lists two rows, "Click a wall" and "Esc / Right-click", and `status.hint` is "no wall in range", with nothing beside the pointer. Pick Window: the same with "Opening: Window".
14. Move the pointer out of the window (`ev=move,-5,-5`, raw window pixels, not a world point): `followingPointer` is false and `status.hint` is "Hover a wall". Move back over the ground: "no wall in range". Press Esc: `tool` is `none`.
15. Click the foundation at (43, 11), and again if a tree on the spot takes the first click: its panel shows Modify and Cancel.
    - Pick Modify: `tool` is `modify`, `modify.target` is the foundation's id and `modify.subtract` false.
    - `status.hint` is "Start on the foundation's edge" and the foundation's outline is highlighted.
    - The strip reads "Modify foundation (wood)" with the Add and Subtract cards, Add picked, and no Rectangle, Freeform, or material cards.
    - The key guide lists six rows: "Click the edge, points outside, the edge again: Add", "Ctrl: Hold to subtract (points inside)", "Backspace: Undo a point", "Esc / Right-click: Cancel the edit", "Esc again: Stop modifying" and "Alt: Hold to turn snapping off".
16. Move the pointer out of the window and back: `followingPointer` is false with `pointer` null, then true.
17. Click (43, 10), on the foundation's north edge, and leave the pointer on it: no red reason beside the cursor, `status.hint` is "Ctrl to subtract" and `verdict.proposed` is false. Press Backspace.
18. Press `?` (inject `char,63`): `keyGuide.collapsed` is true and the guide is a "Keys ?" chip. Press Esc once: `tool` is `none`.
19. Open the top bar's Menu, then pick Settings: the Settings screen replaces the game view, with the Drawing Settings section on it, and the game clock stays stopped.
20. Switch Align to existing buildings on and Round lengths off: the two switches read on and off.
21. Pick Back, then the pause menu's Main Menu, then Quick Start: a new game shows without step 11's foundation, and `settings.roundLengths` is false and `settings.foundationMode` is `Freeform`.
22. Centre the camera again, then make a triangle with a slanting edge as a built foundation (`curl.exe "http://127.0.0.1:<PORT>/api/dev/foundation?pts=30,6;36,6;33,10&material=Wood&built=1"`, quoted so the shell leaves the `;` alone): `?what=construction` lists it `Built`.
23. Pick Build, then Foundation (Freeform opens, the tool picked in step 7), then Rectangle in the strip's picker, and move to (46.37, 8.21): `snap.kind` is `None` and `snap.point` is (46.37, 8.21), where the pointer is. Click, then move to (50.81, 12.43): `snap.kind` is `None` (Round lengths is off) and `rectangle.sizeLabel` reads about 4.44 m x 4.22 m (the click lands on a pixel, 0.04 m at this zoom, so the digits after the first decimal can differ; the label prints to the millimetre). Press Esc.
24. Pick Freeform and click (40, 12), then move to (46.37, 12.31): `snap.lengthSnap` is `None` and `snap.segmentLengthMeters` is not a multiple of 0.1.
25. Move to (41.5, 10), on the line from the point parallel to the triangle's slanting edge: `snap.guides[0].source` is `NearbyStructure` and its `relation` is `Parallel`; a guide line shows. Press Esc twice: `tool` is `none`.
26. Open the top bar's Menu, then pick Settings: the Settings screen replaces the game view again, with the Drawing Settings section on it.
27. Switch Align to existing buildings off, and Guides from north and south, Crossings, Common lengths, Guide distances and Angle readout on: each reads as set. Leave Round lengths off (step 29's exact 6.500 needs it).
28. Pick Back, then Main Menu, then Quick Start: a new game shows, and `settings.guidesFromNorthAndSouth` is true and `settings.roundLengths` is still false.
29. Centre the camera again, then pick Build, Foundation (Freeform opens, step 24's pick). Click (36, 8), then move to (36.1, 14.5): `snap.guides[0].source` is `NorthAndSouth` and its `distanceFromNodeMeters` is 6.500, and a number reading `6.50 m` sits on the guide.
30. Click (42, 12), then move to (36.1, 12.1): `snap.kind` is `GuideCrossing` and `snap.point` is (36, 12), and a dot marks the crossing with both guides drawn.
31. Look at the key guide: under the six Freeform rows it lists "Lined up with something", "A square corner", "Two guides cross", "= and ticks: same length as an edge already built" and "Arc and degrees: the corner's angle", each with its mark, then the "? or H hides this" line.
32. Press Esc twice, then pick Build, Foundation, and Rectangle in the picker: the key guide lists the four Rectangle rows and none of those five lines. Press Esc: `tool` is `none`.
33. Person only: pick Build, Foundation, then Freeform, click a point, hold Alt and move the pointer: the point goes where the pointer is, with no guide and no rounding.
34. Person only: make a built foundation (`/api/dev/foundation?pts=52,6;56,6;56,9;52,9&material=Wood&built=1`), pick Rectangle in the picker, hold Alt and move the pointer within 0.3 m of its corner (52, 6): the corner lands on the raw pointer, not the foundation's corner, and no ring shows.
35. Person only: pick Wall, hold Ctrl and click the near edge of a foundation: a wall is queued along the whole edge. Then press Esc until the tool closes.
36. Press Esc until `tool` is `none`. Turn reveal on (`/api/dev/reveal?on=1`), make a built foundation on clear ground (`/api/dev/foundation?pts=25,8;38,8;38,18;25,18&material=Wood&built=1`) and read its id from `?what=construction` (`foundations[0].id`, FOUND_ID), then a wall blueprint on it (`/api/dev/walls?pts=26,10;36,10&material=Wood&thickness=Standard&host=<FOUND_ID>&built=0&close=0`): `?what=construction` lists the wall `Blueprint`. Note its `id` (WALL_ID) and `entity` (WALL_ENTITY).
37. Pick Build, then Door, and move the pointer onto the wall at (30, 10) (send two moves, the first only wakes the pointer): `status.hint` is "Click a wall to place", `opening.snap.wall` is WALL_ID, and the door ghost shows on the blueprint wall.
38. Click: a "Door blueprint" toast shows, `?what=construction` lists one opening `Blueprint` on that wall (note its `entity`, DOOR_ENTITY), and the wall's ghost band has a gap at the door.
39. Pick Build, then Window, and click the wall 3 m along from the door toward larger x: a second opening, `Window` (note its `x`, WINDOW_X, and its `entity`, WINDOW_ENTITY), `Blueprint` on the same wall. `/api/ui/lint` reads `"count":0`.
40. Press Esc once (a second would open the pause menu): `tool` is `none`. Complete the wall (`/api/dev/complete?id=<WALL_ENTITY>`): the wall reads `Built`, both openings stay `Blueprint`, and the gaps in the wall stay.
41. Complete the openings (`/api/dev/complete?id=<DOOR_ENTITY>`, then `<WINDOW_ENTITY>`): both read `Built`, and the door and window draw in their gaps.
42. Pick Build, then Wall and move the pointer twice (the first move only wakes it, as in step 37) to (DOOR_X, 14), 4 m south of the wall on the same foundation, where DOOR_X is the door's `x` in `?what=construction`. Click: `status.pointCount` is 1. Move to the door's centre (DOOR_X, 10): `verdict.valid` is false and `status.message` reads "an opening is in the way". Click: `status.pointCount` stays 1, no wall is added, and a toast reads "Invalid point: an opening is in the way".
43. Move the pointer to the midpoint between the door and the window on the wall, (MID, 10) with MID halfway between DOOR_X and WINDOW_X (about 1 m clear of each one's edge): `verdict.valid` is true. Click, then press Enter: `?what=construction` lists the new wall from (DOOR_X, 14) to there, the host wall in two pieces, and the door on the first piece at the same `x`. Press Esc until `tool` is `none`.
44. Pick Build, then Wall and move the pointer twice to the door's centre (DOOR_X, 10): `status.message` reads "an opening is in the way". Click: `status.pointCount` stays 0 and the same toast shows. Press Esc until `tool` is `none`.
45. Open the top bar's Menu, then Settings: under "// DRAWING SETTINGS" three buttons sit in a row, Basic, Freeform and Freeform with helpers, with a line under them. Pick Freeform with helpers: the eight helper switches (Angle steps to Angle readout) and Round lengths read on, Show key guide is as it was, and no button stays highlighted.
46. Pick Freeform: the eight helper switches read off, Round lengths on, and Show key guide as before.
47. Pick Basic: the switches read as after step 46. Pick Freeform again, Back, then Resume: `settings.foundationMode` is `Freeform`, the eight helpers false and `settings.roundLengths` true. Pick Build, then Foundation: `tool` is `freeform`.
48. With that tool on and nothing placed, open the Menu, then Settings, pick Basic, then Back: `tool` is `rectangle` and `settings.foundationMode` is `Rectangle`. Pick Resume, press Esc, then pick Build, Foundation: `tool` is `rectangle`. Pick Freeform in the strip's picker: `settings.foundationMode` is `Freeform`.
49. Click (40, 10) and (46, 10): `status.pointCount` is 2. Open the Menu, then Settings, pick Basic, Back, then Resume: `tool` is still `freeform` with `status.pointCount` 2, and `settings.foundationMode` is `Rectangle`. Press Esc: `status.pointCount` is 0 and `tool` is `rectangle`, the preset's, now that the shape has ended. Press Esc again, then pick Build, Foundation: `tool` is `rectangle`. Press Esc until `tool` is `none`.
50. Open the Menu, then Settings, pick Freeform with helpers, Back, then Resume. Pick Build, Foundation (Freeform opens, the preset's tool), click (40, 10) and (46, 10), then move to (49.1, 6.9): `snap.kind` is `Angle`, with an `AngleStep` guide from (46, 10), and `snap.segmentLengthMeters` is 4.500 (the 0.5 m step at the default zoom). Press Esc until `tool` is `none`.
51. Pick Build, then Wall, collapse the key guide (`?`, `char,63`), which covers these points, and click (26, 15.5), (34, 15.5) and (34, 17) on step 36's foundation, south of step 43's walls and clear of the guide through its end at x = MID, then move the pointer to (28, 17) and right-click there: `tool` is `none`, and `?what=construction` lists two new wall blueprints, (26, 15.5) to (34, 15.5) and (34, 15.5) to (34, 17), and none to (28, 17).
52. Pick Build, then Wall, click (26, 17), move to (30, 17) and right-click: `tool` is `none` and no wall is added.
53. Pick Build, then Wall, and right-click open ground: `tool` is `none`.
54. Pick Build, then Foundation (Freeform opens), then Rectangle in the strip's picker, and move to (36.37, 22.21): `snap.kind` is `None` and `snap.point` is (36.37, 22.21), where the pointer is. Click, then move to (40.41, 25.24): `snap.kind` is `Rounded`, `snap.point` is (40.37, 25.21), and `rectangle.sizeLabel` is "4 m x 3 m". Press Esc: `rectangle.firstCorner` is null.
55. Move to (38.2, 18.25), 0.3 m from the corner (38, 18) of step 36's foundation: `snap.kind` is `Vertex` and `snap.point` is (38, 18), and an amber ring marks it. Move to (38.15, 14.43), beside its east edge: `snap.kind` is `Edge` and `snap.point` is (38, 14.43), and a cyan ring marks it.
56. Click (36.37, 22.21), then move to (38.2, 18.25): `snap.kind` is `Vertex` and `snap.point` is (38, 18). Move to (38.15, 14.43): `snap.kind` is `Edge` and `snap.point` is (38, 14.43), on the edge and not rounded from the first corner. Press Esc twice: `tool` is `none`.
57. Make a foundation blueprint (`/api/dev/foundation?pts=60,5;68,5;68,11;60,11&material=Wood`): `?what=construction` lists it with `"area":48`. Note its id, BLUE_ID.
58. Click it at (64, 8), and again if a tree takes the first click: its panel shows.
59. Pick Modify: `tool` is `modify` with `modify.target` BLUE_ID, and `/api/ui/lint` reads `"count":0`.
60. Move to (64, 3), off the foundation: `verdict.valid` is false, and "start on the foundation's edge" shows beside the pointer and in the strip (`status.hint`).
61. Click there: `status.pointCount` stays 0 and a toast reads "Can't modify foundation: start on the foundation's edge".
62. Click (68, 6), on the east edge: `status.pointCount` is 1 and `status.hint` reads "Ctrl to subtract".
63. Click (71, 6), then (71, 10): `status.pointCount` is 3.
64. Move to (68, 10): `snap.closesShape` is true, `verdict.valid` true, `status.areaSquareMeters` 60.000 and `status.areaDeltaSquareMeters` 12.000, and the piece shows faintly filled and outlined in blueprint blue.
65. Click: a toast reads "Foundation reshaped: area added", BLUE_ID reads `"area":60`, `tool` is still `modify` and `status.pointCount` 0.
66. Pick the strip's Subtract card (`config_strip_modify_Subtract`): `modify.subtract` and `status.subtractToggle` read true.
67. Click (60, 7), on the west edge, then (62, 7).
68. Move to (62, 5), on the north edge: the chain, its points, and the piece show in the subtract colour, `status.areaSquareMeters` is 56.000 and `status.areaDeltaSquareMeters` -4.000.
69. Click: a toast reads "Foundation reshaped: area removed" and BLUE_ID reads `"area":56`.
70. Click (64, 11), on the south edge, then (64, 14) and (66, 14).
71. Move to (66, 11): `verdict.valid` is false and the reason beside the pointer reads "must attach to the foundation from inside".
72. Click: the same words toast and `status.pointCount` stays 3.
73. Press Esc: `status.pointCount` is 0.
74. Pick the Add card: `modify.subtract` reads false.
75. Click (64, 11), (64, 14) and (66, 14), then move to (64, 11), the first point: there is no halo, `verdict.valid` is false and the reason reads "must attach to the foundation at two points".
76. Click: `status.pointCount` stays 3 and BLUE_ID still reads `"area":56`. Press Esc.
77. Click (64, 11) and (64, 13), then move to (62, 9), inside: `verdict.valid` is false and `status.hint` reads "crosses the foundation's edge". Press Esc.
    - Still on Add, click (64, 11), on the south edge, then (64, 9), inside, and move to (60, 9), on the west edge: `verdict.valid` is false, and "hold Ctrl to cut" shows beside the pointer and in the strip (`status.hint`).
    - Click: a toast reads "Can't modify foundation: hold Ctrl to cut", `status.pointCount` stays 2 and BLUE_ID still reads `"area":56`. Press Esc.
78. Click (64, 5) on the north edge, then (64, 2), (57, 2), (57, 14), (74, 14), (74, 2) and (65, 2), round the whole foundation, then move to (65, 5): the reason reads "must attach to the foundation at two points" (the addition would wrap around the foundation). Press Esc.
79. Zoom in (`control?action=camera&x=68&y=11&zoom=8`), where the corner catch alone is 0.25 m, and read `?what=camera` until `zoom` reads 8.000 and `center` (68, 11), since the pixel for the next move comes from it. Move to (68, 10.7), on the east edge 0.3 m from the corner (68, 11): `snap.point` is (68, 11), the corner. Zoom back (`control?action=camera&x=64&y=11&zoom=3`).
80. Pick the Subtract card, then click (66, 5) on the north edge, (66, 8), then (66, 11) on the south edge, a cut straight across through a middle point: a toast reads "Foundation reshaped: area removed", and BLUE_ID's `corners` hold (66, 5) and (66, 11) but not (66, 8).
81. Press Esc: `tool` is `none` and the panel still shows the foundation.
82. Make a built foundation (`/api/dev/foundation?pts=60,15;66,15;66,21;60,21&material=Wood&built=1`), note its id, BUILT_ID, and its `corners` (four).
83. Click it at (63, 18) and pick Modify.
84. Click (66, 16), (69, 16) and (69, 20), then (66, 20): a toast reads "Extension placed", `?what=construction` lists a new foundation blueprint with `"area":12` that merges into BUILT_ID, and BUILT_ID's `corners` are still its four.
85. Press Esc, click the extension at (67.5, 18) and pick Cancel: the extension goes, and BUILT_ID's `corners` are still its four.
86. Click BUILT_ID at (63, 18), pick Modify, and draw the extension of step 84 again: "Extension placed". Complete it (`/api/dev/complete?id=<its entity>`): `?what=construction` no longer lists it, and BUILT_ID reads `"area":48` with eight corners.
87. Pick the Subtract card and move to (63, 15), on BUILT_ID's north edge: `verdict.valid` is true, a cut on a built floor starts there ([scenario 30](./30-cut-a-built-foundation.md) carries it through).
88. Press Esc until `tool` is `none`.
89. Person only: select BLUE_ID, pick Modify, hold Ctrl, and click (60, 9) on the west edge and (62, 9).
90. Person only: still holding Ctrl, move to (62, 11) on the south edge: the chain and the piece show in the subtract colour.
91. Person only: release Ctrl with the mouse still: they turn blueprint blue and the reason reads "hold Ctrl to cut". Click: the same words toast and nothing is cut.
92. Person only: hold Ctrl again and click: "Foundation reshaped: area removed". Press Esc twice.
93. Make a foundation blueprint (`/api/dev/foundation?pts=40,50;48,50;48,58;40,58&material=Wood`): it reads `"area":64`. Note its id, CUT_ID.
94. Draw a wall blueprint on it (`/api/dev/walls?material=Wood&thickness=Standard&host=CUT_ID&built=0&pts=45,51;47,51`): `?what=construction` lists it as `Blueprint`.
95. Draw a second the same way with `pts=45,54.05;47.5,54.05`, across where the cut will run.
96. Draw a third the same way with `pts=41,56;44,56`, where the cut will not reach.
97. Put a door on the second (`/api/dev/opening?pt=46.25,54.05&type=Door&built=0`): `?what=construction` lists it as `Blueprint`.
98. Supply every site (`/api/dev/give?material=Wood&n=5000&where=site`): CUT_ID reads `"required":{"Wood":128}`, `"delivered":{"Wood":128}` and `"workTotal":34560`, and each wall and the door holds its `required` too.
99. Stop time (`/api/dev/time?speed=0`) and click CUT_ID at (46, 57), clear of its trees: its panel reads "Materials: 128/128 Wood".
100. Pick Modify, then the Subtract card.
101. Click (44, 50) on the north edge, then (44, 54).
102. Move to (48, 54), on the east edge: `status.hint` reads "Cancels 2 wall blueprints, 1 door", `status.areaDeltaSquareMeters` is -16.000, the strip shows the same words in amber, and `/api/ui/lint` reads `"count":0`.
103. Click: a toast reads "Foundation reshaped: area removed", CUT_ID reads `"area":48`, the walls at y 51 and y 54.05 and the door are gone from `?what=construction`, and the wall at y 56 is still there.
104. CUT_ID reads `"required":{"Wood":96}`, `"delivered":{"Wood":96}` and `"workTotal":25920`, its phase is unchanged, and its panel reads "Materials: 96/96 Wood".
105. Run a second (`time?speed=1`, then `speed=0`): wood piles lie on the ground the cut took, between x 44 and 48 and between y 50 and 54 (the 32 the smaller floor no longer needs, and what the walls and the door held), and none on what is left of CUT_ID but the cut wall's and its door's own, at (46.25, 54.05), marked `carry_off`.
106. Pick the Add card and move to (48, 56), on the east edge: `status.hint` reads "materials already delivered", and a click there places no point.
107. Set Interface size to 70% (Menu, Settings, 70%, Back, Resume).
108. Pick the Subtract card, then click (40, 55) on the west edge and (42, 55).
109. Move to (42, 58), on the south edge: `status.hint` reads "Cancels 1 wall blueprint" and `/api/ui/lint` reads `"count":0`.
110. Click: CUT_ID reads `"area":42` and `"required":{"Wood":84}`, and `?what=construction` lists no walls and no openings.
111. Set Interface size back to 100% and press Esc until `tool` is `none`.
112. Make a foundation blueprint (`/api/dev/foundation?pts=55,62;61,62;61,68;55,68&material=Wood`), note its id, PANEL_ID, and a wall blueprint on it (step 94's `walls` verb with `host=PANEL_ID&pts=59,63;60.5,63`).
113. Click the wall at (59.75, 63): its panel shows.
114. Cut its ground away (`/api/dev/foundation-modify?id=PANEL_ID&pts=58,62;58,64.5;61,64.5&subtract=1`): the wall is gone from `?what=construction` and its panel closes.
115. Click BUILT_ID at (63, 18), pick Modify and the Subtract card, and move to (63, 15): `verdict.valid` is true. Press Esc until `tool` is `none`.
116. Make a 4 m by 4 m foundation blueprint on open ground near the colonist (`/api/dev/ground?pts=` reads `buildable` true at its corners), give the colonist an axe (`give?material=AxePrimitive&n=1&where=colonist&slot=hands&at=<his spot>`, or a tree on the site keeps it at "Clearing site"), note its id, WORK_ID, and supply it (step 98's `give`): it reads `"workTotal":8640`.
117. Run time (`/api/dev/time?speed=3`) until WORK_ID reads `UnderConstruction` and its `workDone` is between 20% and 80% of `workTotal`, then stop it (`speed=0`). Note `workDone`.
118. Select WORK_ID, pick Modify and the Subtract card, and click the middle of its north edge, its centre, then the middle of its east edge: a toast reads "Foundation reshaped: area removed".
119. WORK_ID reads `"area":12`, `"workTotal":6480`, `workDone` three quarters of step 117's (the same fraction of the total), and `UnderConstruction`.
120. Press Esc until `tool` is `none`, run time (`speed=3`) until WORK_ID reads `Built`: it is built at `"area":12`.
121. Make a rotated foundation, ROOM: `/api/dev/foundation?pts=-38.221,-43.561;-35.921,-47.545;-30.508,-44.42;-32.808,-40.436&material=Wood`.
122. Make its neighbour, `/api/dev/foundation?pts=-21.342,-47.545;-21.342,-52.145;-18.242,-52.145;-12.542,-47.545;-16.122,-43.109&material=Wood`, note its id, NEXT_ID, and wall it: `/api/dev/walls?pts=-18.278,-52.043;-12.685,-47.53;-16.136,-43.254;-21.24,-47.592;-21.24,-52.043&material=Wood&thickness=Standard&host=<NEXT_ID>&built=0&close=1`. Its west wall is 4.451 m, a little longer than the 4.397 m between ROOM's inset corners along its short edge.
123. Centre the camera on (-34.5, -39) at zoom 3.
124. Pick Build, then Wall, and click (-35.95, -47.5) then (-30.55, -44.45): the points are the inset corners (-35.884, -47.406) and (-30.647, -44.383).
125. Move to (-32.974, -40.896), inside ROOM 0.35 m from its south inset corner: `snap.kind` is "Vertex" at the inset corner (-32.845, -40.575), `lengthSnap` is "None", and `segmentLengthMeters` reads 4.396 or 4.397, not 4.451. Click, then press Enter.
126. Click (-35.95, -47.5) and (-38.18, -43.6), which lands on (-38.082, -43.598), then move to (-32.9, -40.5): `snap.kind` is "WallEndpoint" at the inset corner (-32.845, -40.575), the end of step 125's wall, and `verdict.valid` is true. Click, then press Enter: `?what=construction` lists four walls on ROOM, meeting at its four inset corners.
127. In a fresh game, do steps 121 and 122, add `/api/dev/foundation?pts=-36,-38;-32.491,-36.079;-33.932,-33.448;-37.441,-35.369&material=Wood`, pick Wall at zoom 20 (centre the camera on each point before moving to it), and click (-35.884, -47.406) and (-30.734, -44.433), 10 cm short of the next inset corner, which lands on (-30.774, -44.456). Move to (-32.798, -40.663), 10 cm short of the south inset corner: the snap point is that corner, (-32.845, -40.575), with `lengthSnap` "None" (a rounded 4.3 m would stop 0.097 m short, where a wall along the next edge would overlap it). Click (-37.995, -43.548), then the first point: four walls commit.
128. In a fresh game, do steps 121 and 122, pick Wall at zoom 20, click (-38.082, -43.598), (-35.884, -47.406), and (-30.647, -44.383), press Enter, then click (-38.082, -43.598) and (-32.845, -40.575). Move anywhere within 14 cm of (-30.647, -44.383) along the line from (-32.845, -40.575), up to 3 cm either side of it: `snap.kind` is "WallEndpoint" at the corner itself and `verdict.valid` is true. Do the same at zoom 12.
129. In a fresh game, do step 121, pick Wall at zoom 12 centred on (-34.5, -44), and click ROOM's inset corners (-35.884, -47.406), (-30.647, -44.383), (-32.845, -40.575), and (-38.082, -43.598), then the first again: a toast reads "Wall placed" with "4 segments (Wood)", and `?what=construction` lists four walls on ROOM.
130. Click (-33.684, -46.136) on the north-east wall and (-35.882, -42.328) on the south-west wall, then press Enter: `verdict.valid` is true at each, a toast reads "Wall placed" with "5 segments (Wood)", and `?what=construction` lists seven walls on ROOM: the partition, the two short walls, and each long wall split in two where the partition meets it.
131. Click (-34.6, -45), between the corner and the partition, and move to (-33, -43.9), across the partition: `verdict.valid` is false, and "walls can't cross" shows beside the pointer and in the strip. Press Esc.
132. Click (-35, -46.896) on the north-east wall and move to (-34.3, -46.492), along it: the reason is "walls overlap". Press Esc.
133. Click (-32.882, -45.224), inside ROOM, which a guide moves to (-32.845, -45.275), and move to (-31.433, -44.836) on the north-east wall, a partition meeting it about 15 degrees off its line: `snap.kind` is "WallSegment", `verdict.valid` is false, and the reason is "corner too tight". Press Esc.
134. Press Esc until `tool` is `none`, then click (-32.218, -45.29) on the north-east wall, and again if a tree takes the first click: its panel shows, with a Length. Pick Wall, click (-32.818, -44.251) and (-32.218, -45.29), and press Enter: the partition commits and splits that wall, the panel closes and nothing is selected, and `/api/ui/lint` reads `"count":0`.
135. In a fresh game, do step 121, pick Wall at zoom 12 centred on (-34.5, -44), click (-32.847, -45.652) and (-35.045, -41.845), each a point typed near an inset line that lands on it at (-32.846, -45.652) and (-35.044, -41.845), and press Enter. Then wall ROOM as in step 129: a toast reads "Wall placed" with "6 segments (Wood)", and `?what=construction` lists seven walls on ROOM.
136. In a fresh game, open the Menu, then Settings, pick Basic, then Back and Resume. Make a foundation turned 68 degrees, `/api/dev/foundation?pts=-26,-39;-23.752,-33.437;-27.461,-31.938;-29.709,-37.502&material=Wood`, note its id, ROOM68_ID, and wall it: `/api/dev/walls?pts=-26.056,-38.867;-23.885,-33.493;-27.405,-32.071;-29.576,-37.445&material=Wood&thickness=Standard&host=<ROOM68_ID>&built=0&close=1`. Pick Wall at zoom 3, centred on (-26, -36), click its corner (-26.056, -38.867), where `snap.kind` is "WallEndpoint", and move to (-26.404, -36.392), 2.5 m out at 30 degrees to the long wall: `verdict.valid` is true. Move to (-26.187, -36.371), at 25 degrees: the reason is "corner too tight". Press Esc until `tool` is `none`, then do the same at zoom 12 and at zoom 20.
137. In a fresh game, turn reveal on and make a foundation blueprint, `/api/dev/foundation?pts=-40,-40;-34,-40;-34,-36;-40,-36&material=Wood&built=0`, and note its id, WEST_ID.
138. Make a second sharing WEST's east edge, `/api/dev/foundation?pts=-34,-40;-29,-40;-29,-36;-34,-36&material=Wood&built=0`, and note its id, EAST_ID.
139. Pick Wall (Standard) at zoom 12 and click (-34.1, -39.9), 0.1 m (about 10 px at zoom 12) inside WEST at the shared corner: `status.pointCount` is 1, `wall.hostFoundation` is WEST_ID, and the point sits at (-34.102, -39.898).
140. Move to (-29, -40), EAST's far corner: `wall.hostFoundation` reads EAST_ID and the first point has hopped across the shared edge to (-33.898, -39.898).
141. Click (-29, -40): `status.pointCount` is 2 and `wall.hostFoundation` stays EAST_ID.
142. Click (-29, -36): `status.pointCount` is 3.
143. Click (-34, -36): `status.pointCount` is 4.
144. Click (-34.1, -39.9): a toast reads "Wall placed" with "4 segments (Wood)".
145. Look at EAST: four wall blueprints stand inside its outline, the west one just east of the shared edge, and none on WEST.
146. Click (-40, -40), WEST's far corner: `status.pointCount` is 1 and `wall.hostFoundation` is WEST_ID.
147. Click (-40, -36): `status.pointCount` is 2.
148. Move to (-34, -36), the corner WEST shares with EAST: the point sits at (-34.102, -36.102), on WEST's side, and `verdict.valid` is true, its end closing against EAST's walls across the seam.
149. Click (-34, -36): `status.pointCount` is 3.
150. Click (-34, -40): `status.pointCount` is 4.
151. Click (-40, -40): a toast reads "Wall placed" with "4 segments (Wood)".
152. Look at the shared edge: the four new wall blueprints stand inside WEST's outline, its east wall just west of the edge, back to back with EAST's west wall with a hairline between them. Once built, they are one wall (step 258).
153. In a fresh game, turn reveal on and make WEST as in step 137, with `built=1`.
154. Make a built foundation touching WEST at one corner only, `/api/dev/foundation?pts=-46,-44;-40,-44;-40,-40;-46,-40&material=Wood&built=1`, and note its id, NORTHWEST_ID.
155. Pick Wall (Standard) at zoom 12 and click (-39.9, -39.9), 0.1 m inside WEST at the shared corner: `status.pointCount` is 1.
156. Click (-46, -40): `wall.hostFoundation` is NORTHWEST_ID and the first point has hopped to (-40.102, -40.102).
157. Click (-46, -44): `status.pointCount` is 3.
158. Click (-40, -44): `status.pointCount` is 4.
159. Click (-39.9, -39.9): a toast reads "Wall placed" with "4 segments (Wood)".
160. Look at NORTHWEST: four wall blueprints stand inside its outline, and none on WEST.
161. Click (-39.9, -39.9) again: `wall.hostFoundation` is WEST_ID and the point sits at (-39.898, -39.898), WEST's inset corner at the shared point.
162. Click (-34, -40): `status.pointCount` is 2.
163. Click (-34, -36): `status.pointCount` is 3.
164. Click (-40, -36): `status.pointCount` is 4.
165. Click (-39.9, -39.9): a toast reads "Wall placed" with "4 segments (Wood)", and no click was refused.
166. Press Esc until `tool` is `none`.
167. Supply every site: `/api/dev/give?material=Wood&n=5000&where=site`. No colonist crosses the river to these sites unaided, so teleport one beside them first (`teleport?colonist=<ID>&to=-37,-33`).
168. Run time, `/api/dev/time?speed=3`, until all eight walls read `Built`.
169. Click the Rooms toggle (`rooms_toggle`): two room tints, one on each foundation, each with its room name, and nothing tinted where their corners meet.
170. In a fresh game, turn reveal on and make a 4 m square blueprint, `/api/dev/foundation?pts=-40,-40;-36,-40;-36,-36;-40,-36&material=Wood&built=0`, and note its id, NW_ID.
171. Make NE beside it, `/api/dev/foundation?pts=-36,-40;-32,-40;-32,-36;-36,-36&material=Wood&built=0`, and note its id, NE_ID.
172. Make SW below NW, `/api/dev/foundation?pts=-40,-36;-36,-36;-36,-32;-40,-32&material=Wood&built=0`, and note its id, SW_ID.
173. Make SE, touching NW at (-36, -36) only, `/api/dev/foundation?pts=-36,-36;-32,-36;-32,-32;-36,-32&material=Wood&built=0`, and note its id, SE_ID.
174. Pick Wall (Standard) at zoom 12 and click (-35.9, -35.9), 0.1 m inside SE at the middle corner: `wall.hostFoundation` is SE_ID.
175. Click (-32, -36): `status.pointCount` is 2.
176. Click (-32, -32): `status.pointCount` is 3.
177. Click (-36, -32): `status.pointCount` is 4.
178. Click (-35.9, -35.9): a toast reads "Wall placed" with "4 segments (Wood)".
179. Pick Wall (Standard) and click (-36.1, -36.1), 0.1 m inside NW at the middle corner: `wall.hostFoundation` is NW_ID.
180. Click (-40, -36): `status.pointCount` is 2.
181. Click (-40, -40): `status.pointCount` is 3.
182. Click (-36, -40): `status.pointCount` is 4.
183. Click (-36.1, -36.1): a toast reads "Wall placed" with "4 segments (Wood)", and no click was refused.
184. Pick Wall (Standard) and click (-35.9, -36.1), 0.1 m inside NE at the middle corner: `wall.hostFoundation` is NE_ID.
185. Click (-36, -40): `status.pointCount` is 2.
186. Click (-32, -40): `status.pointCount` is 3.
187. Click (-32, -36): `status.pointCount` is 4.
188. Click (-35.9, -36.1): a toast reads "Wall placed" with "4 segments (Wood)", and no click was refused.
189. Pick Wall (Standard) and click (-36.1, -35.9), 0.1 m inside SW at the middle corner: `wall.hostFoundation` is SW_ID.
190. Click (-36, -32): `status.pointCount` is 2.
191. Click (-40, -32): `status.pointCount` is 3.
192. Click (-40, -36): `status.pointCount` is 4.
193. Click (-36.1, -35.9): a toast reads "Wall placed" with "4 segments (Wood)", and no click was refused.
194. Press Esc until `tool` is `none`.
195. Supply every site: `/api/dev/give?material=Wood&n=5000&where=site`. No colonist crosses the river to these sites unaided, so teleport one beside them first (`teleport?colonist=<ID>&to=-37,-33`).
196. Run time, `/api/dev/time?speed=3`, until `?what=construction` lists one foundation, `"area":64`, and all its walls read `Built`: twelve walls, one between each two rooms.
197. Click the Rooms toggle: four room tints, one in each quarter, each with its room name, and nothing tinted in the walls between them.
198. In a fresh game, turn reveal on and make WEST and EAST as in steps 137 and 138.
199. Pick Wall (Standard) at zoom 12 and click (-34, -40): `status.pointCount` is 1.
200. Click (-40, -40): `status.pointCount` is 2.
201. Click (-40, -36): `status.pointCount` is 3.
202. Click (-34, -36): `status.pointCount` is 4.
203. Press Enter: a toast reads "Wall placed" with "3 segments (Wood)", hosted on WEST_ID.
204. Click (-34, -40): `status.pointCount` is 1.
205. Click (-29, -40): `wall.hostFoundation` is EAST_ID and the first point sits at (-33.898, -39.898).
206. Click (-29, -36): `status.pointCount` is 3.
207. Move to (-34, -36): the point sits at (-33.898, -36.102), 0.204 m from the end of WEST's south wall, and `verdict.valid` is true.
208. Click (-34, -36): `status.pointCount` is 4.
209. Press Enter: a toast reads "Wall placed" with "3 segments (Wood)", and no click was refused.
210. Press Esc until `tool` is `none`.
211. Supply every site: `/api/dev/give?material=Wood&n=5000&where=site`. No colonist crosses the river to these sites unaided, so teleport one beside them first (`teleport?colonist=<ID>&to=-37,-33`).
212. Run time, `/api/dev/time?speed=3`, until `?what=construction` lists one foundation and four walls, each `Built`: the walls that ended at the line are joined across it.
213. Click the Rooms toggle: one room tint covers the whole foundation, with one room name on it.
214. In a fresh game, turn reveal on and make WEST and EAST as in steps 137 and 138.
215. Pick Wall (Light) at zoom 12 and click (-34, -40): `status.pointCount` is 1.
216. Click (-40, -40): `status.pointCount` is 2.
217. Click (-40, -36): `status.pointCount` is 3.
218. Click (-34, -36): `status.pointCount` is 4.
219. Click (-34, -40): a toast reads "Wall placed" with "4 segments (Wood)", hosted on WEST_ID.
220. Pick Wall (Heavy) and click (-34, -40): `status.pointCount` is 1.
221. Click (-29, -40): `status.pointCount` is 2.
222. Click (-29, -36): `status.pointCount` is 3.
223. Click (-34, -36): `status.pointCount` is 4.
224. Press Enter: a toast reads "Wall placed" with "3 segments (Wood)", and no click was refused.
225. Pick Build, then Door, and move to (-34.077, -37) on WEST's east wall, beside where EAST's south wall ends: `verdict.valid` is false, and "opens onto a wall" shows beside the pointer and in the strip.
226. Move to (-34.077, -38), mid-wall: `verdict.valid` is true.
227. Click (-34.077, -38): the door blueprint is placed.
228. Press Esc until `tool` is `none`.
229. Supply every site: `/api/dev/give?material=Wood&n=5000&where=site`. No colonist crosses the river to these sites unaided, so teleport one beside them first (`teleport?colonist=<ID>&to=-37,-33`).
230. Run time, `/api/dev/time?speed=3`, until every wall and the door read `Built`.
231. Click the Rooms toggle: two room tints, one on each foundation, each with its room name.
232. In a fresh game, turn reveal on and make WEST and EAST as in steps 137 and 138.
233. Pick Wall (Standard) at zoom 12 and click (-34, -40): `status.pointCount` is 1.
234. Click (-40, -40): `status.pointCount` is 2.
235. Click (-40, -36): `status.pointCount` is 3.
236. Click (-34, -36): `status.pointCount` is 4.
237. Click (-34, -40): a toast reads "Wall placed" with "4 segments (Wood)", hosted on WEST_ID.
238. Pick Build, then Window, and click (-34.102, -38) on WEST's east wall: the window blueprint is placed.
239. Pick Wall (Standard) and click (-34, -36): `status.pointCount` is 1.
240. Click (-29, -36): `wall.hostFoundation` is EAST_ID.
241. Click (-29, -40): `status.pointCount` is 3.
242. Click (-34, -40): `status.pointCount` is 4.
243. Move to (-34, -36): `verdict.valid` is false with the reason "wall: an opening is in the way", EAST's west wall running back to back with the window's wall.
244. Press Esc: a toast reads "Wall placed" with "3 segments (Wood)", on EAST_ID.
245. In a fresh game, turn reveal on and make WEST and EAST as in steps 137 and 138.
246. Wall WEST as in steps 233 to 237: a toast reads "Wall placed" with "4 segments (Wood)".
247. Click (-34, -40): `status.pointCount` is 1.
248. Click (-29, -40): `status.pointCount` is 2.
249. Click (-29, -36): `status.pointCount` is 3.
250. Click (-34, -36): `status.pointCount` is 4.
251. Click (-34, -40): a toast reads "Wall placed" with "4 segments (Wood)", hosted on EAST_ID, and no click was refused.
252. Pick Build, then Door, and move to (-34.102, -38): `verdict.valid` is false with the reason "opens onto a wall".
253. Move to (-33.898, -38): `verdict.valid` is false with the reason "opens onto a wall".
254. Pick Window and move to (-34.102, -38): `verdict.valid` is false, and "opens onto a wall" shows beside the pointer and in the strip.
255. Move to (-33.898, -38): `verdict.valid` is false with the reason "opens onto a wall".
256. Press Esc until `tool` is `none`.
257. Supply every site: `/api/dev/give?material=Wood&n=5000&where=site`. No colonist crosses the river to these sites unaided, so teleport one beside them first (`teleport?colonist=<ID>&to=-37,-33`).
258. Run time, `/api/dev/time?speed=3`, until `?what=construction` lists one foundation, WEST_ID, `"area":44`, and seven walls, each `Built`: one between the two rooms.
259. Click the Rooms toggle: two room tints, one each side of that wall.
260. In a fresh game, turn reveal on and make a foundation blueprint turned 28.7 degrees, `/api/dev/foundation?pts=-20,-40;-16.491,-38.079;-18.412,-34.57;-21.921,-36.491&material=Wood&built=0`.
261. Make its neighbour across the edge from (-16.491, -38.079) to (-18.412, -34.57), `/api/dev/foundation?pts=-16.491,-38.079;-12.983,-36.158;-14.904,-32.649;-18.412,-34.57&material=Wood&built=0`.
262. Pick Wall (Standard) at zoom 12 centred on (-17, -36) and click (-16.491, -38.079): `status.pointCount` is 1.
263. Click (-20, -40): `status.pointCount` is 2.
264. Click (-21.921, -36.491): `status.pointCount` is 3.
265. Click (-18.412, -34.57): `status.pointCount` is 4.
266. Press Enter: a toast reads "Wall placed" with "3 segments (Wood)".
267. Click (-16.491, -38.079): `status.pointCount` is 1.
268. Click (-12.983, -36.158): `status.pointCount` is 2.
269. Click (-14.904, -32.649): `status.pointCount` is 3.
270. Click (-18.412, -34.57): `status.pointCount` is 4.
271. Press Enter: a toast reads "Wall placed" with "3 segments (Wood)", and no click was refused.
272. Press Esc until `tool` is `none`.
273. Supply every site: `/api/dev/give?material=Wood&n=5000&where=site`. No colonist crosses the river to these sites unaided, so teleport one beside them first (`teleport?colonist=<ID>&to=-37,-33`).
274. Run time, `/api/dev/time?speed=3`, until `?what=construction` lists one foundation and four walls, each `Built`: the walls across the old line are single walls.
275. Click the Rooms toggle: one room tint covers the whole floor, with no line across it. Press Esc and click the floor either side of the old line: the same panel.
276. In a fresh game, open the Menu, then Settings, pick Basic, then Back and Resume. Make and wall ROOM68 as in step 136, and pick Wall at zoom 12, centred on (-26, -36).
277. Click (-28.49, -34.758), the middle of the south-west long wall, and move to (-25.62, -35.918), straight across the room and 0.6 m short of the far wall's face: `verdict.valid` is false with the reason "walls too close".
278. Move to (-24.971, -36.18), on the far wall: `snap.kind` is "WallSegment" and `verdict.valid` is true. Press Esc.
279. Move to (-26.182, -37.309), 0.6 m from the north-east wall's face, with no point placed: `verdict.valid` is true, a first point there is legal (the wall drawn from it is judged at its second point).
280. Click (-24.534, -33.231) on the south-east wall, 0.7 m from its east corner, and move to (-25.658, -36.013), a wall parallel to the north-east wall with 0.5 m between their faces: the reason is "walls too close". Press Esc.
281. Click (-28.49, -34.758) and (-24.971, -36.18), then press Enter: a toast reads "Wall placed", a partition across the room.
282. Click (-27.099, -35.32) on the partition, 1.5 m from the south-west wall, and (-26.013, -32.633) on the south-east wall, then press Enter: a toast reads "Wall placed".
283. Click (-26.636, -35.507) on the partition, 0.5 m on from step 282's, and move to (-27.722, -38.194) on the north-west wall, on the partition's other side: `verdict.valid` is true. Click, then press Enter: a toast reads "Wall placed", and no click was refused.
284. Click (-26.45, -35.582) on the partition and move to (-25.364, -32.895) on the south-east wall, on step 282's side with 0.5 m between their faces: the reason is "too close to another join", step 283's being 0.2 m from the click (without step 283's wall it is "walls too close"). Press Esc until `tool` is `none`.
285. In a fresh game, turn reveal on and make a built foundation, `/api/dev/foundation?pts=-40,20;-32,20;-32,26;-40,26&material=Wood&built=1`.
286. Pick Wall (Standard) at zoom 12 and click (-39, 21), (-33, 21), (-33, 25), and (-39, 25): `status.pointCount` is 4.
287. Move to (-39, 21.25), 0.25 m short of the first point and outside its close ring: `verdict.valid` is false with the reason "walls too close", and a click there leaves `status.pointCount` at 4.
288. Click (-39, 21): a toast reads "Wall placed" with "4 segments (Wood)". Press Esc until `tool` is `none`.
289. In a fresh game, open the Menu, then Settings, pick Basic, then Back and Resume. Turn reveal on and make a built foundation turned 28.7 degrees, `/api/dev/foundation?pts=-17.992,-33.393;-13.607,-30.992;-16.008,-26.607;-20.393,-29.008&material=Wood&built=1`.
290. Pick Wall at zoom 15, centred on (-17, -30).
291. Move to (-16.014, -26.691): `verdict.valid` is true. Click.
292. Move to (-20.211, -29.071): `verdict.valid` is true. Click.
293. Move to (-17.86, -33.256): `verdict.valid` is true. Click.
294. Move to (-13.736, -30.887): `verdict.valid` is true. Click.
295. Move to (-16.1, -26.709): `verdict.valid` is true. Click: a toast reads "Wall placed" with "4 segments (Wood)".
296. Press Esc until `tool` is `none`: `?what=construction` lists four new walls, each `Blueprint`, on the foundation, one along each of its edges, the last ending where the first starts.
297. Open the Menu, then Settings, pick Freeform with helpers, then Back and Resume.
298. Pick Build, then Foundation, then Rectangle in the strip's picker: `settings.foundationMode` is `Rectangle`. Press Esc until `tool` is `none`.
299. In a fresh game, open the Menu, then Settings, pick Basic, then Back and Resume. Make a foundation and a corner of two walls on it: `/api/dev/foundation?pts=38,3;44,3;44,9;38,9&material=Wood&built=1`, note its id, CORNER_ID, then `/api/dev/walls?pts=39,6;42,6;42,8&material=Wood&thickness=Standard&host=<CORNER_ID>&built=1&close=0`. Pick Wall at zoom 12, click (41.75, 6), 0.25 m from the corner, and move to (42.811, 4.939), 45 degrees off the wall on the side away from the other: `verdict.valid` is false with the reason "too close to another join". Press Esc once.
300. Click (41.25, 6), 0.75 m from the corner, and move to (42.311, 4.939): `verdict.valid` is true. Press Esc until `tool` is `none`.
301. Put step 299's wall in with the dev verb, which doesn't check it: `/api/dev/walls?pts=41.75,6;42.811,4.939&material=Wood&thickness=Standard&host=<CORNER_ID>&built=1&close=0`. Pick Build, then Door, and move to (40.5, 6): `verdict.valid` is true. All the walls stand solid, none a bare line. Press Esc until `tool` is `none`.
302. Plan a wall at that corner, `/api/dev/walls?pts=42,6;43.5,6&material=Wood&thickness=Standard&host=<CORNER_ID>&built=0&close=0`, click it at (43, 6) and pick Cancel: it goes, and the walls left stand solid, none a bare line.
303. Make a second foundation, `/api/dev/foundation?pts=46,3;52,3;52,9;46,9&material=Wood&built=1`, note its id, SHORT_ID, and plan two walls on it: `/api/dev/walls?pts=47.751,6.471;49.743,6.703&material=Wood&thickness=Standard&host=<SHORT_ID>&built=0&close=0`, then the same with `pts=48,6.5;47.768,8.492` and `thickness=Light`. Click the first at (49, 6.616) and pick Cancel, then the second at (47.86, 7.7) and pick Cancel: one planned wall 0.25 m long is left.
304. Add walls at both its ends with the same verb: `pts=47.621,7.694;47.751,6.471` Standard and `pts=48,6.5;50.5,7.2` Light, both `built=1`, then `pts=47.751,6.471;49.9,3.9` Heavy, `built=0`. The two built walls stand solid and the planned ones are wireframes, none a bare line.
305. In a fresh game, open the Menu, then Settings, pick Basic, then Back and Resume. Turn reveal on and make a built foundation, `/api/dev/foundation?pts=-40,-40;-34,-40;-34,-36;-40,-36&material=Wood&built=1`. Pick Foundation, Rectangle, at zoom 12 centred on (-35, -36).
306. Click (-34, -40) and move to (-30, -36), then click: the shape is valid and is placed. Complete it (`/api/dev/complete?id=<its entity>`): `?what=construction` lists one foundation, `"area":40`, and a click on either half selects it whole.
307. Pick Rectangle again, click (-39.3, -36) and move to (-34, -32): red, "edges too close once joined". Press Esc once, click (-39.6, -36) and move to (-34, -32): the same. Press Esc once.
308. Click (-39, -36) and move to (-34, -32): valid. Press Esc until `tool` is `none`.
309. Make three blueprints round open ground, `foundation?pts=-40,-46;-28,-46;-28,-42;-40,-42`, `pts=-40,-42;-36,-42;-36,-36;-40,-36`, and `pts=-32,-42;-28,-42;-28,-36;-32,-36` (`&material=Wood&built=0`). Centre on (-34, -36), pick Rectangle, click (-40, -36) and move to (-28, -32): valid. Click, and complete all four: `?what=construction` lists one foundation, `"area":144`, and a click on any side of it selects it whole. Press Esc until `tool` is `none`.
310. In a fresh game with reveal on, make a built foundation turned a degree, `foundation?pts=-40,-40;-34,-40;-34.105,-34.001;-40.105,-34.001&material=Wood&built=1`. Pick Rectangle, click its corner at (-34, -40) and move to (-29, -34): valid, the outline has turned a degree with the old foundation, is still a rectangle, and lies along the old edge with no gap. Click: it is placed as it was shown. Complete it: `?what=construction` lists one foundation.
311. Make two foundations that touch, `foundation?pts=-24,-40;-19,-40;-19,-36;-24,-36` and `pts=-19,-40;-14,-40;-14,-36;-19,-36` (`&material=Wood&built=1`): they become one. Pick Wall and draw one along the whole north side, clicking near (-24, -40) and near (-14, -40): it lies flush with the edge from corner to corner, and nothing snaps at (-19, -40), where the two met. Press Esc until `tool` is `none`.
312. Make a built foundation, `foundation?pts=-24,-34;-20,-34;-20,-26;-24,-26&material=Wood&built=1`. Pick Foundation, Freeform, centred on (-18, -30). Click (-20, -34), (-15, -34) and (-15, -29), then (-18.2, -29) and move to (-20, -34): red, "corner too tight once joined", and a click there places nothing. Press Esc until `tool` is `none`.
313. Make two built foundations 5 m apart, `foundation?pts=-40,-40;-36,-40;-36,-35;-40,-35` and `pts=-31,-40;-27,-40;-27,-35;-31,-35`. Pick Rectangle, click (-36, -40) and move to (-31, -35): valid. Click, and complete it: `?what=construction` lists the three as one foundation, `"area":65`.
314. In a fresh game with reveal on, make a floor round a courtyard, `foundation?pts=-40,-46;-28,-46;-28,-42;-40,-42`, `pts=-40,-42;-36,-42;-36,-36;-40,-36`, `pts=-32,-42;-28,-42;-28,-36;-32,-36` and `pts=-40,-36;-28,-36;-28,-32;-40,-32` (`&material=Wood&built=1`): they become one, note its id, COURT_ID. Centre on (-34, -39), pick Rectangle, click (-35.9, -41.9) and move to (-32.1, -39.1): valid, and its corners are on the courtyard's, at (-36, -42), and on its east edge. Move to (-32, -39), click, and complete it: COURT_ID reads `"area":156`, and the courtyard is half as large.
315. Pick Wall and draw one along the courtyard's south side, clicking near (-36, -36) and near (-32, -36): it lies on the floor, flush with the courtyard's edge. Press Esc until `tool` is `none`.
316. Click COURT_ID at (-38, -44), pick Modify, and click (-36, -37.8), then (-32, -37.8), across the courtyard: "Extension placed", a blueprint over the northern part. Complete it: COURT_ID reads `"area":160.8`.
317. Pick Modify again, click (-34, -37.8) and move to (-34, -36): red, "open ground inside too small", and a click places nothing. Press Esc once.
318. Pick the Subtract card and click (-32, -37.8), (-30.5, -37.8), (-30.5, -36), then (-32, -36), into the floor from the courtyard's edge: "Removal placed".
319. In a fresh game with reveal on, make a built foundation, `foundation?pts=-40,-40;-34,-40;-34,-34;-40,-34&material=Wood&built=1`. Pick Foundation, Freeform, at zoom 8 centred on (-33, -37). Click (-34, -39), (-30, -39) and (-30, -36), then move to (-34, -36), on the edge again: a halo rings the first point, the fill covers the whole rectangle, `snap.closesShape` is true, and `status.hint` is "Click the edge to finish". Click: "Foundation placed", and `?what=construction` lists a second foundation, `"area":12`. Press Esc until `tool` is `none`, click it, and pick Cancel in its panel.
320. Pick Foundation again and click (-34, -39), then (-34, -36), along the one edge: `status.pointCount` is 2, with no halo and nothing placed. Press Esc once.
321. Click (-34, -37), (-31, -37), (-31, -43) and (-37, -43), then (-37, -40), on the north edge: "Foundation placed", `"area":27`, its last sides along the old foundation's edge and round its corner. Pick Foundation, then Rectangle, and press Esc until `tool` is `none`.
322. In a fresh game with the helpers at their defaults, make a room 8 m by 6 m (a built foundation and four built walls), pick Wall, click the inner face of one long wall, and move to the opposite wall, about 8 cm to the side of straight across: the point lands square across with a right-angle marker. More than 12 px to the side, it lands by the pointer.

---

## Expected state

```
GET /api/state?what=drawing
  -> tool == "none"
  -> every helper false (step 299's Basic), settings.roundLengths == true
  -> settings.showKeyGuide == true
  -> settings.foundationMode == "Rectangle" (step 299's Basic)
```

---

## Pass / fail

**Pass:** every step's readback and what shows on screen match.

**Fail:** the first step where one differs; note the `drawing` view's value and a screenshot.

---

## Notes

Settings open from the pause menu (the top bar's Menu, then Settings) as a full screen with the game paused beneath it, and carry into each new game. The steps visit them twice for the switches: Align to existing buildings and Round lengths first (the foundation from step 22 gives Align a building to line up with), then the helpers that need no building. Round lengths stays off through the second visit. Steps 21 and 28 then start a new game from the pause menu's Main Menu, so the next part draws on clear ground, which is why step 22 re-makes a foundation; the settings, the foundation tool included, carry into it. Steps 45 to 50 stay in one game: a preset applies as Settings closes, a foundation tool left on with nothing placed switches to the preset's tool, and one with a shape in progress keeps its tool until the next Build > Foundation, even once Esc has cleared the shape. A new game opens with the key guide unfolded.

Crossings needs at least one guide source on; north and south are that source here. Steps 33 to 35 and 89 to 92 need a held modifier key, which injected input cannot send; steps 66 to 72, 80, 87, 100 to 110, 115, and 118 drive Modify's cuts with the strip's toggle instead. Step 98's `give where=site` fills every site, the walls on an unbuilt foundation among them, which play never does (their hauling waits on a built host), so step 103 also drops what the cancelled walls and door held. CUT_ID stands in forest and is still clearing at step 103, so it is cut with no work done; steps 116 to 120 cut a floor being built, on open ground, to check the work done. A cut whose chain has two points runs straight across the floor and removes the smaller side, whichever way it is drawn.
