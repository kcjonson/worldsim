# Scenario 65: Till a field

**Status:** draft
**Last verified:** never run

Colonists till a drawn field strip by strip, walking along with the work, and what is tilled stays tilled. Specs: [farming.md](../../design/game-systems/world/farming.md), [ground-state-and-strips.md](../../technical/ground-state-and-strips.md#the-work).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings`, dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Verbs are `/api/dev/`; views are `/api/state?what=`. To turn a world point into a window pixel: [the camera view](../README.md#the-camera-view).

---

## Setup

1. `time?speed=0`, then `reveal?on=1`.
2. `ground?pts=-46,0;-26,0;-26,6;-46,6` reads `buildable` true at all four. If not, shift every x (or y) below by the same amount.
3. `/api/control?action=camera&x=-36&y=3&zoom=3`.
4. `colonist?at=-24,3&n=2&name=Hand`, and `spawn?def=Flora_BerryBush&at=-36,3`.
5. `field?pts=-46,0;-26,0;-26,6;-46,6&rows=0` answers the field's `id`.

---

## Steps

1. Click the field (again if a plant takes the first click) and set `time?speed=1`: within seconds the panel reads `Tilled: 0%` under `State`.
2. `time?speed=3`: what is on the field is cleared, and colonists till, before it is all clear too. Each walks slowly along a row, facing along it, with dark soil that follows at their feet and grass still standing ahead; no soil blinks or goes when a strip is finished or left. No two are on one strip, and `Tilled` rises.
3. The card of one tilling reads `Tilling`, and its meter fills from one end of the strip to the other. They go on to the end of it, and only then to another.
4. Pause while one is in the middle of a strip, and `need?colonist=<id>&need=Hunger&value=5`. Resume: they leave to eat, the soil ends where they stopped, and somebody goes on from there.
5. Pause, and `give?material=SmallStone&n=1&where=loose&at=<x>,<y>` about 2 m ahead of one tilling, on their row. Resume: they stop short of it, it is carried off the field, and the ground it lay on is tilled.
6. Open the work table (P): Food has Farming, and that has Plant. `work-priority?colonist=everyone&row=plant&set=forbid`: nobody begins another strip, and `Tilled` comes to a stop. Set it to `inherit`: they till again.
7. With about half of it tilled, click Turn rows and drag the grip to straight south: whoever was tilling stops, what is tilled stays with its furrows, and the new ones run the new way. `Tilled` goes on from about where it was.
8. Wait until `Tilled: 100%`: all of it is dark soil to its outline with no grass on it, and nobody tills.
9. `field?pts=-46,8;-34,8;-34,12;-46,12&rows=0`, on ground that `ground` calls buildable. While somebody tills there, select it and press Remove field twice: they stop at once, and what they had tilled stays.

---

## Pass / fail

**Pass:** steps 1 to 9 read as written, with no error in the log.

---

## Teardown

`/api/control?action=exit`.
