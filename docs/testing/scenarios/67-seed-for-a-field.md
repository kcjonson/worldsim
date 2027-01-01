# Scenario 67: Seed for a field

**Status:** draft
**Last verified:** never run

A field waits for its crop to be picked, colonists gather the seed from wild plants they know, and as much is tilled as the seed in storage covers. Specs: [farming.md](../../design/game-systems/world/farming.md), [crops.md](../../technical/crops.md#the-fields-crop).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings`, dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Verbs are `/api/dev/`; views are `/api/state?what=`. To turn a world point into a window pixel: [the camera view](../README.md#the-camera-view).

---

## Setup

1. `time?speed=0`, `time?set=09:00`, then `reveal?on=1`.
2. `ground?pts=-46,0;-36,0;-36,4;-46,4` reads `buildable` true at all four. If not, shift every x (or y) below by the same amount.
3. `/api/control?action=camera&x=-38&y=3&zoom=3`.
4. `field?pts=-46,0;-36,0;-36,4;-46,4&rows=0` answers the field's `id`. It is 40 m², so it wants 20 grain.

---

## Steps

1. Click the field (again if a plant takes the first click): `Crop` reads `None`, and there is no `Seed` row. If nobody has seen a Crop One yet, `None` is all the picker offers.
2. `time?speed=3` until the field is clear: nobody tills it. Pause.
3. `colonist?at=-34,2&n=2&name=Hand`, then `spawn?def=CropOne` at (-32, -2), (-30, -2), (-28, -2), (-32, 6), (-30, 6), (-28, 6), (-26, 0), and (-26, 4). Run a few seconds, then pause: the picker offers `None` and `Crop One`. Pick Crop One.
4. The panel reads `Seed: No seed in storage`, and `/api/ui/lint` is `"count":0`. `what=construction` gives the field `crop` `CropOne`.
5. `time?speed=3`: a colonist's card reads `Gathering seed`, and the grain is set down beside each plant they cut. They stop once at least 20 lie about, with plants still standing (they may cut more if somebody eats some). Nothing is tilled.
6. Pause, `spawn?def=StorageBox&at=-33,2`, and `storage?at=-33,2&item=CropOneGrain&priority=Medium&min=0&max=0`. Resume: the grain is hauled in, tilling begins after the first load, and the panel reads `Seed: covers about <n> of 40 m²`, two square metres a grain and never more than 40.
7. Wait for `Tilled: 100%`, or somewhat under if grain was eaten.
8. Pause, `spawn?def=CropOne&n=5&scatter=4&at=-28,2`, and draw a second field: `field?pts=-46,6;-36,6;-36,10;-46,10&rows=0` on ground that `ground` calls buildable, and `field-crop?id=<its id>&crop=CropOne`. Resume: with the seed all spoken for by the first field, nobody tills it at first. More grain is gathered for it and hauled in, and then it is tilled.
9. Open the work table (P): Foraging is under Food. `work-priority?colonist=everyone&row=foraging&set=forbid` while somebody gathers seed: no more plants are cut for it. Set it to `inherit`.
10. Pick `None` for the second field while somebody tills it: they finish the strip they are on and nobody begins another; its `Seed` row goes.

---

## Pass / fail

**Pass:** steps 1 to 10 read as written, with no error in the log.

---

## Teardown

`/api/control?action=exit`.
