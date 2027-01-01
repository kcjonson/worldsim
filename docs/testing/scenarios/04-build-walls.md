# Scenario 04: Build walls on foundation

**Status:** ready  
**Last verified:** 2026-12-26, steps 1 to 10. 2026-12-25, steps 1 to 47 on the round planet, by injected input and dev verbs. 2026-12-14, regression pass over the finished behavior migration (WOR-1406). 2026-12-14, a Debug build, steps 1 to 47 by injected input and dev verbs on the dry ground now named, with step 2's wall progress not caught between polls (all four walls Built in 11 s at speed 3) and step 8 read as the creek being a channel. 2026-12-12: steps 22 to 26 and 34 to 39 by dev verbs, the walls and doors read from `what=construction`. 2026-12-04: steps 1, 2 and 4 on a built 4 m x 5 m foundation at the landing, the walls' Wood given to their sites (`give?where=site`), two colonists put inside the room first (both built the closing wall from outside and nobody ended inside), and a door blueprint on the south wall supplied and built from outside. 2026-11-30: steps 42 to 47 by dev verbs and injected input. 2026-11-30: steps 9 to 21 by injected input with every helper on and the 0.5 m step at zoom 3 (step 19's arc and degrees read from the screen). 2026-11-20: steps 22 to 33, and the loop-and-divider layout of steps 34 to 40 run as one step with the second door on the divider, on 4d104363; steps 5, 7, and 8 in part, and a variant of steps 1 to 4, on ab0f3eec

Verifies that a colonist builds all four wall segments on an existing foundation to completion,
unaided.

---

## Preconditions

Launch with `--no-settings`: the drawing steps expect the Drawing Settings at their defaults (see the note before step 9).

- A `Built` foundation exists. Either run [03-build-wood-foundation.md](./03-build-wood-foundation.md)
  first, or blueprint and instantly-complete one (8 m x 6 m from (22, 2) to (30, 8) is dry ground in the Quick Start world):

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/foundation?pts=<FX0>,<FY0>;<FX1>,<FY0>;<FX1>,<FY1>;<FX0>,<FY1>&material=Wood&built=1"
```

- Colonist has an `AxePrimitive` (needed to source wall materials):

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=hands"
```

---

## Setup

The crew lands across the river from the foundation, so put Bob on open ground beside it (`<BOB_ID>` is `colonists[0].id`):

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/teleport?colonist=<BOB_ID>&to=18,5"
```

The game starts with the camera at the landing, about 60 m from the foundation; centre it on the foundation (a world point becomes a click with [the camera view](../README.md#the-camera-view)):

```
curl.exe "http://127.0.0.1:<PORT>/api/control?action=camera&x=26&y=5&zoom=3"
```

Get the foundation `id` from state (needed for `host=`):

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=construction"
# -> construction.foundations[0].id  (note as FOUND_ID)
```

A wall's whole thickness stands on its host, so its line runs half a Standard wall's 0.2 m inside each edge:
take the foundation's corners 0.1 m in. For the precondition's 8 m x 6 m from (22, 2) to (30, 8) they are
`22.1,2.1;29.9,2.1;29.9,7.9;22.1,7.9`; the foundation's own corners answer 400 "wall off the foundation".
Blueprint walls as a closed polygon (built=0, close=1):

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/walls?pts=<FX0+0.1>,<FY0+0.1>;<FX1-0.1>,<FY0+0.1>;<FX1-0.1>,<FY1-0.1>;<FX0+0.1>,<FY1-0.1>&material=Wood&thickness=Standard&host=<FOUND_ID>&built=0&close=1"
```

Note the wall count from `?what=construction`:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=construction"
# -> construction.walls — expect 4 segments for a 4-corner polygon with close=1
```

Accelerate time:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/time?speed=3"
```

---

## Steps

1. Confirm 4 wall segments appear in blueprint state:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=construction"
# -> construction.walls.length == 4
# -> each wall: state == "Blueprint", progress == 0
```

2. Watch Bob source wood and build. Poll walls about four times a second, since a wall is mid-progress for under a second at speed 3; seeing any wall with progress between 0 and 1 while still `Blueprint` passes this step:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=construction"
# -> some poll shows a wall with 0 < progress < 1 while its state is still "Blueprint" (a Standard wall is 1 game hour a metre, 6 real s a metre at speed 3), and all end "Built"
```

3. Keep Bob's needs up every ~2 real minutes:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Hunger&value=95"
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Thirst&value=95"
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Energy&value=95"
```

4. Poll until all 4 walls are `Built`:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=construction"
# -> all walls[N].state == "Built" and walls[N].progress == 1.0
```

5. At the Quick Start river, `walls?pts=10,20;17,20&host=0&close=0&built=0` and `spawn?def=StorageBox&at=13.5,20` both answer 400 and create nothing.
6. Centre the camera on (16, 20) with `control?action=camera&x=16&y=20&zoom=3` and convert points to clicks as in [the camera view](../README.md#the-camera-view). With the wall tool held over the river at (13.5, 20), "not on buildable ground" shows beside the pointer and in the strip, and a click adds no point (`status.valid` false, `status.message` and `verdict.reason` "not on buildable ground", `status.pointCount` 0 after the click). Press Esc: `tool` is `none`.
7. On its bank, `walls?pts=19,4;19,7&host=0&close=0&built=0` and `spawn?def=StorageBox&at=20,7`, a metre east of the wall's end, both answer 200. The chain adds a fifth wall. (A storage container's body may not meet a wall's band, so `spawn?def=StorageBox&at=19,7` answers 400 "A wall is in the way".)
8. `ground?pts=13.5,20` reads `valid` false and `buildableNow` false: the river is a channel that blocks movement.

---

## Expected state

```
GET /api/state?what=construction
  -> walls.length == 4 before step 7 and 5 after it; walls[0..3] are the Setup walls, walls[4] is step 7's
  -> each of walls[0..3]: state == "Built" && progress == 1.0
  -> each of walls[0..3]: material == "Wood"
```

---

## Pass / fail

**Pass:** all 4 wall segments reach `state == "Built"` and `progress == 1.0` without manual
intervention beyond need top-ups.

**Fail:** Bob freezes or repeats "Waiting for the area to settle" — check the wall-trap recovery
regression in [../regressions.md](../regressions.md). Note `colonists[0].action` and which wall
segment has stalled (`state`, `progress`).

---

## Drawing a chain with the wall tool

Run these after the pass / fail check above: they add blueprint wall segments, which would break its every-wall-built check.

The drawing steps below expect the Drawing Settings at their defaults, which a launch with `--no-settings` gives: every helper on, Round lengths on, Show key guide while drawing on, and the Rectangle tool opening from Build > Foundation. A launch without it starts from whatever was saved.

The drawing steps below read `/api/state?what=drawing`. Their points are world points inside the built foundation (convert them to pixels with `what=camera`, [the camera view](../README.md#the-camera-view)); for the four-corner foundation of the precondition, take points a meter or more in from its edges on a foundation at least 6 m x 4 m (8 m x 6 m from (22, 2) to (30, 8) is buildable in the Quick Start world). Centre the camera on it with `control?action=camera&x=26&y=5&zoom=3`. A move out of the window is `ev=move,-5,-5`, which pauses a tool the way a real exit does.

9. Pick Wall in the Build menu, click two points on a built foundation (say (24, 4) and (28, 4)), and move the pointer out of the game's window: the band to the pointer, the marker, and its label go, and the two points and the band between them stay (`followingPointer` false, `pointer` and `snap` null, `points` still two, `status.hint` "Right-click / Enter to finish").
10. Move the pointer back over the foundation at a spot that is not the second point (say (28, 6.5)): the band follows it from the second point (`followingPointer` true), and a click places a third point (`status.pointCount` 3).
11. Double-click a fourth point (say (25, 6.5)): the chain ends, `?what=construction` lists three more wall segments, the strip reads "Click a foundation to start" (`status.hint`, `status.pointCount` 0), and no toast says the wall is too short.
12. Click (26, 5) and (27, 5), a metre apart: each places a point and the chain goes on (`status.pointCount` 2); Enter ends it (`status.pointCount` 0, one more wall segment). Press Esc: the wall tool closes (`tool` `none`).
13. Pick Wall in the Build menu, click (26, 3) and (27, 3), and press Esc: the chain ends and the tool stays (`tool` `wall`, `status.pointCount` 0); press Esc again: `tool` is `none`.
14. Open the top bar's Menu and pick Settings: the Settings screen replaces the game view, with the Drawing Settings section on it, and the game clock stays stopped.
15. Under Drawing Settings, switch Angle readout off, then on again: its switch (`drawing_angle_readout_toggle`) reads false, then true.
16. Pick Back, then Resume: `settings.angleReadout` is true.
17. Make a second built foundation east of the first, clear of its walls (`foundation?pts=33,2;41,2;41,8;33,8&material=Wood&built=1`), and centre the camera on it with `control?action=camera&x=37&y=5&zoom=3`: `?what=construction` lists it `Built`.
18. Pick Wall in the Build menu and click (35, 4) and (38, 4) inside the second foundation, leaving the pointer on the second: the two points and the band between them show in light blue, nothing red, and no "wall too short" (`status.hint` "Right-click / Enter to finish", `verdict.proposed` false).
19. Move the pointer off at an angle that is not square: an arc and the angle between the two walls show at the middle point.
20. Read the second foundation's id from `?what=construction` (the one with a corner at (33, 2), SECOND_ID) and make a built wall on it: `walls?pts=34,6;40,6&material=Wood&thickness=Standard&host=<SECOND_ID>&built=1&close=0` (inside the 8 m x 6 m foundation from (33, 2) to (41, 8)): `?what=construction` lists the wall `Built`.
21. Pick Door in the Build menu, click the wall at (37, 6), and leave the pointer there: the door shows in the wall with no red ghost and no "openings overlap", in the strip or beside the pointer (`verdict.valid` true, `reason` empty, `proposed` false: the pointer is still on the door the click placed, so a second click there would place nothing; `status.hint` "Click a wall to place").

---

## Two rooms sharing a wall

In a new Quick Start game, at speed 1 (nothing moves or meshes at speed 0). The second room reuses the first room's east wall, so that shared wall has the lower id where it meets the outer walls. Ids come from the views: the foundation's, the walls' (`walls[].id` with `x0,y0,x1,y1`), and the doors' from `?what=construction`; whether a door is open from `?what=doors` (`state`); Eve's from `?what=colonists`, by `name`. Points are world points, turned into pixels with `what=camera` ([the camera view](../README.md#the-camera-view)). Centre the camera with `control?action=camera&x=38.5&y=6.5&zoom=12`, so no destination lies under the entity panel (a right-click under the panel gives no order).

22. `foundation?pts=30,2;44,2;44,9;30,9&material=Wood&built=1`: `?what=construction` lists it `Built`; its `id` is FOUND_ID.
23. `walls?pts=35,3;38,3;38,8;35,8&material=Wood&thickness=Standard&host=<FOUND_ID>&built=1&close=1`: four walls, all `Built`.
24. `walls?pts=38,3;41,3;41,8;38,8&material=Wood&thickness=Standard&host=<FOUND_ID>&built=1&close=1`: three more, seven in all, all `Built`; the wall from (38, 3) to (38, 8) has a lower id than each of the three walls step 24 adds.
25. `opening?seg=<id of the wall from (35, 3) to (38, 3)>&type=Door&t=0.5&thickness=Regular&built=1`: a door at (36.5, 3), `Built`, and `closed`.
26. `opening?seg=<id of the wall from (38, 3) to (38, 8)>&type=Door&t=0.5&thickness=Regular&built=1`: a door at (38, 5.5), `Built`, and `closed`.
27. `colonist?at=39.5,11&name=Eve`: Eve is listed at (39.5, 11).
28. `select?colonist=<EVE_ID>`: her panel opens.
29. `control?action=pause`.
30. Click Draft (the panel shows no change while paused; the click takes effect on resume): its position is `entity_info_draft`'s `screenBounds` centre in `/api/ui/tree` times `layoutScale` from `?what=uiscale`.
31. Right-click (39.5, 5.5).
32. `control?action=resume`: the Draft click takes effect, and Eve, who has wandered a few metres since step 27, is drafted and walks to the order. Read her `x,y` until they stop changing: 38 < x < 41 and 3 < y < 8, inside the second room. On the way she passes north of the rooms (y < 3) and through both doors, each reading `open` as she goes through and `closed` after.
33. Right-click (39.5, 12): read her `x,y` until they stop changing: y > 8.5, outside the rooms, south of them; each door she passes reads `open`, then `closed`.
The same rooms drawn as one loop and a divider, which here has the higher id:

34. Start a new Quick Start game and centre the camera as above.
35. Run step 22's `foundation` command in this game: `?what=construction` lists it `Built`; its `id` is FOUND_ID.
36. `walls?pts=35,3;41,3;41,8;35,8&material=Wood&thickness=Standard&host=<FOUND_ID>&built=1&close=1`: four walls, all `Built`.
37. `walls?pts=38,3;38,8&material=Wood&thickness=Standard&host=<FOUND_ID>&built=1&close=0`: seven walls, all `Built`; the divider splits the north and south walls at x = 38, and the divider from (38, 3) to (38, 8) has the highest id.
38. `opening?seg=<id of the north piece from (35, 3) to (38, 3)>&type=Door&t=0.5&thickness=Regular&built=1`: a door at (36.5, 3), `Built`, and `closed`.
39. `opening?seg=<id of the divider from (38, 3) to (38, 8)>&type=Door&t=0.5&thickness=Regular&built=1`: a door at (38, 5.5), `Built`, and `closed`.
40. Run steps 27 to 32 in this game: after step 32, Eve's `x,y` read 38 < x < 41 and 3 < y < 8, inside the second room, each door reading `open` as she goes through and `closed` after.
41. Right-click (39.5, 7.85), 5 cm in from the south wall's inner face: Eve walks to it and her `x,y` stop changing with y between about 7.47 and 7.59 (she stops within 0.1 m of the point where her disc clears the wall, 0.42 m from its centre line).

**Pass:** steps 22 to 41 read as written. **Fail:** Eve stops anywhere else after step 32 or 40, for instance against the outside of the south wall near (38, 8.4), or `?what=colonists` never shows her inside the second room; or after step 41 she stands at y 7.600 exactly, pressed against the wall's clearance short of the point and never arriving.

---

## A wall along an edge a trunk reaches over

In a new Quick Start game. Time is held at speed 0 from step 42 until the wall is committed in step 44, so Bob cannot fell the maple before the wall meets it (injected input works at speed 0). Step 42 spawns a mature maple at (36.10, 13.18), its trunk about 0.1 m over the edge x = 36 of the foundation below, and another at (36.93, 10.18), its trunk about 0.7 m clear of that edge. It runs for a second after the two are spawned, so the nav mesh takes them in. Centre the camera with `control?action=camera&x=34&y=13&zoom=3`. Points are world points, turned into the pixels `/api/input` takes with `what=camera` ([the camera view](../README.md#the-camera-view)).

42. `time?speed=0`, teleport Bob to (28, 14), give him an axe as in the preconditions, and `spawn?def=Flora_TreeMaple&at=36.1,13.18` and `spawn?def=Flora_TreeMaple&at=36.93,10.18`; run a second (`time?speed=1`, then `speed=0`); `foundation?pts=30,10;36,10;36,16;30,16&material=Wood&built=0`: `?what=construction` lists it with `phase` `Clearing`, and `ground?pts=36.1,13.18` reads `valid` false (the first maple).
43. Pick Wall in the Build menu: click `build_dropdown`, then `build_menu_wall` (its `screenBounds` in `/api/ui/tree` times `layoutScale`; see [Driving a drawing tool](../README.md#driving-a-drawing-tool)). Click (35.95, 10.3), and move the pointer to (35.95, 15.7): `?what=drawing` reads `points` [(35.898, 10.102)] and `snap.point` (35.898, 15.898), and the segment is valid (`status.valid` true, `status.message` empty, `wall.hostFoundation` the foundation's id).
44. Click, then Enter: `?what=construction` lists one wall, `Blueprint`, progress 0. Then `give?material=Wood&n=80&where=site`: it answers `added` 75 of 80 with the shortfall "no build site needs more Wood", since no site needs more.
45. `time?speed=3`, then every few seconds read `?what=construction` and, after it, `ground?pts=36.1,13.18`: at the first poll where the foundation's `phase` is no longer `Clearing`, the spot already reads `valid` true (Bob felled the first maple to clear the site) and the wall's `progress` is still 0.
46. The wall stays `Blueprint` at progress 0 until the foundation is `Built` (36 m2, 30 game hours of work, about 3 real minutes at speed 3), then Bob builds it (about 6 game hours, 35 real s), and it ends `Built`.
47. `ground?pts=36.93,10.18` still reads `valid` false: the second maple, its trunk clear of the edge, was not felled for the site.

**Pass:** steps 42 to 47 read as written. **Fail:** step 43 reads "not on buildable ground", the wall is built with the first maple standing, or the second maple is gone.

---

## Notes

The crew lands across the river from every point here; repeat the teleport in Setup after each new game.

`walls` defaults to `built=1` (instant); always pass `built=0` explicitly when you want a
blueprint that the colonist builds. Omitting it silently skips the scenario.

`close=1` adds a closing segment between the last and first point. For a 4-corner polygon this
produces 4 segments. For a 3-corner (triangle) footprint it produces 3.

Steps 32 and 40 depend on what Eve has seen. A door is known only once it is itself seen or touched, and a wall as soon as any of it is, so a colonist who has wandered down both the west and the east side of the rooms knows both north walls without the door in them, and answers "no known way" to step 31's order: correct for what she knows. That is why steps 29 to 32 draft her a few seconds after she spawns, before she wanders far; drafted, she must get in, and anything else is a fail. With the doors shut she sees the divider and its door only once inside; a wall she doesn't know of doesn't stop her planning a way.

On-water and off-navmesh wall placements are refused with the same error as foundations; see
[../regressions.md](../regressions.md).
