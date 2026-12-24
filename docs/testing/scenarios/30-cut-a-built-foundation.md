# Scenario 30: Cut a built foundation

**Status:** ready  
**Last verified:** 2026-12-04, a Debug build by injected input and dev verbs, in one fresh Quick Start game, with three colonists. Steps 7 to 9, 16 to 18, 20, 22, 23, and 27 to 31 on 2026-12-11 in a Debug build, the cuts placed with `foundation-modify` rather than the tool, step 31 run six times; steps 32 and 33 on 2026-12-11 in an earlier build of the same change, with the cut cancelled after wall 2 had begun.

A cut on a built foundation places a removal order: the walls over the part come down first, then colonists take the floor
off, and only then does the outline shrink. While the order is pending the part takes nothing new. Spec:
[building-construction.md](../../design/game-systems/world/building-construction.md#editing-modify), and the addendum of
2026-12-04.

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings --http-port <PORT>`. Read every dev reply: a
refusal answers HTTP 400 with the reason. Pixels for `/api/input` come from the camera formulas in
[the camera view](../README.md#the-camera-view); buttons from `/api/ui/tree` as
[Driving a drawing tool](../README.md#driving-a-drawing-tool) says. The coordinates below suit the 2026-12-04 Quick Start
landing; if `/api/dev/ground` reads `buildableNow` false at a corner, shift every x (or y) by the same amount.

---

## Setup

1. `/api/dev/time?speed=0`, `/api/dev/reveal?on=1`, and `/api/dev/colonist?at=-28,-17&n=2&name=Helper`: three colonists.
2. `/api/dev/foundation?pts=-40,-30;-30,-30;-30,-20;-40,-20&material=Wood&built=1` (A, id 1) and
   `/api/dev/foundation?pts=-40,-10;-34,-10;-34,-4;-40,-4&material=Wood&built=1` (B, id 2).
3. Perimeter walls on A: `/api/dev/walls?pts=-39.9,-29.9;-30.1,-29.9;-30.1,-20.1;-39.9,-20.1&material=Wood&thickness=Standard&host=1&built=1&close=1`
   (walls 1 north, 2 east, 3 south, 4 west).
4. An interior wall: `/api/dev/walls?pts=-38,-27;-31,-27&material=Wood&thickness=Standard&host=1&built=1&close=0` (wall 5).
5. Doors: `/api/dev/opening?type=Door&seg=4&t=0.5&built=1` (the way in) and `/api/dev/opening?type=Door&seg=5&t=0.6&built=1`.
6. A wall blueprint: `/api/dev/walls?pts=-33,-25.8;-31.4,-25.8&material=Wood&thickness=Standard&host=1&built=0&close=0` (wall 6).
7. A wall on B: `/api/dev/walls?pts=-39,-9;-35,-9&material=Wood&thickness=Standard&host=2&built=1&close=0`.
8. A workbench to be installed on the floor that stays: `/api/dev/package?def=Workbench&at=-26,-24&target=-37,-23`; the colonists set it up there once time runs (step 17).
9. `/api/control?action=camera&x=-35&y=-20&zoom=4`.

---

## Steps

1. Click A at (-38, -22), pick Modify, then the Subtract card: the strip shows Add and Subtract with Subtract lit.
2. Click (-34, -30) on the north edge, then (-34, -25): `status.pointCount` is 2.
3. Move to (-30, -25) on the east edge: `status.hint` reads "Demolishes 3 wall segments, 1 door; cancels 1 wall blueprint", in amber, with `areaDeltaSquareMeters` -20; `/api/ui/lint` reads `"count":0`.
4. Click: a toast reads "Removal placed", the Modify tool closes (`what=drawing` reads `"tool":"none"`) and A stays selected; `what=construction` lists one removal on target 1 with `"area":20`, `"wallsLeft":3`, `"state":"waitingOnWalls"`, `"required":{"Wood":40}` and `"workTotal":10800`; A still reads `"area":100` and `"pendingRemoval":1`.
5. Walls 1, 2 and 5 read `"demolishing":true`, walls 3 and 4 false, and wall 6 is gone.
6. The part shows over the wood floor in the cut's lilac, its edge in the same colour.
7. A's panel reads "Removal: 20.0 m² (waiting on walls)", "Area: 100.0 m²", and has no Modify button; `/api/ui/lint` reads `"count":0`.
8. Click the part at (-32, -28): the removal's panel, "Wood Floor Removal", reads "State: Waiting on walls (3 walls, 1 door left)", "Returns" a share of Wood, and has Cancel; `/api/ui/lint` reads `"count":0`.
9. Click again on the same spot: A's panel.
10. `/api/dev/foundation-modify?id=1&pts=-40,-24;-37,-24;-37,-20&subtract=1` answers 400 `{"error":"foundation-modify: finish the pending removal first (foundation #1)"}`; `/api/dev/foundation-modify?id=1&pts=-30,-22;-27,-22;-27,-21;-30,-21&subtract=0`, an addition on the east edge, answers the same.
11. `/api/dev/package?def=Workbench&at=-26,-24&target=-32,-28`: refused, "the target is refused: Being removed".
12. Pick Build, Wall, and move to (-32, -27), on the part: `verdict.reason` reads "being removed"; a click places no point.
13. Click (-37, -26) and move to (-32, -26): "being removed". Press Esc.
14. Click (-36, -22) and move to (-36, -27), the middle of wall 5: "the wall is being demolished"; a click places no point and wall 5 is not split. Press Esc twice.
15. Pick Build, Foundation (Rectangle), click (-30, -30) and move to (-27, -27), against the part's east side: "being removed". Press Esc, click (-30, -24) and move to (-27, -21), against the kept floor: valid. Press Esc twice.
16. Click the part at (-32, -28): the removal's panel again.
17. Set `time?speed=3` (the teardown is about 50 game hours of work for the three colonists, a door 3 and a Standard wall 1 a metre, so a few real minutes): the door on wall 5 goes before wall 5; walls 1, 2 and 5 leave `what=construction`, each dropping its salvage.
18. The removal reads `"wallsLeft":0`; its panel reads "Removing floor" with a work bar, and loses Cancel once its `"teardownBegun"` reads true. It leaves the list after the walls: the log has "Removal #1 done: foundation #1 now 80.0 m^2" and "Dropped 20 x 'Wood'" at a point inside the part, and nothing is selected (no panel).
19. A reads `"area":80` with six corners, `"required":{"Wood":160}`, `"delivered":{"Wood":160}` and `"workTotal":43200`; walls 3 and 4 and the west door stand, and with the loop open the Rooms overlay (`R`, or the Rooms button in the bottom bar) shows no room on A.
20. Set `time?speed=0`. Select B, pick Modify and Subtract, press H to hide the key guide (it covers B), and cut its south-east corner (`/api/dev/foundation-modify?id=2&pts=-37,-4;-37,-7;-34,-7&subtract=1` does the same): a removal of `"area":9` and `"required":{"Wood":18}`, `"state":"removing"`.
21. `/api/dev/place?def=Workbench` starts placing a workbench; move the ghost to (-35.5, -5.5): `what=placement` reads `"reason":"Being removed"`; move it to (-38, -8): valid. Press Esc.
22. Click B at (-39, -6) and pick Demolish building: `removals` is empty at once.
23. Set `time?speed=3`: wall 7 then B are deconstructed; the log drops "36 x 'Wood'" for B (half its 72), once, and no 9 for the cancelled order.
24. Set Interface size to 70% (Menu, Settings, the `70%` choice of `interface_size_choice`, `settings_back`, `pause_menu_resume`), select A, pick Modify and Subtract, click (-38, -20) and (-38, -22), and move to (-40, -22): `status.hint` reads "Demolishes 2 wall segments, 1 door" and `/api/ui/lint` reads `"count":0`.
25. Press Esc, then click (-36, -20), (-36, -24) and move to (-40, -24), over the workbench set up at (-37, -23) in step 17: "an item is installed there".
26. Press Esc twice.
27. Cancel before any wall work: `/api/dev/opening?type=Door&seg=3&t=0.3&built=1` puts a door on wall 3.
28. Cut A's south-east corner with `/api/dev/foundation-modify?id=1&pts=-33,-20;-33,-23;-30,-23&subtract=1`: wall 3 reads `"demolishing":true` (its door follows once time runs) and the removal, of `"area":9`, lists them in `wallsOrderedDown` and `openingsOrderedDown`.
29. Click the part at (-31, -22): "Waiting on walls (1 wall, 1 door left)".
30. Click Cancel: a toast reads "Removal cancelled" and nothing is selected (no panel); `removals` is empty, and wall 3 and its door read `"demolishing":false`, built, with no work lost. Pick Build, Wall and move to (-32, -22): valid. Press Esc twice.
31. A double-click on Cancel: cut the same corner again, set the camera back to setup step 9's (the panel is at the window's bottom left, so Cancel sits over open ground south-west of A and B: near (-74, 6) at 100% interface size, and further west at 70%), click the part at (-31, -22), then send two clicks on Cancel about 100 ms apart, as two `/api/input` requests. The removal is cancelled with one toast, nothing is selected, there is no "Building marked for demolition", and no foundation, wall, or door reads `"demolishing":true`.
32. Cancel after one wall has started: cut the same corner again, then set `time?speed=3` and watch `what=construction` until wall 3 or its door reads `"teardownBegun":true`, then `time?speed=0`. Click the part: Cancel is still there while the floor waits. Click it.
33. Set `time?speed=3` until what had begun leaves `what=construction` (the door is 3 game hours of work and wall 3 about 10, so a real minute or so): what had begun comes down and drops its salvage; whatever had not (wall 3 if only its door had begun) stays built with `"demolishing":false`; no colonist stands still on a `deconstruct` task, and each takes other work. `removals` stays empty and A keeps its area. Set `time?speed=0`.
34. Exit (`/api/control?action=exit`).

---

## Pass / fail

**Pass:** every step reads as written; the floor goes only after its walls, the outline shrinks only when the removal
leaves the list, each share of Wood is dropped once, and nothing new lands on the part while it is pending. A cancelled removal leaves every wall and opening nobody had
started on standing with no order, and anything started finishes.

**Fail:** a removal leaves the list while a wall still reaches over its part, the outline shrinks before the floor work is
done, Wood is dropped twice for one share or for a cancelled order, or anything is committed onto the part while it is
pending; a cancel brings back anything already down, leaves an unstarted wall ordered, leaves anything selected, or leaves a colonist stuck; a double-click on Cancel orders anything down.
