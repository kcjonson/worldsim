# Scenario 25: rotatable items

**Status:** draft  
**Last verified:** 2026-12-25, on the round planet, steps 1 to 6, 8 to 14, 16 to 182 (7 and 15 not run). 2026-12-14, regression pass over the finished behavior migration (WOR-1406). 2026-11-21, steps 1 to 5, 7, 8, 10 to 15, 17 to 21, 23 to 26, 28, 29, 32 and 33; 9 and 16 the same day before PR 542 merged (6: the second box's spawn was moved off the first's collider, so they didn't overlap; 22, 30 and 31 need a held Alt, which injected input can't send; 27 not run); 34 to 56 on 2026-11-21 after PR 543 merged; 63 to 86 on 2026-11-29 before PR 551 merged; 87 to 105 on 2026-11-29 with the shipped placed items as parts items, the ghost overlays of 94 and 97 not looked at, and 106 at scenario 14's spot; 107 to 137 on 2026-11-30 before PR 560 merged, as the same actions numbered 107 to 131 then (no TestPartsBox stood at the turns of 117), the items of 87 to 106 set up without running those steps (the Crafting Area, Storage Box and Shelf placed with the build tool at PX,PY = -26.5,-16 with the box turned 45 and the shelf 330, the TestTallBox spawned at `<PX+4>,<PY+3>`), TX,TY = `<PX+2.5>,<PY-4>` open as written, and the Shelf's build tool still placing after its click until an Esc before step 114; 138 to 182 on 2026-11-30, all passing but 172, whose turn-90 bench was refused for a trunk at a spot with trees (the preconditions find a spot with none); on 2026-12-12, after the astronomical unit change moved the Quick Start landing, the fixed spots were picked again and checked: 34, 35, 38 to 44, 55 and 56 at the new obstacle spots, 88 to 100, 106 and 110 at PX,PY = -13,-31 (112's install had not happened after seven game hours, Bob hauling stone into the new Storage Box all that time), and 139 and 140 at CX,CY = 28,-104; on 2026-12-24, on the ground with north up, the fixed spots were picked again: the setup of 34 and steps 38 to 44, 55, and 56 checked at theirs, and the ghosts of 88, 94, 97, 106, and 110 valid at PX,PY

A parts item draws at any turn with the faces the turn shows, sorts against a colonist and another item along its whole length, doesn't pop at the edge of the screen, draws its detail levels as the camera zooms, selects by its turned shape, and is turned while placing it with Q/E or a drag, snapped square to a wall and flush against it. Placed, it is an obstacle colonists walk round; a ghost over another item, across a wall, or in a clearance is refused with the reason, and a wall can't be drawn through an item or its clearance. A colonist works an item from its use area; one with nowhere to stand shows a marker, a panel note, and one toast, its orders wait, and a ghost that would leave an item no room, or have none itself, is refused. An item installed from a crate draws from its ghost's view, and a view config reload changes the items on the screen with none going missing. Spec: [rotatable-placed-items.md](../../technical/rendering/rotatable-placed-items.md), sections 3, 6.8, 8, 9, 10, 11, 12, 13, 14, and 15.

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Then `curl.exe "http://127.0.0.1:<PORT>/api/dev/reveal?on=1"`.

The test item is `TestPartsBox`: a box 1.2 m wide (local x), 0.6 m deep and 0.8 m tall, front red with an F, back blue with a B, left end green with an L, right end orange with an R, and an arrow on its top pointing to the front. It has three detail levels: at 8 px/m the letters drop, and from 80 px/m a white dot shows in each corner of every side. A spawn is `curl.exe "http://127.0.0.1:<PORT>/api/dev/spawn?def=TestPartsBox&at=<x>,<y>&n=1&scatter=0&turn=<degrees>"`: `at` is the centre of the box's 1.2 by 0.6 m footprint, and `turn` is degrees clockwise with the front down the screen at 0. A spawn that refuses its spot answers HTTP 400 naming water or an obstacle: move the spot a metre and try again. Steps 3 to 6 put Bob and a second box at offsets from that centre.

Read Bob's `id`, `x` and `y` from `/api/state?what=colonists` (BID, BX, BY) and pick a row of open ground near him; call its west end RX,RY.

Obstacles and refusals (steps 34 on), on open ground clear of trees west of the Quick Start landing: kill every box; spawn a `TestPartsBox` at `-52,-1` turned 30 and a `TestClearanceBench` (a bench 1.6 m by 0.5 m keeping a strip 0.6 m deep clear along its front, +y at turn 0) at `-52,3` turned 0; `walls?pts=-43.5,-3;-43.5,1&host=0&built=1`; `foundation?pts=-56,2;-42,2;-42,5;-56,5&material=Wood&built=1` (it clears any trees there); `package?def=TestPartsBox&at=-58,3&target=-45,3.5` (a crate waiting to be installed at -45,3.5). Select Bob, click Draft in his panel, and `teleport?colonist=<BID>&to=-55,-1`. To order him to a point, jump the camera there at zoom 6 and right-click the window's centre. After step 35, `time?speed=0`, so no colonist installs the crate. Steps 38 to 56 are done with the camera at zoom 6 on `-50,1`.

Placed items (steps 87 on), on open ground clear of trees near Bob, PX,PY the centre of the Crafting Area (-52,1 at the Quick Start landing), with the box and the shelf 2.5 m and 5 m east of it; `time?speed=1` and Bob working on his own (not drafted).

Pending install (steps 107 to 113): TX,TY is a spot on open ground 3 m or more from the other items with no tree canopy over it, so the installed box is seen whole; try `<PX+2.5>,<PY-4>` and check it in a screenshot, moving it a few metres if a canopy covers it.

View config (steps 124 on): the game reads the `view.xml` staged beside its executable, `build/apps/world-sim/<config>/assets/config/rendering/view.xml`; edit that copy, then `curl.exe "http://127.0.0.1:<PORT>/api/dev/view-config"`. The shipped file is `assets/config/rendering/view.xml`.

Use areas (steps 63 on), on open ground clear of trees near Bob, its centre UX,UY (-50,1 at the Quick Start landing): `time?speed=1`, click Draft again in Bob's panel so he works on his own, then `spawn?def=TestPartsStation&at=<UX>,<UY>&n=1&scatter=0&turn=0` (a bench 1.2 m by 0.6 m worked only from a drawn strip 0.3 m to 1.1 m in front of it, +y at turn 0, with an arrow on its top pointing to the front), `give?material=SmallStone&n=4&where=colonist&at=<BX>,<BY>` and the same for `Stick` and `PlantFiber` with `n=2`, and `craft?recipe=Recipe_AxeAtTestPartsStation&n=3&at=<UX>,<UY>` (the axe made at the test station). `what=placement` lists each parts item's `useAreas` and `standing` (where a colonist may stand in them) and `use`; `what=colonists` gives Bob's `task.standPoint`.

Workbench (steps 138 on): a fresh launch as above, `reveal?on=1`, `time?speed=1`, Bob working on his own, and CX,CY a spot with open ground (no trees, rocks, or water) from CX-5 to CX+11 and from CY-5 to CY+8, which step 139 checks. Ground can be buildable under a tree's canopy, and near the landing there may be no such rect, so scan for it: try candidate spots outward from Bob a rect's width at a time, teleport Bob to each first so its ground is meshed, and read `flora?rect=<CX-5>,<CY-5>,<CX+11>,<CY+8>` until one reads `trees` 0; then teleport Bob there. The Quick Start world has a fixed seed, and CX,CY = 2,-32 reads `trees` 0 there. The Workbench is 1.8 m wide and 0.7 m deep, worked from a use area 0.7 m square at the middle of its front (+y at turn 0, from 0.37 m to 1.07 m out from its centre), its clearance 0.75 m deep and as wide as the bench.

Placing (steps 19 on): `curl.exe "http://127.0.0.1:<PORT>/api/dev/place?def=TestPartsBox"` starts placing it; pointer moves, keys, presses and releases go in through `/api/input` (`ev=move,<x>,<y>`, `ev=keydown,e`, one key a request, `ev=down,<x>,<y>`, `ev=up,<x>,<y>`, `ev=click,<x>,<y>,right`). `/api/state?what=placement` reads the ghost's `turnDegrees` and position and lists placed parts items with their turns. The wall of steps 26 to 31 is `/api/dev/walls?pts=<WX>,<WY>;<WX+5.64>,<WY+2.05>&host=0&built=1`, 6 m at 20 degrees on open ground. Injected input holds Alt with `ev=keydown,alt` until `ev=keyup,alt`. Exit is `curl.exe "http://127.0.0.1:<PORT>/api/control?action=exit"`.

---

## Steps

1. Spawn six boxes along the row, 3 m apart, at turns 0, 35, 90, 180, 271 and 325 (`at=<RX>,<RY>`, `<RX+3>,<RY>` and so on), then `curl.exe "http://127.0.0.1:<PORT>/api/control?action=camera&x=<RX+7.5>&y=<RY>&zoom=14"`: at 0 the red front and the arrow pointing down; at 35 red front and orange right end, arrow down and to the left; at 90 only the orange right end, arrow left; at 180 only the blue back, arrow up; at 271 the green left end and a red sliver; at 325 green left end and red front, arrow down and to the right.
2. Teleport Bob out of view, then `curl.exe "http://127.0.0.1:<PORT>/api/state?what=uprights"`: `itemDrawCalls` is 6, plus at most two for each tree that stands among a box's strips and overlaps it.
3. Kill all but one box and spawn one at turn 45 on bare ground, its centre at BX2,BY2. Its high end is the west end. Teleport Bob just in front of it (`curl.exe "http://127.0.0.1:<PORT>/api/dev/teleport?colonist=<BID>&to=<BX2-0.42>,<BY2+0.4>"`) and pause at once (`...control?action=pause`): Bob draws over the box's red front.
4. Resume, teleport Bob behind the high end (`to=<BX2-0.42>,<BY2-0.85>`), pause: the box draws over his legs.
5. The same at the low end: in front (`to=<BX2+0.42>,<BY2+0.85>`) Bob draws over the orange end; behind (`to=<BX2+0.42>,<BY2-0.4>`) the box draws over him.
6. Move Bob away. Spawn a box at turn 0 with its centre at `<BX2-0.5>,<BY2+1.05>`: it draws over the 45 degree box's front. Kill it and spawn one at `<BX2-0.7>,<BY2-0.95>`: the 45 degree box draws over its front.
7. With Bob walking among the six boxes of step 1, read `what=uprights` a few times: `itemDrawCalls` rises by at most the number of boxes he sorts among, never more.
8. Move the camera so a turned box stands half across the left, right, and bottom edges of the screen in turn: the part on screen draws every time; nothing pops in as the camera moves.

Steps 9 to 12 start from a box spawned at turn 35 on bare ground, its centre SX,SY, and the camera on it at zoom 25 (`...control?action=camera&x=<SX>&y=<SY>&zoom=25`).

9. Look at the box: a small white dot shows in each corner of every side it shows.
10. Read `what=uprights`: `viewLevels` lists the boxes at `pxPerMeter` 80.
11. Zoom to 3: the dots are gone, the letters stay, and `viewLevels` reads 24.
12. Zoom to 1: the letters are gone too, `viewLevels` reads 8, and no box is missing.

Steps 13 and 14 start with the camera on SX,SY at zoom 14. The middle of the window is half the `window` size from `what=camera`.

13. Click the middle of the window: the selection panel reads TestPartsBox, Placed, and a yellow outline follows the turned box's top and the sides it shows.
14. Click 160 pixels right of the middle of the window, on bare ground: the selection clears.

Step 15 starts with a second box spawned at turn 0 at `<SX+0.6>,<SY+0.7>`, south of the first and overlapping it on the screen, and the camera on `<SX+0.3>,<SY+0.35>` at zoom 25.

15. Click the middle of the window: the box at turn 0, drawn in front there, is selected, not the 35 degree box behind it.

Step 16 starts with the 45 degree box of step 3 selected by a click on its top and Bob teleported in front of its high end as in step 3.

16. Pause (`...control?action=pause`): Bob draws over the outline where he stands in front of the box, and the rest of the outline draws over the ground and the box.

Step 17 starts with game time stopped (`...dev/time?speed=0`; `action=pause` would hold the click too) and the camera at zoom 14 on Bob's `x` and `y` from `what=colonists`.

17. Click the middle of the window, on Bob: Bob is selected and outlined as before.
18. `curl.exe -i "http://127.0.0.1:<PORT>/api/dev/spawn?def=TestPartsBox&at=<RX>,<RY>&turn="`: HTTP 400 saying `turn=''` is not a number.

Steps 19 on start with game time running again (`...dev/time?speed=1`).

19. Kill every box and start placing a `TestPartsBox` over open ground: a see-through box follows the pointer, red front and arrow down, turn 0.
20. Press E twice: the ghost turns clockwise to 30, front and orange right end showing.
21. Press Q: 15.
22. Hold Alt and press E: 16. Let go and press E: 30.
23. Press on the ground and drag 100 px right: the ghost stays at the press and turns its red front to the pointer, 270.
24. Release: nothing is placed, the ghost keeps 270 and follows the pointer again. Click at the pointer: the box is placed there at 270, and the ghost stays to place another. Press Esc.
25. Start placing again: the ghost starts at 270.
26. With the 20 degree wall built, hold the ghost 1 m south of its middle and press E round: it stops at 20, 110, 200 and 290 among the 15 degree steps.
27. Drag to within 7.5 degrees of one of those four: the turn snaps to it.
28. Turned square to the wall, bring the long side within 12 pixels of the face (0.15 m at zoom 10): it jumps flush against the face.
29. Move the pointer along the wall: the ghost stays flush.
30. Hold Alt and drag: the turn follows the pointer with no snap.
31. Under Alt, turned parallel to the wall: it still slides flush.
32. Press on the ground, drag onto the HUD and release there, then move over the ground: the ghost follows the pointer and doesn't turn.
33. Press on the ground and right-click while holding it, then release the left button: placement ends and nothing is selected.
34. Order Bob to `-49,-1`, past the box on a straight line through it: he walks round it, never through it.
35. Order him back to `-55,-1`: he walks round it again.
36. Start placing a `TestPartsBox`: its ghost follows the pointer.
37. Press E until `what=placement` reads `turnDegrees` 0: the ghost's red front faces down.
38. Move the pointer onto the box at `-51.7,-1`: the ghost reads red with "Overlaps an item" beside it (`what=placement` `valid` false, `reason` "Overlaps an item").
39. Move it onto the crate's target at `-44.7,3.5`: red with "Overlaps an item".
40. Move it across the built wall at `-43.5,-1`: red with "A wall is in the way".
41. Move it in front of the bench at `-52,3.6`: red with "Too close".
42. Move it to `-52,4.6`, past the bench's clearance: no label, `valid` true.
43. At zoom 5 (the flush slide's reach is in screen pixels, 0.3 m there; a much closer zoom doesn't catch from here), move it to `-52,4.35`: it slides to `-52,4.15`, flush against the clearance's edge, and stays valid.
44. Move it to `-50.75,3`: it slides to `-50.6,3`, flush beside the bench's body, and stays valid.
45. Press Esc: placement ends.
46. Pick Wall in the Build menu: the wall tool is active (`what=drawing` `tool` `wall`). Press H to fold the key guide, which otherwise covers clicks.
47. Click `-47,3.5` on the foundation: one point placed.
48. Move the pointer to `-43.5,3.5`, through the crate's target: the band reads red with "an item or its clearance is in the way" (`what=drawing` `status.valid` false).
49. Click there: no point is added (`status.pointCount` 1).
50. Press Esc: the point is dropped (`status.pointCount` 0).
51. Click `-55,3.6`: one point placed.
52. Move the pointer to `-49,3.6`, through the bench's clearance and clear of its body: red with the same reason.
53. Click there: no point is added (`status.pointCount` 1).
54. Press Esc until the wall tool closes (`tool` `none`).
55. `spawn?def=TestPartsBox&at=-51.8,-1&n=1&scatter=0`, into the box: a 400 naming "Overlaps an item".
56. `spawn?def=TestPartsBox&at=-52,3.6&n=1&scatter=0`, into the bench's clearance: a 400 naming "Too close".
57. Start placing `TestPartsAreas` (`curl.exe "http://127.0.0.1:<PORT>/api/dev/place?def=TestPartsAreas"`) and hold the pointer over open ground: under the see-through box lie its blue `front`, `side` and `back` use areas, each named on a dark plate, its clearance hatched with a dashed edge, and its collider in cyan.
58. Press E: the box and its overlays turn together.
59. Move the pointer onto a tree trunk: the box and every overlay turn red, with the reason beside it.
60. Press Esc: placement ends.
61. `package?def=TestPartsAreas&at=<RX>,<RY>&target=<RX+4>,<RY>&turn=30`: the target shows a see-through box with the same overlays, turned 30.
62. `package?def=TestPartsAreas&at=<RX>,<RY>&target=<RX+8>,<RY>&turn=120`: a second target shows its box and overlays turned 120, the first unchanged.
63. Watch Bob: he carries the materials to the bench and crafts standing in front of it, on the arrow's side, never behind it or at its ends (`what=colonists` `x`,`y` within 1.1 m in front of `<UY>` and 0.6 m either side of `<UX>`).
64. `what=stations`: the bench has `"blocked":false` and `"use":"usable"`.
65. `walls?pts=<UX-1.5>,<UY+0.7>;<UX+1.5>,<UY+0.7>&host=0&built=1`, a wall across the strip: an orange badge with an exclamation mark stands above the bench, clear of its top.
66. Read the toasts: one reads "Test parts station blocked" with "Nowhere to stand." A craft already under way finishes first.
67. `what=stations`: `"blocked":true`, `"use":"blocked"`, and its job still listed.
68. Click the bench: its panel opens with "Blocked: nowhere to stand" first, then what to do about it in a plain sentence.
69. Click Open Crafting Menu: Add to Queue is disabled, with "Blocked: nowhere to stand" by it.
70. Press Esc: the dialog closes.
71. Open Tasks: the bench's craft row reads "Blocked: nowhere to stand - move what is in the way", any feeder row it shows reads "Blocked: nowhere to stand - needs 1" (none while the bench already holds what the craft needs), and Bob does other work.
72. Wait half a minute: no second toast.
73. Click the wall: its panel opens.
74. Click Demolish segment: once Bob has torn the wall down, the badge and the panel note go, no toast shows, and Bob goes back to crafting (`what=stations` `completed` rises).
75. `spawn?def=TestPartsBox&at=<UX>,<UY+0.75>&n=1&scatter=0`, into the bench's strip: a 400 naming "Blocks another item".
76. `walls?pts=<UX+4>,<UY+0.7>;<UX+6>,<UY+0.7>&host=0&built=1`: a second wall, 4 m east.
77. `spawn?def=TestPartsStation&at=<UX+5>,<UY>&n=1&scatter=0&turn=0`, its strip across that wall: a 400 naming "No room to use it".
78. `spawn?def=TestPartsStation&at=<UX+5>,<UY>&n=1&scatter=0&turn=180`, its strip facing away from the wall: placed.
79. `spawn?def=TestPartsCrate&at=<UX>,<UY+4>&n=1&scatter=0&turn=0` (a crate used from a rectangle off its left side or a circle off its right): placed, `what=storage` `"use":"usable"`.
80. `walls?pts=<UX-0.65>,<UY+3.4>;<UX-0.65>,<UY+4.6>&host=0&built=1`, splitting the left area: `what=storage` still `"use":"usable"` (the circle is free), no badge.
81. `walls?pts=<UX+0.75>,<UY+3.4>;<UX+0.75>,<UY+4.6>&host=0&built=1`, splitting the circle: `"use":"blocked"`, the badge over the crate, and a toast.
82. `reveal?on=0`: the ground nobody has seen goes dark.
83. `place?def=TestPartsStation`: the ghost follows the pointer.
84. Press E until the arrow on its top points away from the explored ground.
85. Move the pointer to the edge of what has been seen, the ghost's body on seen ground and its strip on unseen ground: the ghost is red and `what=placement` `reason` is "Use area unexplored".
86. Press Esc: placement ends.
87. `reveal?on=1`.
88. `place?def=CraftingArea` and hold the pointer at PX,PY: a see-through patch of earth follows it, the grass showing through, a broken circle scratched in it, a stone chopper and a stick by its rim, no part outline, its blue use area over the circle and no cyan collider.
89. Press E twice: `what=placement` reads `turnDegrees` 30.
90. Click: `what=placement` lists the CraftingArea at 30, `"use":"usable"`, and still reads `placing`, `def` `CraftingArea`.
91. Leave the pointer where it is, on the first one's centre: the ghost is red, "Overlaps an item".
92. Move it 0.75 m west, half over the first: still "Overlaps an item".
93. Move it 1.6 m west of the first's centre, clear of it: valid. Press Esc.
94. `place?def=StorageBox` and hold it at `<PX+2.5>,<PY>`: a see-through chest under a thin lid, the clasp on its front, its blue use area all round it, no clearance, the collider in cyan.
95. Press E three times and click: placed at 45, its front and right end showing. Press Esc.
96. `place?def=StorageBox` and hold it on the Crafting Area's centre: red, "Overlaps an item" (a body may not lie on a flat item). Press Esc.
97. `place?def=Shelf` and hold it at `<PX+5>,<PY>`: an open frame with three boards across its front, its use area and its hatched clearance both running 0.75 m out from its front face.
98. Press Q twice and click: placed at 330. Press Esc.
99. `ground?pts=<PX>,<PY>;<PX+2.5>,<PY>;<PX+5>,<PY>`: the patch reads `valid` true (colonists walk over it), the box and the shelf `valid` false.
100. `teleport?colonist=<BID>&to=<PX+2.5>,<PY>`: a 400 naming a placed obstacle.
101. `give?material=Wood&n=10&where=colonist&slot=hands`: Bob carries it to the Storage Box and `what=storage` shows Wood 10 in it. `what=colonists` `task.standPoint` may be on any side of the box.
102. `give?material=SmallStone&n=2&where=loose&at=<PX-1>,<PY-2>`, and the same with `Stick` and `PlantFiber`, `n=1`: three loose piles beside the patch.
103. `craft?recipe=Recipe_AxePrimitive&n=1&at=<PX>,<PY>`: the job leaves `what=stations` and an AxePrimitive lies beside the patch, none on Bob, who may carry it in to the shelf from there (the craft is 6 game hours, 6 real minutes at speed 1).
104. `give?material=Stick&n=8&where=loose&at=<PX-1>,<PY-2>` and `give?material=PlantFiber&n=3&where=loose&at=<PX-1>,<PY-2>`: two more loose piles.
105. `craft?recipe=StorageBox&n=1&at=<PX>,<PY>`: a second StorageBox appears in `what=storage` a metre or so off the patch, installed, its body clear of the patch.
106. `spawn?def=TestTallBox&at=<PX+4>,<PY+3>&n=1&scatter=0&turn=30`: a box 2 m tall with the stencil on every side it shows, its 1.2 m square footprint centred on the spawn point.
107. `time?speed=0`.
108. `camera&x=<PX+3>&y=<PY>&zoom=3`: 24 px/m, the reference density, which the build counts below assume.
109. Read `what=uprights` `viewBuilds` (VB).
110. `package?def=StorageBox&at=<PX+1>,<PY+4>&target=<TX>,<TY>&turn=60`: a crate at the spot, and at TX,TY a see-through Storage Box turned 60, its front and right end showing.
111. `what=uprights`: `viewBuilds` is VB+1 (the ghost's view), or up to VB+3 when the crate and the box standing on it had no view yet.
112. `time?speed=1` and wait until `what=placement` lists a StorageBox at TX,TY at `turnDegrees` 60: Bob has carried the crate there and installed the box, drawn whole, the see-through ghost gone. He lifts the crate from beside it, off its lid, whichever side he comes from.
113. `what=uprights`: while Bob carries the crate `viewBuilds` rises, the crate turning with him, but setting it down and installing add none: the same reading as `action` shows `place_packaged` and once the box is listed.
114. `place?def=TestPartsBox`: placing starts, at the turn last used for it.
115. `input?ev=move,<window centre>`: the ghost follows the pointer.
116. Read `viewBuilds` (VG).
117. Press E five times, one key a request: `viewBuilds` is VG+5, one build a turn, less one for each of the five turns passed that a TestPartsBox already stands at (`what=placement` lists each with its `turnDegrees`).
118. `camera&x=<PX+3>&y=<PY>&zoom=10`: 80 px/m, not the reference.
119. Read `viewBuilds` a second later: one more than at step 117, the ghost's finer level.
120. Read `viewBuilds` again three seconds later: unchanged, the ghost held still builds nothing more.
121. Press Esc: placement ends.
122. `camera&x=<PX+3>&y=<PY+1>&zoom=8`: the items fill the middle of the view.
123. Take a screenshot.
124. In the `view.xml` the game loaded, set the `<faceTone>` anchor at `bearingDegrees="180"` to `tone="0.1"`.
125. `view-config`: it answers `"changed":["faceTone anchor"]`.
126. Take a screenshot: the sides facing down the screen (the fronts of items at turn 0) are much darker, sides facing squarely left or right are as before, the tops are as before, and every item is still there.
127. Set `heightRatio` to 0.6 in that file.
128. `view-config`: `"changed":["heightRatio"]`, and every item stands taller on the screen, none missing.
129. Set `depthStripWidthMeters` to 0.3 in that file.
130. `view-config`: a 400 naming `depthStripWidthMeters`, a key taken only at an asset load, and saying to restart the game; the items unchanged.
131. Set `depthStripWidthMeters` back to 0.25 in that file.
132. Set that anchor's `tone` to `dim` in that file.
133. `view-config`: a 400 naming the anchor's `tone`; the items unchanged.
134. Copy the shipped `view.xml` back over the one the game loaded.
135. `view-config`: `changed` names `heightRatio` and `faceTone anchor`, and the items look as at step 123.
136. `ui/lint` reads `"count":0`.
137. Exit the game.
138. Launch again and set up as in the Workbench preconditions.
139. `ground?pts=<CX>,<CY>;<CX+4>,<CY+2>;<CX+6>,<CY>;<CX+10>,<CY+4>;<CX+10>,<CY+3.1>;<CX+10>,<CY+4.9>;<CX+9.3>,<CY+4>;<CX+8>,<CY-2>;<CX+8>,<CY-3.5>;<CX+2>,<CY+4>;<CX+5>,<CY+6>;<CX-4>,<CY+3>` (the turn-90 bench of step 172 among them: its ends and its strip): every point reads `valid` and `buildableNow` true; if one doesn't, move CX,CY and read again.
140. `spawn?def=CraftingArea&at=<CX>,<CY>&n=1&scatter=0`: placed (a 400 naming "Not buildable ground" means its 1.5 m circle reaches something step 139 missed: move CX,CY a metre and go back to 139).
141. Click the Crafting Area, then Open Crafting Menu: Primitive Axe, Storage Box and Workbench are listed, Workbench needing 6 Wood, 4 Stick and 4 Plant Fiber, and no Shelf. Storage Box's work time reads "30 min" and Workbench's "4 hours".
142. Press Esc: the dialog closes.
143. `craft?recipe=Shelf&n=1&at=<CX>,<CY>`: a 400 saying a Shelf is made at a Workbench and none is installed.
144. `package?def=Workbench&at=<CX+4>,<CY+2>`, no target: a crate at the spot, waiting to be placed.
145. `craft?recipe=Shelf&n=1&at=<CX+4>,<CY+2>`: the same 400; the crate is no station.
146. `time?speed=0`, then `camera&x=<CX+4>&y=<CY+2>&zoom=20`.
147. Click the crate where it is drawn (a click on the ground point under a canopy picks the tree): the panel reads Workbench, "Packaged (ready to place)", with a Place button and no Open Crafting Menu.
148. Click Place and move the pointer to `<CX+6>,<CY>` (WX,WY): a see-through Workbench at turn 0 with its use area and hatched clearance, `what=placement` `valid` true.
149. Click: placement ends and a see-through bench waits at WX,WY.
150. `time?speed=1`, and keep it at 1 through step 159: Bob carries the crate there and sets it up; `what=placement` lists a Workbench at WX,WY, turn 0, `"use":"usable"`.
151. Look at it: a timber top of three split slabs on four squared posts, lashed with fiber at each end, a stick rail under its front, a billet, a stone chopper and a mallet drawn on the top. The front, facing down the screen, is a clearly darker timber than the top.
152. `give?material=Stick&n=10&where=loose&at=<WX-1>,<WY+2>`: a pile beside the bench.
153. `give?material=PlantFiber&n=5&where=loose&at=<WX-1>,<WY+2>`: a second pile.
154. `craft?recipe=Shelf&n=1&at=<WX>,<WY>`: queued.
155. Poll `what=colonists` about once a second while he works, at speed 1 (the craft is 40 game minutes, about 40 s): he carries the materials to the bench, and while `task.reason` reads "Crafting Shelf" he stands at the middle of its front, whichever side he walked up from (`x` within 0.1 m of WX, `y` between WY+0.37 and WY+1.07).
156. Wait: a Shelf crate comes out beside the bench, clear of its strip, and stays a crate (in `what=placement` a Shelf with no `useAreas`); the bench still reads `"use":"usable"`.
157. Click the Shelf crate where it is drawn: the panel reads Shelf, "Packaged (ready to place)", with a Place button.
158. Click Place and move the pointer to `<CX+5>,<CY+6>`: a see-through Shelf, `what=placement` `valid` true.
159. Click: Bob carries the crate there and sets the Shelf up; `what=placement` lists it with its `useAreas`.
160. Click the bench, then Open Crafting Menu: the recipes are Shelf (10 Stick and 5 Plant Fiber, work time "40 min"), Straw Bed, Wooden Chair, and Loom.
161. Press Esc: the dialog closes.
162. `give?material=Wood&n=6&where=loose&at=<CX-1>,<CY-2>`: a pile beside the Crafting Area.
163. `give?material=Stick&n=4&where=loose&at=<CX-1>,<CY-2>`: a second pile.
164. `give?material=PlantFiber&n=4&where=loose&at=<CX-1>,<CY-2>`: a third pile.
165. `craft?recipe=Workbench&n=1&at=<CX>,<CY>`: Bob hauls the piles to the patch and crafts.
166. Wait (the craft is 4 game hours, 4 real minutes at speed 1): a Workbench crate comes out a short way off the patch, not on it, and stays a crate (in `what=placement` a Workbench with no `useAreas`); compare its x,y with CX,CY: more than 1 m apart.
167. Click the Workbench crate where it is drawn: the panel reads Workbench, "Packaged (ready to place)", with a Place button.
168. Click Place and move the pointer to `<CX-4>,<CY+3>`: a see-through Workbench at turn 0, `what=placement` `valid` true.
169. Click: Bob carries the crate there and sets it up; `what=placement` lists a second Workbench, `"use":"usable"`.
170. `place?def=Workbench`, hold the pointer over open ground and press E twice: the see-through bench turns to 30, its use area and clearance turning with it.
171. Press Esc: placement ends.
172. `spawn?def=Workbench&at=<CX+10>,<CY+4>&n=1&scatter=0&turn=90` (VX,VY): placed, `what=placement` lists its use area west of it, x from VX-1.07 to VX-0.37.
173. `give?material=Stick&n=10&where=loose&at=<VX-2>,<VY+1>`: a pile.
174. `give?material=PlantFiber&n=5&where=loose&at=<VX-2>,<VY+1>`: a second pile.
175. `craft?recipe=Shelf&n=1&at=<VX>,<VY>`: Bob works standing west of the bench, on its front side (`x` between VX-1.1 and VX-0.35, `y` within 1 m of VY).
176. `spawn?def=StorageBox&at=<VX-0.72>,<VY>&n=1&scatter=0&turn=90`, into the bench's strip: a 400 naming "Too close", the bench's clearance keeping the box out.
177. `spawn?def=StorageBox&at=<CX+8>,<CY-2>&n=1&scatter=0`: placed.
178. `spawn?def=Workbench&at=<CX+8>,<CY-2.85>&n=1&scatter=0&turn=0`, its strip over the box: a 400 naming "Too close".
179. `spawn?def=Workbench&at=<CX+8>,<CY-3.5>&n=1&scatter=0&turn=180`, its back to the box and its strip facing away: placed.
180. `package?def=Shelf&at=<CX+2>,<CY+4>`, `time?speed=0`, and click the crate: the panel reads Shelf, "Packaged (ready to place)", with Place and no Cancel.
181. `ui/lint` reads `"count":0`.
182. Click Place, then press E three times and click `<CX-3>,<CY+6>`: a see-through Shelf turned 45 waits there. Click the ghost: the Shelf's panel opens, reading "Packaged (waiting to be installed)", with Place and Cancel, and the outline is on the crate.
183. Click Cancel: the ghost goes, the crate stays where it is, still selected, and the panel reads "Packaged (ready to place)" with no Cancel.
184. Click Place, click `<CX-3>,<CY+6>` again, and `time?speed=1`. Once Bob is carrying the crate the see-through Shelf still waits at the spot: click it, and the same panel opens, "Packaged (waiting to be installed)" with Place and Cancel, and no outline. Click Cancel: the ghost goes, he sets the crate down where he stands, and nothing is installed at the spot.
185. Click Place (the crate is still selected) and click the spot once more. Once Bob is at the spot setting it up (2 game minutes, 2 real seconds at speed 1, so `time?speed=0` as he arrives), click the see-through Shelf beside him, then Cancel, and `time?speed=1`: he finishes, and the crate is beside him, not installed.
186. Click the crate, then Place, and click the spot. As he sets it up, pause, click the ghost, Place, click `<CX-3>,<CY+4>`, and let time run: nothing is installed at the first spot, and he takes the crate to the second and sets it up there, the see-through Shelf gone once it stands.
187. `package?def=Shelf&at=<CX+2>,<CY+4>&target=<CX-3>,<CY+7>&turn=45`. As Bob sets it up, pause, click the ghost, then Place, and move the pointer over open ground: the ghost on the pointer is turned 45. Let time run without clicking: as the Shelf is installed the ghost leaves the pointer, and `what=placement` no longer reads `placing`.
188. `time?speed=0`, `give?material=Stick&n=10&where=loose&at=<VX-2>,<VY+1>`, `give?material=PlantFiber&n=5&where=loose&at=<VX-2>,<VY+1>`, `craft?recipe=Shelf&n=2&at=<VX>,<VY>`, then `time?speed=1`, and wait for `workDone` of the bench at VX,VY in `what=stations` to climb.
189. With Bob at work on it, `time?speed=0` and click the bench: the panel has Open Crafting Menu and Move.
190. Note `workDone`, click Move, then `time?speed=1`: the bench is in its crate, a see-through bench turned 90 is on the pointer, and Bob stops crafting.
191. Press Q six times and click `<CX+2>,<CY+6>`: Bob carries the crate there and sets the bench up at turn 0.
192. Read `what=stations`: the bench has its order for 2 Shelves, 10 Stick and 5 Plant Fiber in its store, and the `workDone` noted or more.
193. Wait: Bob goes on with the Shelf, `workDone` climbing from there, and one Shelf crate comes out beside the bench.
194. Click the Crafting Area, Move, and click `<CX-1>,<CY>`: Bob carries it there in a crate and sets it up, and its panel has Open Crafting Menu and Move again.
195. `time?speed=0`, `teleport?colonist=<BID>&to=2,-30`, so Bob is near enough to see both crates, `package?def=StorageBox&at=5,-28&target=0,-28`, then `package?def=Shelf&at=0,-28&target=5,-28`, and `time?speed=1`: one crate is carried aside first, then both stand at their targets in `what=placement`, neither ever set up over the other's crate.
196. `time?speed=0`, `teleport?colonist=<BID>&to=2,-36`, so he sees the sticks, `give?material=Stick&n=5&where=loose&at=0,-34`, `package?def=Shelf&at=5,-34&target=0,-34`, then `time?speed=1`: the sticks are carried off the spot, then the Shelf is set up there.
197. `time?speed=0`, `teleport?colonist=<BID>&to=2,-38`, `package?def=Shelf&at=0.4,-40&target=0,-40`, then `time?speed=1`: the crate is picked up before it is set up.
198. `time?speed=0`, `teleport?colonist=<BID>&to=-19,-30`, `package?def=Shelf&at=-20,-28&target=-15,-28`, `package?def=StorageBox&at=-14,-26.2&target=-20,-31`, then `time?speed=3`: both are set up, one right after the other, and neither crate is left lying.
199. Exit the game.
200. In a fresh game at the setup of step 107, `time?speed=0`, `foundation?pts=<BX+3>,<BY>;<BX+7>,<BY>;<BX+7>,<BY+3>;<BX+3>,<BY+3>&material=Wood&built=0`, `give?material=Wood&n=80&where=site`, `spawn?def=StorageBox&at=<BX-4>,<BY>&n=1&scatter=0`, `give?material=Stick&n=5&where=loose&at=<BX-2>,<BY+2>`, `package?def=Shelf&at=<BX>,<BY+8>&target=<BX>,<BY+12>`, then `time?speed=1`: the first colonist to take work places the shelf, and the foundation and the sticks wait for it or for the others. Exit the game.
