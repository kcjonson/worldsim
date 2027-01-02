# Scenario 65: Till a field

**Status:** played, but for step 2
**Last verified:** 2027-01-01

Colonists till a drawn field strip by strip, walking along with the work, and what is tilled stays tilled. Specs: [farming.md](../../design/game-systems/world/farming.md), [ground-state-and-strips.md](../../technical/ground-state-and-strips.md#the-work).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings`, dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Verbs are `/api/dev/`; views are `/api/state?what=`. To turn a world point into a window pixel: [the camera view](../README.md#the-camera-view).

---

## Setup

1. `time?speed=0`, `time?set=09:00`, then `reveal?on=1`.
2. `ground?pts=-46,0;-26,0;-26,6;-46,6` reads `buildable` true at all four. If not, shift every x (or y) below by the same amount.
3. `/api/control?action=camera&x=-36&y=3&zoom=3`.
4. `colonist?at=-24,3&n=2&name=Hand`, give each an axe (`give?material=AxePrimitive&n=1&where=colonist&slot=hands&at=<their place>`), and `spawn?def=Flora_BerryBush&at=-36,3`.
5. `field?pts=-46,0;-26,0;-26,6;-46,6&rows=0` answers the field's `id`, and `field-crop?id=<id>&crop=CropOne` gives it a crop.
6. Seed for far more than is tilled here: `spawn?def=StorageBox&at=-20,3`, `storage?at=-20,3&item=CropOneGrain&priority=Medium&min=0&max=0`, then `give?material=CropOneGrain&n=200&where=storage&at=-20,3`. What the seed limits is [scenario 67](./67-seed-for-a-field.md).
7. If the panel goes on reading `Clearing: 1 rock`, nobody can clear it: remove the field and shift it.

---

## Steps

1. Click the field (again if a plant takes the first click) and set `time?speed=1`: within seconds the panel reads `Tilled: 0%` under `State`.
2. `time?speed=3`: while `State` reads `Clearing:` with anything at all, nobody tills. Once it reads `Clear` they do, and whoever has the last of the wood in hand brings it to storage first, or sets it down off the field: none of it lies on the field again. Each walks slowly along a row, facing along it, with dark soil that follows at their feet and grass still standing ahead; no soil blinks or goes when a strip is finished or left. No two are on one strip, and `Tilled` rises.
3. The card of one tilling reads `Tilling`, and its meter fills from one end of the strip to the other. They go on to the end of it, and only then to another.
4. Pause while one is in the middle of a strip, and `need?colonist=<id>&need=Hunger&value=5`. Resume: they leave to eat, the soil ends where they stopped, and somebody goes on from there.
5. See which way one tilling walks along the row, as the next strip may run the other way. Pause, and `give?material=SmallStone&n=1&where=loose&at=<x>,<y>` about 2 m ahead of them, on their row. Resume: they end that strip short of it, and may pick it up themself; whoever is on another strip goes on to its end, and nobody begins a new one while the panel reads `Clearing: 1 loose item`. Nobody stands on the stone. Once it is carried off the field, they till again, the ground it lay on too.
6. Open the work table (P): Food has Farming, and that has Plant. `work-priority?colonist=everyone&row=plant&set=forbid`: nobody begins another strip, and `Tilled` comes to a stop. Set it to `inherit`: they till again.
7. With about half of it tilled, click Turn rows and drag the grip to straight south: whoever was tilling stops at once, what is tilled stays with its furrows, and the new ones run the new way. `Tilled` goes on from about where it was.
8. Wait until nobody tills: all of the field is dark soil to its outline, with furrows of both directions and no grass, and the panel reads `Tilled: 100%`. A tree standing just off the field whose trunk takes ground on it keeps its half metre of grass, and the panel at 99%: have it felled (Orders, Chop) and the rest is tilled.
9. `field?pts=-46,8;-34,8;-34,12;-46,12&rows=0`, on ground that `ground` calls buildable, and its crop picked as in setup. It is cleared before anybody tills it. While somebody tills there, select it and press Remove field twice: they stop at once, and what they had tilled stays.
10. Draw the field of step 9 again, with its crop. While both till, spawn a Storage Box 8 to 16 m off it, where `ground` reads `buildable` ((-33, 27.5) does, (-36, 27) doesn't; `spawn?def=StorageBox&at=<x>,<y>&n=1&scatter=0`), drop 20 Small Stones between them (`give?material=SmallStone&n=20&where=loose&at=<x>,<y>`), and `storage?at=<x>,<y>&item=SmallStone&priority=Medium&min=0&max=0`: both go on tilling, and the stones stay. Give the rule `min=12`: at the end of their strip, somebody leaves the field, brings stones until the box holds at least 12, and then tills again. Set `min` to one more than it holds: nobody leaves the field.

---

## Pass / fail

**Pass:** steps 1 to 10 read as written, with no error in the log.

---

## Teardown

`/api/control?action=exit`.
