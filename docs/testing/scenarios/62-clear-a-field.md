# Scenario 62: Clear a field

**Status:** ready  
**Last verified:** 2027-01-01

Colonists clear a drawn field of everything standing or lying on it, keep it clear, and leave the grass. The strip and the field's panel say what is to go. Specs: [farming.md](../../design/game-systems/world/farming.md), [area-clearing.md](../../design/game-systems/world/area-clearing.md), [fields-architecture.md](../../technical/fields-architecture.md#clearing).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings`, dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Verbs are `/api/dev/`; views are `/api/state?what=`. To turn a world point into a window pixel: [the camera view](../README.md#the-camera-view).

---

## Setup

1. `time?speed=0`, then `reveal?on=1`. Pick no crop for any field here: one without a crop is cleared and never tilled.
2. `ground?pts=-46,0;-30,0;-30,12;-46,12` reads `buildable` true at all four. If not, shift every x (or y) below by the same amount.
3. `/api/control?action=camera&x=-38&y=6&zoom=3`.
4. Pick Zones, then Field, and with Alt held press at (-46, 0) and move to (-30, 12) without a click. Note what the strip counts there already, `Ready` if nothing, then press Esc twice.
5. Put on that ground: `spawn?def=Flora_TreeOak` at (-44, 2), (-40, 9), and (-33, 3); `spawn?def=Flora_BerryBush` at (-42, 6) and (-36, 6); `give?material=SmallStone&n=5&where=loose&at=-38,3`. One more oak just off it, at (-46.5, 6).
6. `colonist?at=-28,6&n=2&name=Hand`, and give each an axe: `give?material=AxePrimitive&n=1&where=colonist&slot=hands&at=<their place>`.

---

## Steps

1. Pick Field and with Alt held draw from (-46, 0) to (-30, 12) without the second click. The strip reads `Clears`, then the counts, the most first and `loose items` last: 3 trees, 2 berry bushes, and 1 loose item more than in setup. The oak off the edge isn't counted.
2. Move back to (-41, 5): the counts fall to what is under the smaller shape. Move to (-45, 1): the shape is refused as too small, and there is no count.
3. Press Esc, then go to the river, `/api/control?action=camera&x=24&y=20&zoom=3`: `ground?pts=20,24;27,20;28,20;29,20;30,20` reads `buildable` false at (20, 24), which is water, and true on the bank. With Alt held click (29, 20), or the first point after it that is buildable, and move to (20, 24): the strip gives the reason, in red, and no count. Press Esc, and set the camera back as in setup.
4. Draw the shape of step 1 again and click at (-30, 12), still paused. Press Esc until the tool is off, then click open ground inside the field (again if a plant takes the first click). The panel's `State` reads `Clearing:` with the counts of step 1. `/api/ui/lint` is `"count":0`.
5. Run a second (`time?speed=1`, then `speed=0`): marks are placed while play goes on. Each tree, bush, rock, and pile on the field has a badge, and `what=marks` lists each with the field's entity in its `regions`. The oak off the edge has no badge.
6. `time?speed=3`: tasks read `Clearing Oak Tree from field`, `Clearing Berry Bush from field`, and the like. Two colonists are never on one thing, each goes for what is near them first, and the panel's counts fall.
7. The small stones are set down just outside the field, not on it. The wood of the felled oaks is carried off too, as no storage container takes it.
8. `work-priority?colonist=everyone&row=fell_trees&set=forbid` while trees still stand: bushes and loose things go on being cleared, the trees wait. Set it to `inherit`: they are felled.
9. Wait until nothing is left: `State: Clear`. Grass still stands on the field, as nobody tills it, and the oak off the edge too.
10. `spawn?def=StorageBox&at=-26,6`, have it take wood with `storage?at=-26,6&item=Wood&priority=Medium&min=0&max=0`, then `give?material=Wood&n=8&where=loose&at=-38,6`. The panel reads `Clearing: 1 loose item`, the pile has no badge, and it is hauled to the box, perhaps after the wood lying round the field. Then `Clear` again. Pause, `work-priority?colonist=everyone&row=stock&set=forbid`, and put the same wood down once more. Resume: now the pile has a badge, and it is carried off the field and set down beside it. `Clear` again. Set the row to `inherit`: that pile is hauled to the box.
11. `spawn?def=Flora_BerryBush&at=-38,6`: one badge, one task, and it is cleared.
12. Take the axes from everybody (`kill` the two and spawn two without), and `spawn?def=Flora_TreeOak&at=-38,6`. With no axe known, the panel lists `Needs a tool` with `Oak Tree: Axe`. Give one an axe: the line goes and the oak is felled.
13. Pause and press Remove field twice. Spawn three oaks where it was, mark one of them by hand with Orders, Chop (drag over it), and draw the field again as in step 1. Resume until somebody cuts one of the others, then press Remove field twice: they stop at once, the badges go, and only the oak marked by hand keeps its own.
14. Pause, and take the storage container of step 10 away (`kill`), or it takes the stones. On ground that `ground` calls buildable at (-44, -14), (-34, -8), (-37, -3), and (-47, -9) (shift all by the same amount if not), `give?material=SmallStone&n=1&where=loose` at (-39.15, -10.75) and at (-35.75, -5.65). Pick Field, then Freeform, and with Alt held click the four corners and the first again: a slanted field with a stone just inside each of two edges (the three trees there are cleared too, so somebody needs an axe). Resume: each stone is carried off once and lies wholly off the field, no badge comes back on it, and the panel ends at `Clear`.

---

## Pass / fail

**Pass:** steps 1 to 14 read as written, with no error in the log.

---

## Teardown

`/api/control?action=exit`.
