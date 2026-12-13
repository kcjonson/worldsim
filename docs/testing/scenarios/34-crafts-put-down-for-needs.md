# Scenario 34: Crafts put down for needs

**Status:** ready  
**Last verified:** never

A colonist on a long craft puts it down when a need turns urgent (below its urgent level, before it is
critical), sees to the need, and comes back to the craft, which carries on from the work already done.
A tired crafter sleeps the night through and finishes the craft in the morning. Spec:
[interruptable-crafts.md](../../technical/interruptable-crafts.md) (WOR-1385).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Bob's id
is in `/api/state?what=colonists`, and his position is `x, y` there (note them as BX, BY). Quick Start
lands Bob beside a river, so he knows water from the start. Read the craft's work from
`/api/state?what=stations`: `stations[0].jobs[0].workDone` counts up from 0 to the recipe's 15000 for
the axe (100 a game minute, so the axe is 150 game minutes, about 2.5 real minutes at speed 1).

---

## Setup

1. Find a spot CX,CY 3 to 5 m from Bob where `/api/dev/ground?pts=<CX>,<CY>` reads `buildableNow` true,
   then `/api/dev/spawn?def=CraftingArea&at=<CX>,<CY>&n=1&scatter=0`.
2. `/api/dev/give?material=SmallStone&n=2&where=loose&at=<CX>,<CY>`, and the same for `Stick` (`n=1`)
   and `PlantFiber` (`n=1`): the axe's inputs, in piles by the patch.
3. Set Bob's Hunger, Thirst, Energy, and Bladder to 95 (`/api/dev/need?colonist=<id>&need=<Need>&value=95`).
4. `/api/dev/craft?recipe=Recipe_AxePrimitive&n=1&at=<CX>,<CY>`.

---

## Steps

1. Poll `what=colonists` every few seconds: within about a minute Bob's `action` reads `craft`, and
   `workDone` in `what=stations` starts climbing.
2. Once `workDone` is past 1500, note it as W1 and set Bob's Thirst to 24
   (`/api/dev/need?colonist=<id>&need=Thirst&value=24`).
3. Within a couple of seconds Bob's `action` is no longer `craft`: he walks off toward the river, and
   `workDone` stays at W1 or a little above it (never lower), and stops climbing.
4. He drinks (`action` reads `common/drink`), and his Thirst rises past 50.
5. He comes back: `action` reads `craft` again, and `workDone` climbs on from where it stopped, never
   starting over from 0.
6. Once `workDone` is past 6000, note it as W2, set `/api/dev/time?speed=3`, and set Bob's Energy to 19.
7. Within a couple of seconds Bob's `action` reads `human/sleep`; `workDone` holds at W2 or a little
   above it.
8. While he sleeps, set his Hunger to 24: he sleeps on (`action` still `human/sleep` about 10 s later),
   and `workDone` does not move.
9. About 50 s later (a night at speed 3) he wakes: Energy is near 70, he eats or goes back to the
   craft, and `action` reads `craft` again with `workDone` climbing from W2.
10. Set `/api/dev/time?speed=1`. Keep his needs above 50 if he is not mid-meal. The axe is crafted:
    `what=stations` lists no job, and a Crafted toast appears.

---

## Pass / fail

**Pass:** an urgent thirst takes Bob off the craft before it is critical, the craft's work is kept
through the drink and through a night's sleep, he sleeps on through an urgent hunger, and the axe is
finished.

**Fail:** Bob crafts on with Thirst at 24 until it is critical (below 10); `workDone` drops to 0 or
lower than it was when he left; an urgent need wakes him; or the craft never finishes.
