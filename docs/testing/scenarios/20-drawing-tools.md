# Scenario 20: Drawing tools

**Status:** ready  
**Last verified:** 2026-11-30, a Debug build by injected input, in one fresh Quick Start game from step 1: steps 1 to 32 and 36 to 56 and the expected state, every helper on by default before the setup's Basic. Steps 12 and 13's strip and key guide were read from the screen, since the ui tree also lists the hidden picker. Steps 51 to 53 were rerun in a fresh game after step 51 moved to x = 28. Steps 33 to 35 are person-only and were not run. Steps 57 to 64 were added for Modify and run on 2026-12-03 in a Debug build by injected input, in a fresh Quick Start game with reveal on; steps 15 to 18, rewritten for Modify, were not rerun in sequence, and step 65 is person-only.

Verifies what scenarios 03 and 04 leave out of the drawing tools: the Rectangle tool's quieter edge cases, Freeform with every helper off, each Drawing Setting no other scenario turns on, the three Drawing Settings presets, the key guide's rows for the opening tool, Modify, and the helper legend, and Modify on a blueprint and a built foundation.

---

## Preconditions

A fresh launch of world-sim with no game started (the Drawing Settings below, the foundation tool Build > Foundation opens among them, are changed from the pause menu and hold for the process, so this scenario runs on its own launch). No colonist or item is needed.

---

## Setup

Launch without `--scene=game`, so the splash and main menu show:

```
build\apps\world-sim\RelWithDebInfo\world-sim.exe --http-port <PORT> --background --no-settings
```

Pick Enter Expedition, then Quick Start. The menus' controls have ids in `/api/ui/tree`: `btn_enter_expedition` on the splash, `menu_quick_start` on the main menu, `top_bar_menu` in the game, `pause_menu_settings`, `pause_menu_resume` and `pause_menu_main_menu` in the pause menu, and in Settings `settings_back`, the presets `drawing_preset_basic`, `drawing_preset_freeform` and `drawing_preset_helpers`, a switch per `drawing_<name>_toggle` (`drawing_align_existing_toggle`, `drawing_round_lengths_toggle`, `drawing_guides_from_world_axes_toggle` and the rest, each reading its state as `value`). A switch's row spans the width, so click the switch at the row's left. The settings list scrolls on a short window: to reach a row below its bottom, move the pointer onto the list and scroll (`ev=move,x,y`, then `ev=scroll,x,y,-10`). Poll `?what=colonists` until it answers 200, then centre the camera and read it:

```
curl.exe "http://127.0.0.1:<PORT>/api/control?action=camera&x=40&y=10&zoom=3"
curl.exe "http://127.0.0.1:<PORT>/api/state?what=camera"
```

Every helper starts on; the steps up to 44 assume them off. Open the top bar's Menu, then Settings, pick Basic (`settings` reads every helper false), then Back and Resume.

