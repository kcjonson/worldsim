# Scenario 67: Dig a hole

**Status:** draft  
**Last verified:** not run yet

The player places a Hole In The Ground, a colonist with a shovel digs it, and a cancelled one goes without a trace. Spec: [colony-orders.md](../../technical/colony-orders.md#sites-a-thing-that-has-to-be-dug).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings`, dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`). Verbs are `/api/dev/`; views are `/api/state?what=`. To turn a world point into a window pixel: [the camera view](../README.md#the-camera-view).

---

## Steps

1. `time?speed=0`, then `reveal?on=1`. No colonist has a shovel.
2. Open Production and click Hole In The Ground: its ghost follows the pointer.
3. Click open ground near the colonists: a wireframe of the hole stands there with a Dig badge, and `what=placement` lists a `HoleInTheGroundSite`. Press Esc.
4. `what=marks` lists one `dig` mark, the player's.
5. `time?speed=1` for a few seconds: nobody digs, and the mark waits for a tool.
6. `give?material=ShovelPrimitive&n=1&where=colonist&slot=hands`: that colonist walks over, and the task reads `Digging`.
7. `time?speed=3` until it is done, about two game hours for an untrained colonist: the hole stands where the wireframe was, turned the same way, and the badge and the mark are gone.
8. Nothing was dropped, and the colonist still has the shovel.
9. Pause, place another, and take its order back with Orders, Cancel, and a click on it: the wireframe goes at once, still paused.
10. Place a third and resume until it is being dug, then Ctrl-click it: the colonist stops and keeps the shovel, the wireframe goes, and no hole appears.

---

## Pass / fail

**Pass:** steps 1 to 10 read as written, with no error in the log.

---

## Teardown

`/api/control?action=exit`.
