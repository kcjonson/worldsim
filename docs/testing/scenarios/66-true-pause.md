# Scenario 66: True pause

**Status:** draft  
**Last verified:** (not run yet)

A paused game changes nothing in the world, while the player's orders and plans still take (taking placed items apart in a pause is [scenario 68](68-take-apart.md)). Spec: [simulation-threading.md](../../technical/simulation-threading.md#pause).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on 127.0.0.1:8081, or the port given with `--http-port`. Verbs are `/api/dev/`; views are `/api/state?what=`. Bob is the one colonist. To turn a world point into a window pixel: [the camera view](../README.md#the-camera-view).

---

## Setup

1. `reveal?on=1`, then `teleport?colonist=<BOB>&to=-23,-29`, north of the river.
2. Clear of the steps below, `foundation?pts=-18,-32;-12,-32;-12,-28;-18,-28&material=Wood&built=1`, `walls?pts=-15,-31.9;-15,-28.1&material=Wood&thickness=Standard&built=1&close=0`, and a door in that wall, `opening?type=Door&seg=<its id>&t=0.5&thickness=Regular&built=1`.
3. Frame it all with the camera at zoom 3. Wait until `what=colonists` shows Bob walking.

---

## Steps

1. `time?speed=0`. Read `what=colonists` twice, 5 s apart: the same `x`, `y`, `task`, and `action`, and the HUD clock stands.
2. Draw a Wood foundation about 5 x 4 m on open ground: it shows at once, and `what=construction` lists it. Bob does not move.
3. Click it and press Cancel: it is gone at once, from the screen and from `what=construction`.
4. Draw the same shape again: it is accepted. Leave it.
5. Select Bob and press Draft, then Release: the button changes each time, and his `task` and `action` are as in step 1.
6. Click the door and press Keep open: the panel shows it picked, and `what=doors` reads `setting` `always-open`, `state` `closed`.
7. Select Bob, press Draft, and right-click open ground 6 m off (A): the marker is still there 5 s later, and Bob stands where he was.
8. Right-click another spot (B): one marker, at B.
9. `time?speed=1`: Bob walks to B, never toward A, the marker fades after about a second, and the door opens.
10. Press Release: he takes up work again, and nothing builds on the spot canceled in step 3 but the plan of step 4.
11. `ui/lint` reads `"count":0`. `/api/control?action=exit`.

---

## Pass / fail

**Pass:** nothing moves or changes jobs while paused; plans, cancels, and settings show at once; every order is carried out once time runs.

**Fail:** anything moves in the pause, a canceled plan stays or blocks its spot, control and release change what Bob was doing, or the walk goes to A.