Every point below is a world point (x, y in meters) on the dry ground east of the creek. Convert it to the pixel `/api/input` takes with the formulas in [the camera view](../README.md#the-camera-view), and read `?what=drawing` after each step. Compare readbacks as numbers (the view prints three decimals: 36 reads 36.000). A tool's click lands on its snap, so a point with a fraction in it reads back to the nearest millimeter, or rounded where a step says so.

---

## Steps

1. Pick Build, then Foundation: `tool` is `foundationRectangle`, `status.hint` is "Click or drag from a corner".
2. Click (40, 10), then press Backspace: `rectangle.firstCorner` is null and `points` is empty.
3. Click (40, 10), then right-click open ground, say (44, 12): the same.
4. Click (40, 10), then click (44, 10), level with it: no rectangle, the first corner waits, no toast, nothing red (`rectangle.corners` empty, `rectangle.firstCorner` still (40, 10)).
5. Click (40, 13), level with the corner the other way: the same.
6. Press Esc: `rectangle.firstCorner` is null and `tool` is still `foundationRectangle`.
7. Pick Freeform in the strip's picker: `tool` is `foundationFreeform`, `status.hint` is "Ready".
8. Click (40, 10), then move to (45.37, 10.31): `lengthIncrementMeters` is 0.500 at the default zoom, `snap.lengthSnap` is `Rounded` and `snap.segmentLengthMeters` is 5.500. Zoom in to 6 (`control?action=camera&x=40&y=10&zoom=6`) and move there again: `lengthIncrementMeters` is 0.100 and `snap.segmentLengthMeters` 5.400; zoom back to 3.
9. Click there, then press Backspace: `points` has two points, then one.
10. Click (46, 12) and (44, 15), then press Esc: `status.pointCount` is 3, then 0 with `tool` still `foundationFreeform`. Press Esc again: `tool` is `none`.
11. Pick Build, then Foundation (Freeform opens again). Click (40, 10), (46, 10) and (43, 14), then move to (40.2, 10.2): `snap.closesShape` is true and `status.hint` is "Click origin to close". Click: `?what=construction` lists only that one foundation, with `"area":12`.
12. Pick Build, then Wall: the strip shows the material and thickness cards and no Rectangle or Freeform cards.
13. Pick Build, then Door, and move the pointer to (45, 12): the strip reads "Opening: Door" with no Rectangle or Freeform cards, the key guide lists two rows, "Click a wall" and "Esc / Right-click", and `status.hint` is "no wall in range". Pick Window: the same with "Opening: Window".
14. Move the pointer out of the window (`ev=move,-5,-5`, raw window pixels, not a world point): `followingPointer` is false and `status.hint` is "Hover a wall". Move back over the ground: "no wall in range". Press Esc: `tool` is `none`.
15. Click the foundation at (43, 11) (a tree on the spot takes the first click, so click again to step to the foundation), then pick Modify in its panel, its one button besides Demolish: `tool` is `foundationModify`, `modify.target` is the foundation's id and `modify.subtract` false, `status.hint` is "Start on the foundation's edge", the foundation's outline is highlighted, the strip reads "Modify foundation (wood)" with the Add and Subtract cards (Add picked) and no Rectangle, Freeform, or material cards, and the key guide lists six rows: "Click the edge, points outside, the edge again: Add", "Ctrl: Hold to subtract (points inside)", "Backspace: Undo a point", "Esc / Right-click: Cancel the edit", "Esc again: Stop modifying" and "Alt: Hold to turn snapping off".
16. Move the pointer out of the window and back: `followingPointer` is false with `pointer` null, then true.
17. Click (43, 10), on the foundation's south edge, and leave the pointer on it: no red reason beside the cursor, `status.hint` is "Ctrl to subtract" and `verdict.proposed` is false. Press Backspace.
18. Press `?` (inject `char,63`): `keyGuide.collapsed` is true and the guide is a "Keys ?" chip. Press Esc once: `tool` is `none`.
19. Open the top bar's Menu, then pick Settings: the Drawing Settings section shows over the paused game.
20. Switch Align to existing buildings on and Round lengths off: the two switches read on and off.
21. Pick Back, then the pause menu's Main Menu, then Quick Start: a new game shows without step 11's foundation, and `settings.roundLengths` is false and `settings.foundationTool` is `Freeform`.
22. Centre the camera again, then make a triangle with a slanting edge as a built foundation (`curl.exe "http://127.0.0.1:<PORT>/api/dev/foundation?pts=30,10;36,10;33,14&material=Wood&built=1"`, quoted so the shell leaves the `;` alone): `?what=construction` lists it `Built`.
23. Pick Build, then Foundation (Freeform opens, the tool picked in step 7), then Rectangle in the strip's picker, and move to (46.37, 8.21): `snap.kind` is `None` and `snap.point` is (46.37, 8.21), where the pointer is. Click, then move to (50.81, 12.43): `snap.kind` is `None` (Round lengths is off) and `rectangle.sizeLabel` reads 4.44 m by 4.22 m, give or take a millimetre. Press Esc.
24. Pick Freeform and click (40, 12), then move to (46.37, 12.31): `snap.lengthSnap` is `None` and `snap.segmentLengthMeters` is not a multiple of 0.1.
25. Move to (41.5, 10), on the line from the point parallel to the triangle's slanting edge: `snap.guides[0].source` is `NearbyStructure` and its `relation` is `Parallel`; a guide line shows. Press Esc twice: `tool` is `none`.
26. Open the top bar's Menu, then pick Settings: the Drawing Settings section shows.
27. Switch Align to existing buildings off, and Guides from the world axes, Crossings, Common lengths, Guide distances and Angle readout on: each reads as set. Leave Round lengths off (step 29's exact 6.500 needs it).
28. Pick Back, then Main Menu, then Quick Start: a new game shows, and `settings.guidesFromWorldAxes` is true and `settings.roundLengths` is still false.
29. Centre the camera again, then pick Build, Foundation (Freeform opens, step 24's pick). Click (36, 8), then move to (36.1, 14.5): `snap.guides[0].source` is `WorldAxes` and its `distanceFromNodeMeters` is 6.500, and a number reading `6.50 m` sits on the guide.
30. Click (42, 12), then move to (36.1, 12.1): `snap.kind` is `GuideCrossing` and `snap.point` is (36, 12), and a dot marks the crossing with both guides drawn.
31. Look at the key guide: under the six Freeform rows it lists "Lined up with something", "A square corner", "Two guides cross", "= and ticks: same length as an edge already built" and "Arc and degrees: the corner's angle", each with its mark, then the "? or H hides this" line.
32. Press Esc twice, then pick Build, Foundation, and Rectangle in the picker: the key guide lists the four Rectangle rows and none of those five lines. Press Esc: `tool` is `none`.
33. Person only: pick Build, Foundation, then Freeform, click a point, hold Alt and move the pointer: the point goes where the pointer is, with no guide and no rounding.
34. Person only: make a built foundation (`/api/dev/foundation?pts=52,6;56,6;56,9;52,9&material=Wood&built=1`), pick Rectangle in the picker, hold Alt and move the pointer within 0.3 m of its corner (52, 6): the corner lands on the raw pointer, not the foundation's corner, and no ring shows.
35. Person only: pick Wall, hold Ctrl and click the near edge of a foundation: a wall is queued along the whole edge. Then press Esc until the tool closes.
36. Press Esc until `tool` is `none`. Turn reveal on (`/api/dev/reveal?on=1`), make a built foundation on clear ground (`/api/dev/foundation?pts=18,8;32,8;32,18;18,18&material=Wood&built=1`) and read its id from `?what=construction` (`foundations[0].id`, FOUND_ID), then a wall blueprint on it (`/api/dev/walls?pts=20,10;30,10&material=Wood&thickness=Standard&host=<FOUND_ID>&built=0&close=0`): `?what=construction` lists the wall `Blueprint`. Note its `id` (WALL_ID) and `entity` (WALL_ENTITY).
37. Pick Build, then Door, and move the pointer onto the wall at (24, 10) (send two moves, the first only wakes the pointer): `status.hint` is "Click a wall to place", `opening.snap.wall` is WALL_ID, and the door ghost shows on the blueprint wall.
38. Click: a "Door blueprint" toast shows, `?what=construction` lists one opening `Blueprint` on that wall (note its `entity`, DOOR_ENTITY), and the wall's ghost band has a gap at the door.
39. Pick Build, then Window, and click the wall 3 m along from the door toward larger x: a second opening, `Window` (note its `x`, WINDOW_X, and its `entity`, WINDOW_ENTITY), `Blueprint` on the same wall. `/api/ui/lint` reads `"count":0`.
40. Press Esc (`ev=keydown,escape`, then read `tool`; if it still reads `opening`, send Esc again): `tool` is `none`. Complete the wall (`/api/dev/complete?id=<WALL_ENTITY>`): the wall reads `Built`, both openings stay `Blueprint`, and the gaps in the wall stay.
41. Complete the openings (`/api/dev/complete?id=<DOOR_ENTITY>`, then `<WINDOW_ENTITY>`): both read `Built`, and the door and window draw in their gaps.
42. Pick Build, then Wall and move the pointer twice (the first move only wakes it, as in step 37) to (DOOR_X, 14), 4 m south of the wall on the same foundation, where DOOR_X is the door's `x` in `?what=construction`. Click: `status.pointCount` is 1. Move to the door's centre (DOOR_X, 10): `verdict.valid` is false and `status.message` reads "an opening is in the way". Click: `status.pointCount` stays 1, no wall is added, and a toast reads "Invalid point: an opening is in the way".
43. Move the pointer to the midpoint between the door and the window on the wall, (MID, 10) with MID halfway between DOOR_X and WINDOW_X (about 1 m clear of each one's edge): `verdict.valid` is true. Click, then press Enter: `?what=construction` lists the new wall from (DOOR_X, 14) to there, the host wall in two pieces, and the door on the first piece at the same `x`. Press Esc until `tool` is `none`.
44. Pick Build, then Wall and move the pointer twice to the door's centre (DOOR_X, 10): `status.message` reads "an opening is in the way". Click: `status.pointCount` stays 0 and the same toast shows. Press Esc until `tool` is `none`.
45. Open the top bar's Menu, then Settings: under "// DRAWING SETTINGS" three buttons sit in a row, Basic, Freeform and Freeform with helpers, with a line under them. Pick Freeform with helpers: the eight helper switches (Angle steps to Angle readout) and Round lengths read on, Show key guide is as it was, and no button stays highlighted.
46. Pick Freeform: the eight helper switches read off, Round lengths on, and Show key guide as before.
47. Pick Basic: the switches read as after step 46. Pick Freeform again, Back, then Resume: `settings.foundationTool` is `Freeform`, the eight helpers false and `settings.roundLengths` true. Pick Build, then Foundation: `tool` is `foundationFreeform`.
48. With that tool on and nothing placed, open the Menu, then Settings, pick Basic, then Back: `tool` is `foundationRectangle` and `settings.foundationTool` is `Rectangle`. Pick Resume, press Esc, then pick Build, Foundation: `tool` is `foundationRectangle`. Pick Freeform in the strip's picker: `settings.foundationTool` is `Freeform`.
49. Click (40, 10) and (46, 10): `status.pointCount` is 2. Open the Menu, then Settings, pick Basic, Back, then Resume: `tool` is still `foundationFreeform` with `status.pointCount` 2, and `settings.foundationTool` is `Rectangle`. Press Esc: `status.pointCount` is 0 and `tool` is still `foundationFreeform`. Press Esc again, then pick Build, Foundation: `tool` is `foundationRectangle`. Press Esc until `tool` is `none`.
50. Open the Menu, then Settings, pick Freeform with helpers, Back, then Resume. Pick Build, Foundation (Freeform opens, the preset's tool), click (40, 10) and (46, 10), then move to (49.1, 6.9): `snap.kind` is `Angle`, with an `AngleStep` guide from (46, 10), and `snap.segmentLengthMeters` is 4.500 (the 0.5 m step at the default zoom). Press Esc until `tool` is `none`.
51. Pick Build, then Wall, and click (20, 15.5), (28, 15.5) and (28, 17) on step 36's foundation, north of step 43's walls and clear of the guide through its end at x = MID, then move the pointer to (22, 17) and right-click there: `tool` is `none`, and `?what=construction` lists two new wall blueprints, (20, 15.5) to (28, 15.5) and (28, 15.5) to (28, 17), and none to (22, 17).
52. Pick Build, then Wall, click (20, 17), move to (24, 17) and right-click: `tool` is `none` and no wall is added.
53. Pick Build, then Wall, and right-click open ground: `tool` is `none`.
54. Pick Build, then Foundation (Freeform opens), then Rectangle in the strip's picker, and move to (36.37, 22.21): `snap.kind` is `None` and `snap.point` is (36.37, 22.21), where the pointer is. Click, then move to (40.41, 25.24): `snap.kind` is `Rounded`, `snap.point` is (40.37, 25.21), and `rectangle.sizeLabel` is "4 m x 3 m". Press Esc: `rectangle.firstCorner` is null.
55. Move to (32.2, 18.25), 0.3 m from the corner (32, 18) of step 36's foundation: `snap.kind` is `Vertex` and `snap.point` is (32, 18), and an amber ring marks it. Move to (32.15, 14.43), beside its east edge: `snap.kind` is `Edge` and `snap.point` is (32, 14.43), and a cyan ring marks it.
56. Click (36.37, 22.21), then move to (32.2, 18.25): `snap.kind` is `Vertex` and `snap.point` is (32, 18). Move to (32.15, 14.43): `snap.kind` is `Edge` and `snap.point` is (32, 14.43), on the edge and not rounded from the first corner. Press Esc twice: `tool` is `none`.
57. Make a foundation blueprint (`/api/dev/foundation?pts=40,30;48,30;48,36;40,36&material=Wood`) and read its id (BLUE_ID) from `?what=construction`. Click it at (44, 33) (click again if a tree takes the first) and pick Modify: `tool` is `foundationModify` with `modify.target` BLUE_ID, and `/api/ui/lint` reads `"count":0`.
58. Move to (44, 28), off the foundation: `verdict.valid` is false and `verdict.reason` and `status.hint` read "start on the foundation's edge". Click: `status.pointCount` stays 0 and a toast reads "Can't modify foundation: start on the foundation's edge".
59. Click (48, 31) on the east edge, (51, 31) and (51, 35), then move to (48, 35): `snap.closesShape` is true, `verdict.valid` true, `status.hint` "Click the edge to finish", `status.areaSquareMeters` 60.000 and `status.areaDeltaSquareMeters` 12.000, and the outline it would leave draws in blueprint blue. Click: a toast reads "Foundation reshaped: area added", `?what=construction` gives BLUE_ID an area of 60, `tool` is still `foundationModify` and `status.pointCount` 0.
60. Pick the strip's Subtract card (`config_strip_modify_Subtract`): `modify.subtract` and `status.subtractToggle` are true. Click (40, 32) on the west edge and (42, 32), then move to (42, 30) on the south edge: the chain and the outline it would leave draw in the subtract colour, `status.areaSquareMeters` is 56.000 and `status.areaDeltaSquareMeters` -4.000. Click: a toast reads "Foundation reshaped: area removed" and BLUE_ID's area is 56.
61. With Subtract still picked, click (44, 36) on the north edge, (44, 39) and (46, 39), then move to (46, 36): `verdict.valid` is false and the reason beside the pointer reads "must attach to the foundation from inside". Click: the same words toast and `status.pointCount` stays 3. Press Esc: `status.pointCount` is 0. Pick the Add card: `modify.subtract` is false.
62. Click (44, 36), (44, 39) and (46, 39), then move back to (44, 36): no halo, `verdict.valid` false, reason "must attach to the foundation at two points". Click: `status.pointCount` stays 3 and BLUE_ID's area is still 56. Press Esc twice: `tool` is `none` and the panel still shows the foundation.
63. Make a built foundation (`/api/dev/foundation?pts=40,40;46,40;46,46;40,46&material=Wood&built=1`, BUILT_ID), click it at (43, 43) and pick Modify. Click (46, 41), (49, 41) and (49, 45), then (46, 45): a toast reads "Extension placed", and `?what=construction` lists a new foundation blueprint of 12 m² that merges into BUILT_ID. Complete it (`/api/dev/complete?id=<its entity>`): it goes, and BUILT_ID's area is 48.
64. Pick the Subtract card and move to (43, 40) on BUILT_ID's south edge: `verdict.valid` is false and `status.hint` reads "built foundations can't be cut yet". Click: `status.pointCount` stays 0 and the same words toast. Press Esc until `tool` is `none`.
65. Person only: select BLUE_ID, pick Modify, hold Ctrl and click (40, 34) on the west edge and (42, 34), then move to (42, 36) on the north edge: the chain draws in the subtract colour. Release Ctrl with the mouse still: it turns blueprint blue and the reason reads "must attach to the foundation from outside"; click: the same words toast and nothing is cut. Hold Ctrl again and click: "Foundation reshaped: area removed". Press Esc twice.

---

## Expected state

```
GET /api/state?what=drawing
  -> tool == "none"
  -> every helper true (step 50's Freeform with helpers), settings.roundLengths == true
  -> settings.showKeyGuide == true
  -> settings.foundationTool == "Rectangle" (step 54's pick)
```

---

## Pass / fail

**Pass:** every step's readback and what shows on screen match.

**Fail:** the first step where one differs; note the `drawing` view's value and a screenshot.

---

## Notes

Settings open from the pause menu (the top bar's Menu, then Settings) over the paused game, and last for the launch. The steps visit them twice for the switches: Align to existing buildings and Round lengths first (the foundation from step 22 gives Align a building to line up with), then the helpers that need no building. Round lengths stays off through the second visit. Steps 21 and 28 then start a new game from the pause menu's Main Menu, so the next part draws on clear ground, which is why step 22 re-makes a foundation; the settings, the foundation tool included, carry into it. Steps 45 to 50 stay in one game: a preset applies as Settings closes, a foundation tool left on with nothing placed switches to the preset's tool, and one with a shape in progress keeps its tool until the next Build > Foundation, even once Esc has cleared the shape. A new game opens with the key guide unfolded.

Crossings needs at least one guide source on; the world axes are that source here. Steps 33 to 35 and 65 need a held modifier key, which injected input cannot send; steps 60 to 62 and 64 drive Modify's cuts with the strip's toggle instead.
