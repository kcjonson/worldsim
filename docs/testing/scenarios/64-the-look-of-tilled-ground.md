# Scenario 64: The look of tilled ground

**Status:** draft  
**Last verified:** 2027-01-01

Tilled ground is darker soil with furrows along its rows, and it stays when its field is turned or removed. Spec: [ground-state-and-strips.md, The look](../../technical/ground-state-and-strips.md#the-look).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings`, dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Verbs are `/api/dev/`.

---

## Setup

1. `time?speed=0`, then `reveal?on=1`.
2. `ground?pts=-46,0;-30,0;-30,12;-46,12` reads `buildable` true at all four. If not, shift every x (or y) below by the same amount.
3. `field?pts=-46,0;-30,0;-30,12;-46,12&rows=17` answers the field's `id`. It needs no crop: the `till` verb asks for none.
4. `give?material=AxePrimitive&n=1&where=colonist&slot=hands&at=<a colonist's place>`, as a tree may stand on the field.
5. `/api/control?action=camera&x=-38&y=6&zoom=3`, and click the field. `time?speed=3` until its panel's `State` no longer reads `Clearing:`, then `time?speed=0`: the verb refuses a field that isn't clear. If a rock is all that is left, nobody can clear it: shift the field.

---

## Steps

1. `till?id=<id>&area=100`: about half the field is dark soil with furrows running with the rows, under the field's outline and fill. Tufts stand on it, since the verb takes none away.
2. Zoom 8, then 20: the soil ends on the field's outline, and the furrows go on without a step from strip to strip.
3. Zoom 2, 1.5, and 1: the furrows grow fainter and go, and the soil keeps its tone. At 0.25 it is still there, one flat colour.
4. At zoom 3 click the field, and pan: the lines of its rows lie along the strips' edges, and neither they nor the soil slide over the ground.
5. Click Turn rows, drag the grip until the panel reads another direction, and let go: the soil and its furrows stay as they were. `till?id=<id>&area=40`: the new soil's furrows run the new way, and it meets the old with no gap.
6. `till?id=<id>&area=1000`: the whole field is soil.
7. `field-remove?id=<id>`: the outline goes and the soil stays.
8. `foundation?pts=-44,2;-38,2;-38,6;-44,6&built=1&material=Wood`: the floor covers the soil, and colonists and plants stand over both.

---

## Pass / fail

**Pass:** steps 1 to 8 read as written, with no error in the log.

---

## Teardown

`/api/control?action=exit`.
