# Scenario 61: Draw a field

**Status:** ready  
**Last verified:** 2026-12-27, all steps, by injected input and dev verbs

A field is drawn in Rectangle or Freeform, its rows turned while it is drawn or after, and it is named, selected, and removed. How it is cleared is [scenario 62](./62-clear-a-field.md). Specs: [farming.md](../../design/game-systems/world/farming.md), [fields-architecture.md](../../technical/fields-architecture.md).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings`, dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Verbs are `/api/dev/`; views are `/api/state?what=`. To turn a world point into a window pixel: [the camera view](../README.md#the-camera-view).

---

## Setup

1. `time?speed=0`, then `reveal?on=1`.
2. `ground?pts=-46,0;-30,0;-30,12;-46,12` reads `buildable` true at all four. If not, shift every x (or y) below by the same amount.
3. `/api/control?action=camera&x=-38&y=6&zoom=3`.

---

## Steps

1. Open Zones: Field can be picked, Stockpile and Dumping can't. Pick Field: `what=drawing` reads `tool` `rectangle` and `status.use` `field`. The strip shows Rectangle and Freeform, `Rows: -`, and no material cards; the key guide has a `Q / E` row.
2. Click (-46, 0) and move to (-38, 5): a fill, an outline, and lines 1 m apart running east to west, the first 1 m from its north edge; the strip reads the area and `Rows: 0°`.
3. Press E, then Q twice, then E with Alt held: `Rows:` reads 15°, 0°, 165°, and 166°, and the lines turn each time. Press Esc: the shape goes and the tool stays.
4. Draw (-46, 0) to (-38, 5) again and click: a "Field placed" toast with "Field 1", rows at 0°, and the tool still on.
5. Click (-40, 3), then (-34, 8): a "Cannot place" toast, "overlaps Field 1", and no second field. Press Esc.
6. Move near Field 1's east edge, at about (-37.9, 0.1): the pointer catches its corner. Pick Freeform and click (-38, 0), (-30, 0), (-30, 5), then the first point: "Field 2", which meets Field 1 at that corner, with its rows along its longest side.
7. In Freeform, click two points 0.2 m apart with Alt held: "Invalid point", "points too close". Press Esc twice: the tool is off, and both fields show their outline and a faint fill without lines.
8. Pick Build, then Foundation, and move near Field 1's south edge: the pointer catches it. Click (-44, 3) and (-40, 7): refused with "overlaps Field 1". Press Esc until the tool is off.
9. Click inside Field 1 (again if a plant takes the first click): a gold outline, its lines, and a panel with `Field 1`, `Area: 40.0 m²`, `State:` (`Clear`, or `Clearing:` and what is on it), `Tilled:` once time has run with the field there, a `Crop` picker at `None` and no `Seed`, `Row direction: 0°`, Turn rows, Rename, and Remove field. `/api/ui/lint` is `"count":0`.
10. Click Turn rows: a line with a round grip on the field's middle. Drag the grip to straight south of the middle: the lines and the panel's Row direction turn by 15° steps under the pointer, by any angle with Alt held; release: `Row direction: 90°`.
11. Drag it again and press Esc before the release: the lines go back to 90° and the field stays selected. Zoom in and pan until the field's middle is off the window: the handle stands on the part in view. Click Turn rows: the handle goes.
12. Click Rename, clear the name: Rename in the dialog is disabled, and Enter does nothing. Type `North rows` and press Enter: the dialog closes, the panel reads the new name, and neither the rooms nor the nav overlay came on.
13. Click Remove field: the button reads `Confirm removal` and the field stays. Click the ground, then the field: it reads `Remove field` again.
14. Click it twice: the field and its panel go, and a toast reads "Field removed" with its name.
15. Pan 60 m off and back, and zoom from 20 to the farthest out: the other field stays put on the ground, and its lines, while it is selected, are left out where they would run together.

---

## Pass / fail

**Pass:** steps 1 to 15 read as written, with no error in the log.

---

## Teardown

`/api/control?action=exit`.
