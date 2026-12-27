# Scenario 03: Build wood foundation over trees

**Status:** ready  
**Last verified:** 2026-12-25, steps 33 to 61 on the round planet, by injected input (44 and 53 are person-only and were not run). 2026-12-19, steps 1 and 4 on site marks (WOR-1476): a 3 m foundation at (-16, -32) over two spawned bushes, both marked for the site, `mark?clear=1` leaving them, cleared by Bob and the site on to construction; a 4 m foundation at (-22, -38) over an oak and two bushes, cleared, then a bush spawned in it while `AwaitingMaterials`, marked at once, the Wood held at 29 of 32 until Bob cleared it, and building started after. 2026-12-14, regression pass over the finished behavior migration (WOR-1406). 2026-12-04, steps 1, 3, 5 and 7 on the site clear chain with two colonists each given an axe, on a 4 m x 4 m footprint at the landing (-31, -27) to (-27, -23) over four oaks (each took his own, the second with his arms full of the first's wood) and on three 2 m sites over one tree each (one colonist cut it, the other wandered); step 1's task list text and card read in the game, with Bob selected and the task list open. 2026-12-04, steps 1, 3, 5 and 7 with four colonists on a 4 m x 5 m footprint at the landing (-24, -24) to (-20, -19), each given an axe, half its Wood given to the site and the rest cut and carried in, built by three of them at once. 2026-12-04, steps 10 and 11 on a foundation made built with `/api/dev/foundation?built=1` in place of step 8's (Demolish pressed on its panel; the Tasks row and its share read from `/api/ui/tree`, the dossier's Known work list not looked at). 2026-11-30, steps 12 to 16 by injected input at the default zoom 3 with every helper on (the 0.5 m step: `snap.point` (44, 7), `4 m x 3 m`). Steps 1 to 11 rely on the 2026-11-20 run at (18, 7) to (21, 10) and X=26, Y=1.5, which did not see step 4 (the cleared trees' logs covered all 18 Wood), step 2 with a generated bush, or step 8's packaged storage container; steps 17 to 61 rely on the earlier 2026-11-20 run (44 and 53 are person-only and were not run).

Verifies the full foundation construction lifecycle: a colonist clears on-footprint trees, chops
for materials, and builds a `Wood` foundation to completion, unaided, without freezing.

---

## Preconditions

Launch with `--no-settings`: the drawing steps expect the Drawing Settings at their defaults (see the note before step 12).

Colonist has an `AxePrimitive`. Either run [01-craft-axe-and-box.md](./01-craft-axe-and-box.md)
first, which leaves one by the Crafting Area for him to take when he goes to fell, or give the axe directly:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=hands"
```

---

## Setup

Put Bob on open ground beside the site (`<BOB_ID>` is `colonists[0].id`):

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/teleport?colonist=<BOB_ID>&to=-10,-36"
```

Choose a ~3x3 area near him with at least one or two trees and a berry bush
(`Flora_BerryBush`) standing on it: at the Quick Start landing (-15, -37) to (-12, -34) holds two trees
(`/api/dev/flora?rect=-15,-37,-12,-34` reads `"trees":2`), and
`spawn?def=Flora_BerryBush&at=-13.5,-34.5` adds the bush. A tree or bush placed with `/api/dev/spawn` blocks the footprint and is cleared the same way
as world-generated ones. Note the corner coordinates as `FX0,FY0` and `FX1,FY1`.

Blueprint the foundation (built=0 queues the colonist to build it):

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/foundation?pts=<FX0>,<FY0>;<FX1>,<FY0>;<FX1>,<FY1>;<FX0>,<FY1>&material=Wood&built=0"
```

Note the foundation `id` from `?what=construction` for later assertions:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=construction"
# -> construction.foundations[0].id  (note as FOUND_ID)
```

Accelerate time:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/time?speed=3"
```

---

## Steps

1. Poll construction until the phase moves through `Clearing`. The site marks each tree and bush on its footprint
   (`?what=marks` lists one mark each, `"player":false` and the foundation's entity in `"regions"`), and Bob fells the
   trees; they disappear (one action each). With Bob selected and the task list open (T), it reads
   "Selected: Clearing Oak Tree from build site" (the tree's own label), the action line "Harvest (N%)", and his card
   "Chopping" (a bush's reads "Harvesting"). `mark?clear=1` answers `"count":0` and leaves the site's marks listed:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=construction"
# -> foundations[0].phase == "Clearing"  (initial)
curl.exe "http://127.0.0.1:<PORT>/api/state?what=marks"
# -> one mark per tree and bush on the footprint, "player":false, "regions":[<the foundation's entity>]
# -> wait until phase != "Clearing"; ?what=marks then lists no tree or bush
```

2. The berry bush on the footprint is cleared too: it disappears after one harvest (it doesn't
   regrow in place), even when Bob's arms are already full of wood, and no berries are delivered
   to the site. Use a bush the world generated, not a spawned one, and look at the screen
   (`control?action=camera&x=<bush x>&y=<bush y>&zoom=8`, then a screenshot): the bush is no
   longer drawn once the phase leaves `Clearing`, and none is drawn on the built foundation:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=construction"
# -> foundations[0].delivered never has a "Berry" key
```

3. Phase moves to `AwaitingMaterials`. Bob chops nearby trees and provisions wood:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=construction"
# -> foundations[0].phase == "AwaitingMaterials"
# -> foundations[0].delivered.Wood increases over time
```

4. Watch a fell during `AwaitingMaterials` that leaves a heap of logs at the stump: Bob's next trip is to that heap, not to another tree, and he carries it to the site (`delivered.Wood` rises) before he cuts again.

   While it is still `AwaitingMaterials`, `spawn?def=Flora_BerryBush&at=<a point on the footprint>`: within a second
   `?what=marks` lists the bush with the foundation in its `"regions"`, the phase stays `AwaitingMaterials`, a colonist
   cuts it ("Clearing Berry Bush from build site"), and the bush is gone before the phase moves on.

   On a foundation 8 m or more across with Wood lying outside it, each colonist puts his Wood down just inside the edge
   he comes to, not at the middle (`?what=colonists`, his place as his action reads "deposit").

5. Phase moves to `UnderConstruction` once materials are delivered. Bob builds:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=construction"
# -> foundations[0].phase == "UnderConstruction"
# -> foundations[0].progress increases toward 1.0
```

   While it is `UnderConstruction`, put Wood in a builder's hands (`give?material=Wood&n=9&where=colonist&slot=hands&at=<his place>`)
   and `teleport` him to the middle of the site: the Wood goes down outside the footprint, not on it.

6. Keep Bob's needs up every ~2 real minutes:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Hunger&value=95"
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Thirst&value=95"
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Energy&value=95"
```

7. Poll until foundation is `Built` at `progress == 1.0`:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=construction"
# -> foundations[0].state == "Built"
# -> foundations[0].progress == 1.0
```

   Screenshot the built foundation: it sits on bare ground, with no bush, grass tuft or stone
   drawn on it.

   With a pile of Small Stone on the footprint before it was drawn: `?what=marks` lists a `carry_off` mark on it, a colonist
   reads "Clearing Small Stone from build site", lifts it, walks past the nearest edge and sets it down there. The phase stays
   `AwaitingMaterials` until he has, nothing on the site jumps, and wood he had no hands for lies where its tree stood
   until it is delivered.

8. Blueprint an L-shaped foundation beside the first (six points: an 8 m square with its south-east
   quarter cut away, `pts=X,Y;X+8,Y;X+8,Y+4;X+4,Y+4;X+4,Y+8;X,Y+8`), placed so a tree stands in the
   notch (`X+6,Y+6`) and grass grows there (at the Quick Start landing X=-19, Y=-30 puts two maples at about (-13, -24) in the notch, and four trees on the floor). Bob does not clear the notch's tree (no "Clearing ...
   from build site" for it), the site leaves `Clearing` with it standing (he may still cut it later
   for Wood, as any tree), and once built the notch's grass is still drawn while the floor is bare. A packaged storage container (one not yet placed) lying on its floor before the blueprint was drawn is
   listed as a `carry_off` mark; a colonist reads "Clearing Storage Box from build site", carries it past the edge and sets it
   down, and building starts only then. Turn Clear site off for him while he carries it over the floor: he puts it down where he
   stands, and the `carry_off` mark is on it there. One lying in the notch has not moved. A pile of Small Stone on its floor is carried off; one in the notch stays.

9. With the site built, give Bob an armful of wood (`/api/dev/give?material=Wood&n=10&where=colonist&slot=hands`): if no storage container in the world still takes Wood, the next time he wanders he puts it down as a heap where he stands (`colonists[0].hands` empties, no deposit anywhere); if a storage container does take Wood, he carries it there instead.

10. Once the L-shaped foundation from step 8 is built, select it and press Demolish foundation: the Tasks panel shows one "Deconstruct structure" row reading "Deconstructing - Bob (N%)", N rising, and Bob's dossier Tasks tab lists the same row under Known work.

11. When Bob finishes (the L-shaped foundation leaves `?what=construction`), the row leaves the Tasks panel and the Known work list.

The drawing steps expect the Drawing Settings at their defaults, which a launch with `--no-settings` gives: every helper on, Round lengths on, Show key guide while drawing on, and the Rectangle tool opening from Build > Foundation. A launch without it starts from whatever was saved.

Steps 12 to 61 read `/api/state?what=drawing`; keys are named as the README's drawing view has them. Their points are world points (x, y) in meters on open ground across the river from the landing, clear of the foundations built above: centre the camera on (40, 10) with `control?action=camera&x=40&y=10&zoom=3` and convert each to the pixel `/api/input` takes with `what=camera` ([the camera view](../README.md#the-camera-view)). The camera resets with each new game, so centre it again after each Quick Start (steps 37, 48 and 60). A move out of the window is `ev=move,-5,-5`, which pauses a tool the way a real exit does.

12. Open the Build menu: it has one Foundation entry. Pick it: the Rectangle tool opens, the first pick this session (`tool` `foundationRectangle`, `settings.foundationTool` `Rectangle`). The config strip shows the tool picker with Rectangle picked, the Wood material card, and "Click or drag from a corner" (`status.hint`).

13. Move the pointer to (40.4, 10.3): the white snapped-point marker (a dot with four ticks) sits where the pointer is (`snap.kind` `None`, `snap.point` (40.4, 10.3)). Move it to (40, 10).

14. Click: a light blue dot marks the first corner (`rectangle.firstCorner` (40, 10)), and the strip reads "Click the opposite corner" in its usual colour, not red (`status.valid` true).

15. Move the pointer to (44.04, 6.97), about 4 m right and 3 m up: a faint light blue fill and outline, not green, follow it, its sides rounded to 0.5 m at this zoom, labelled `4 m x 3 m` up and to the right of the marker (`snap.kind` `Rounded`, `snap.point` (44, 7), `rectangle.sizeLabel`, four `rectangle.corners`).

16. Click: `?what=construction` lists another foundation with `"area":12`.

17. Press at (48, 10), drag to (53, 6) and release (`ev=down`, `ev=move`, `ev=up`): while pressed `rectangle.pressPending` is true and the size label reads `5 m x 4 m`; after the release `?what=construction` lists another foundation with `"area":20`, the strip reads "Click or drag from a corner".

18. Move the pointer to (44.1, 9.9), a corner of the 4 m x 3 m blueprint: an amber ring sits round the marker's dot (`snap.kind` `Vertex`). Move to (42, 10.1), along one of its edges: the ring is cyan (`Edge`).

19. Click (38, 14), then move the pointer to (46, 8) so the rectangle overlaps the 4 m x 3 m blueprint: the fill, the outline, and the marker's dot turn red, and "overlaps another foundation" shows beside the pointer and in the strip (`verdict.valid` false, `status.message` the same).

20. Click there: nothing is added (`?what=construction` is unchanged), a toast says why, and the first corner keeps waiting (`rectangle.firstCorner` (38, 14)).

21. Move the pointer to (39, 13) to make a 1 m by 1 m rectangle: it previews red with "area too small" beside the pointer (`status.message` the same).

22. Press Esc: the first corner goes (`rectangle.firstCorner` null), and the tool stays on (`tool` `foundationRectangle`).

23. Press Esc again: the tool closes (`tool` `none`).

24. Pick Foundation again (Rectangle opens), press on open ground at (40, 16), drag onto the gameplay bar, and release there: nothing is added, and the first corner keeps waiting (`rectangle.firstCorner` (40, 16), `rectangle.pressPending` false).

25. Click open ground at (43, 13), 3 m right and 3 m up of that corner: `?what=construction` lists another foundation with `"area":9`.

26. Pick Freeform in the strip's picker and click a first point at (50, 14): the strip shows no too-close refusal while the pointer has not moved since the click (`status.valid` true, `status.message` empty).

27. Click (55, 14), then move to (51, 15), back along the edge: the rubber band turns red and "corner too tight" shows beside the pointer and in the strip. Click (55, 19) and (50, 19), then move to (50.2, 14.1) (`snap.kind` `Origin`, `snap.closesShape` true) and click the first point again: it closes into another foundation with `"area":25`.

28. Press Esc to leave the tool and pick Foundation in the Build menu: Freeform opens (`tool` `foundationFreeform`, `settings.foundationTool` `Freeform`), picked in the strip.

29. Pick Rectangle in the picker: the Rectangle tool is on again (`tool` `foundationRectangle`).

30. Pick Freeform, click (58, 6) and (62, 6), and move the pointer out of the game's window (a person can also bring another window to the front; a `--background` launch ignores focus, so only leaving the window counts there): the rubber band, the marker, and its label go, the two points and their edge stay, and the strip shows no red reason (`followingPointer` false, `points` still two).

31. Move the pointer back over the world, to (62, 10): the rubber band follows it again from the second point (`followingPointer` true), and a click places a third point (`status.pointCount` 3).

32. Pick Rectangle, click a first corner at (60, 12), and move the pointer out of the window: the pending fill, outline, and size label go and the corner's dot stays (`rectangle.corners` empty, `rectangle.firstCorner` (60, 12), `followingPointer` false); come back, move to (64, 15) and click the opposite corner: the rectangle is added.

Run steps 33 to 61 after the pass / fail check below: they go to the main menu and start a fresh game, which loses the foundation that check reads. The settings are read from `settings` once the new game shows, so a switch is asserted on the step that starts the game.

33. Press Esc: the Rectangle tool closes (`tool` `none`).

34. Open the top bar's Menu and pick Main Menu: the main menu shows.

35. Pick Settings: the Settings scene shows a Drawing Settings section.

36. Pick the Basic preset (it turns every helper off and leaves Round lengths on), then switch on Angle steps, Guides from the shape, Common lengths, and Angle readout: each reads on, the other four helpers read off, and Round lengths still reads on.

37. Pick Back, then Quick Start: a new game shows, and `settings` has `angleSteps`, `guidesFromShape`, `commonLengths` and `angleReadout` true.

38. Pick Foundation in the Build menu, then Freeform in the strip's picker: the strip shows Freeform picked (`tool` `foundationFreeform`).

39. Click (40, 12) and (44, 12), 4 m apart, left to right: a dot marks each, with an edge between them (`points` has both).

40. Move the pointer to (45.77, 10.23), up and to the right at 45 degrees, about 2.5 m out: an arc sits in the corner at the second point with `135.0°` beside it (a real degree sign), clear of the arc (`snap.kind` `Angle`, its guide's `relation` `AngleStep`).

41. Bring the pointer out along that line to (46.83, 9.17), 4 m: the segment label reads `4.00 m =` in bold amber (`snap.segmentLengthMeters` 4.000, `snap.lengthSnap` `CommonLength`, `snap.matchedEdgeCount` 1).

42. Look at the first edge: it shows a faint band with a double tick at its middle (`snap.commonLengthsMeters` lists 4.000).

43. Move the pointer straight up from the second point, to (44, 9.5), about 2.5 m: the arc and degrees give way to the right-angle marker (`snap.kind` `GuideLine`, its guide's `relation` `Perpendicular`); the `=` and the marks show only while the segment matches another edge, so at about 2.5 m there are none (`snap.matchedEdgeCount` 0).

44. Person only, it needs Alt held: move the pointer back to the 45 degree position and hold Alt: no arc, degrees, marker, `=`, or marks.

45. Release Alt and press Esc twice: the tool closes (`tool` `none`).

46. Open the top bar's Menu, pick Main Menu, then Settings: the Drawing Settings section shows.

47. Switch Common lengths and Angle readout off: each reads off.

48. Pick Back, then Quick Start: a new game shows, and `settings` has `commonLengths` and `angleReadout` false.

49. Repeat steps 38 to 42: no arc, no degrees, no `=`, and no marks (`snap.matchedEdgeCount` 0 and `snap.commonLengthsMeters` empty at 4 m, `snap.lengthSnap` `Rounded`).

50. With Angle steps and Guides from the shape on, Common lengths and Angle readout off (steps 36 and 47), and Show key guide while drawing on (its default), look above the strip: the key guide lists the Freeform tool's keys (Click, Click point 1, Backspace, Esc / Right-click, Esc again, Alt), then "Lined up with something" and "A square corner", each with a small mark drawn like the world's, then "? or H hides this" (`keyGuide` `shown` true, `collapsed` false).

51. Click on the key guide: no point is placed (`points` unchanged). Click just above it: a point is placed (one more in `points`).

52. Press `?` (inject `char,63`; `keydown,?` answers 400): the key guide folds to a "Keys ?" chip (`keyGuide.collapsed` true).

53. Person only, it needs a held key: hold `?` for about a second, then let go: the key guide opens once and stays open, with no flicker. Press `?` again: it folds to the chip.

54. Press Esc twice, then pick Wall in the Build menu: the chip stays folded (`keyGuide.collapsed` true).

55. Press H (`keydown,h`): the key guide opens with the wall tool's keys, "Ctrl+click a foundation edge" among them (`collapsed` false).

56. Press H, then click the chip: the key guide opens again (`collapsed` true, then false).

57. Press Esc: the tool closes and the key guide goes with it (`keyGuide.shown` false).

58. Pick Foundation, then Rectangle in the picker: the key guide lists the Rectangle tool's keys and no marks (`tool` `foundationRectangle`).

59. Press Esc, open the top bar's Menu, pick Main Menu, then Settings, and switch Show key guide while drawing off (scroll down to it): it reads off.

60. Pick Back, then Quick Start: a new game shows, and `settings.showKeyGuide` is false.

61. Pick Foundation in the Build menu: the strip shows, with no key guide over it (`keyGuide.shown` false).

---

## Expected state

```
GET /api/state?what=construction
  -> foundations[0].state == "Built"
  -> foundations[0].progress == 1.0
  -> foundations[0].material == "Wood"
  -> foundations[0].phase == "Complete"  (or equivalent terminal phase)
```

---

## Pass / fail

**Pass:** foundation reaches `state == "Built"` and `progress == 1.0` with no manual
intervention beyond need top-ups. All four phases completed: Clearing -> AwaitingMaterials ->
UnderConstruction -> Built.

**Fail:** Bob freezes in any phase without progressing. Note the phase and `colonists[0].action`
value at the time of freeze. Cross-check against the harvest-reachability regression in
[../regressions.md](../regressions.md).

---

## Notes

The teleport in Setup puts Bob beside the site. Steps 12 to 61 only draw, so they need no crew.

Wood floors take 540 work a m2, 50 game minutes a m2 for Bob (Construction 1, 10.8 work a game
minute), and a fell is 3 game hours. At speed 3 (a game minute is 0.1 real s) the 3x3 site's two
trees take about a real minute to clear and its 9 m2 floor 45 s more after the Wood is in; step 8's
48 m2 L takes 40 game hours of building, about 4 real minutes, and step 10's teardown as long again.

The footprint need not be a perfect rectangle; the `pts` param accepts any polygon as
semicolon-separated `x,y` pairs. A simple `FX0,FY0;FX1,FY0;FX1,FY1;FX0,FY1` rectangle works.

On-water footprints (or footprints that straddle water, a narrow stream included) are refused.
See the on-water placement regression in [../regressions.md](../regressions.md).
