# Scenario 63: Paint a field

**Status:** passes  
**Last verified:** 2027-01-01, steps 1 to 7, 10, and 11 by injected input, with the clock stopped; 2026-12-31, step 8 on a settings folder of its own, and the lost focus of step 6 by the message Windows sends for it; 2026-12-28, step 9.

A field is painted with a brush in one drag. Rectangle and Freeform are [scenario 61](./61-draw-a-field.md). Specs: [drawing-system.md, Paint](../../design/game-systems/world/drawing-system.md#paint), [fields-architecture.md](../../technical/fields-architecture.md).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings`, dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Verbs are `/api/dev/`; views are `/api/state?what=`. To turn a world point into a window pixel: [the camera view](../README.md#the-camera-view).

Step 8 needs the settings file, so launch without `--no-settings` for it, note the brush the player had, and put it back at the end.

---

## Setup

1. `time?speed=0`, then `reveal?on=1`.
2. `ground?pts=-46,0;-30,0;-30,12;-46,12` reads `buildable` true at all four. If not, move every shape below by the same amount.
3. `/api/control?action=camera&x=-38&y=6&zoom=3`.

---

## Steps

1. Zones, Field, then Paint in the strip: a round outline at the pointer. Type `]` three times (`ev=char,93`): the outline and the width in the strip grow from 4.0 m to 5.3 m. Type `[` three times.
2. Drag an S, fast: the fill is unbroken and bends as the pointer did. Release: "Field placed", with its name, rows along it. Click once on free ground: a round field.
3. Drag two passes side by side without letting go, the second a sliver (20 to 40 cm, 4 m brush) off the first: one shape with no slit, not red. Press Esc.
4. Drag a ring: it turns red, "would enclose a hole". Go on over the middle: it's no longer red once the middle is full. Press Esc.
5. Drag onto a field, then only up to its edge: red with "overlaps" and its name each time. Release: a "Cannot place" toast, and nothing placed.
6. Drag, press Esc before the release, then release: nothing is placed and Paint is still on. By hand: drag, switch to another window with Alt+Tab, and let go: nothing placed.
7. With a 1 m brush, scribble without letting go until it reads "too complex": red. Release: "Shape too complex: 1,000 points at most", and nothing placed.
8. Pick Square and another width, quit, start again, and open Field: Paint is on, with that brush.
9. Build, then Foundation: Rectangle and Freeform alone are offered.
10. Hold the button and drag, stop away from the middle of the view, turn the wheel out and in, and press Home: the view zooms, the brush stays on its ground, and no band is painted. Drag on: the fill goes on from the brush.
11. Still holding, drag down under the key guide and the strip, along, and back up beside them: the fill goes where the pointer went. Let go under the strip: placed as shown, and no button of the strip pressed.

---

## Pass / fail

**Pass:** steps 1 to 11 read as written, with no error in the log.

---

## Teardown

`/api/control?action=exit`.
