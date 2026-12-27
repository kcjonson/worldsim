# Scenario 34: Crafts put down for needs

**Status:** ready  
**Last verified:** 2026-12-25, on the round planet, setup and steps 1 to 13. 2026-12-27 (RelWithDebInfo), steps 14 to 21. 2026-12-14, regression pass over the finished behavior migration (WOR-1406). 2026-12-13, setup and steps 1 to 13

A colonist on a long craft puts it down when a need turns urgent (below its urgent level, before it is
critical), sees to the need, and comes back to the craft, which carries on from the work already done.
A tired crafter sleeps the night through and finishes the craft in the morning. A player order starts at once
however thirsty he is, and a short one runs to its end. Spec:
[interruptable-crafts.md](../../technical/interruptable-crafts.md) (WOR-1385, WOR-1407).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Bob's id
is in `/api/state?what=colonists`, and his position is `x, y` there (note them as BX, BY). Quick Start
lands Bob beside a river, so he knows water from the start. Read the craft's work from
`/api/state?what=stations`: `stations[0].jobs[0].workDone` counts up from 0 to the recipe's 36000 for
the axe (100 a game minute, so the axe is 360 game minutes, about 6 real minutes at speed 1). It climbs
about 100 a second at speed 1, so poll it every second around steps 2 and 6. The urgent levels are
Thirst 25, Hunger 25, Energy 20, and Bladder 20: below them a need puts work down; below 10 it is critical.

---

## Setup

1. Find a spot CX,CY 3 to 5 m from Bob where `/api/dev/ground?pts=<CX>,<CY>` reads `buildableNow` true
   and `/api/dev/flora?rect=<CX-1>,<CY-1>,<CX+1>,<CY+1>` reads `"trees":0` (a trunk refuses the spawn with
   "Not buildable ground" on ground the first call reads buildable),
   then `/api/dev/spawn?def=CraftingArea&at=<CX>,<CY>&n=1&scatter=0`.
2. `/api/dev/give?material=SmallStone&n=2&where=loose&at=<CX>,<CY>`, and the same for `Stick` (`n=1`)
   and `PlantFiber` (`n=1`): the axe's inputs, in piles by the patch.
3. Set Bob's Hunger, Thirst, Energy, and Bladder to 95 (`/api/dev/need?colonist=<id>&need=<Need>&value=95`).
4. `/api/dev/craft?recipe=Recipe_AxePrimitive&n=1&at=<CX>,<CY>`.

---

## Steps

1. Poll `what=colonists` every few seconds: within about a minute Bob's `action` reads `craft`, and
   `workDone` in `what=stations` starts climbing.
2. Once `workDone` is between 1500 and 3000, note it as W1 and set Bob's Thirst to 24
   (`/api/dev/need?colonist=<id>&need=Thirst&value=24`).
3. Within a couple of seconds Bob's `action` is no longer `craft` (it reads `None` while he walks): he walks off toward the river, and
   `workDone` stays at W1 or a little above it (never lower), and stops climbing.
4. He drinks (`action` reads `common/drink`), and his Thirst rises past 50.
5. He comes back: `action` reads `craft` again, and `workDone` climbs on from where it stopped, never
   starting over from 0.
6. Once `workDone` is between 6000 and 9000, note it as W2, set `/api/dev/time?speed=3`, and set Bob's Energy to 19.
7. Within a couple of seconds Bob's `action` reads `human/sleep`; `workDone` holds at W2 or a little
   above it.
8. Straight after he lies down, set his Bladder to 19 (urgent below 20; it drains slowly enough asleep that it
   stays above critical, 10, all night): he sleeps on (`action` still `human/sleep` about 10 s
   later, and on until the log reads "Completed human/sleep"), and `workDone` does not move.
9. About 50 s later (a night at speed 3) he wakes: Energy is near 70, he relieves himself or goes back to
   the craft, and `action` reads `craft` again with `workDone` climbing from W2.
10. Set `/api/dev/time?speed=1`. Keep his needs above 50 if he is not mid-meal. The axe is crafted within about 5 real minutes:
    `what=stations` lists no job, and a Crafted toast appears (it fades, so look right as the craft finishes).
11. Once Bob is idle (no craft queued, needs above 50, and his `action` reads `None` on a wander, not mid-meal or
    mid-drink), pause (`/api/control?action=pause`), set his Thirst to 24
    and his Bladder to 60, give him the order to relieve himself where he stands
    (`/api/dev/order?colonist=<id>&order=relieve_here`), then resume (`/api/control?action=resume`). Pausing around
    the three calls makes his next decision see the thirst and the order together.
12. Within a couple of seconds of resuming, Bob's `action` reads `human/urinate`: the order goes ahead of the urgent thirst. It
    runs to its end (the log reads "Completed human/urinate" and his Bladder is 100); his `action` never turns to a
    walk or a drink while it runs.
13. Then he walks to the river and drinks (`action` reads `common/drink`), and his Thirst rises past 50.

### A felling put down

Start with no marks. Trees and their ids are in `/api/dev/flora?rect=<x0>,<y0>,<x1>,<y1>`; Bob needs an axe (the one crafted above will do).

14. Set his needs to 95 and speed 3. Select a big tree near Bob and press Chop: he goes to it and his `action` reads `harvest`.
15. Once his roster tile's bar is between a third and two thirds, set speed 1 and his Hunger to 40 (an ordinary need): he goes on chopping.
16. Set his Thirst to 24: within a couple of seconds he stops chopping and walks off to drink. The tree stands, and no wood lies by it.
17. While he is away, mark a second tree of the same kind nearer the water than the first.
18. Wait until he has drunk: he goes back to the first tree, and the bar starts about where it stopped, not from empty.
19. Set speed 3 and wait: the tree falls after only the time that was left, and gives one tree's wood, once.
20. Let him start on the second tree and press Cancel chop partway: he stops, and it stands. Press Chop again: the bar carries on from there.
21. Set his Hunger to 24 with only a berry bush for food, and while he picks set his Thirst to 24: he finishes picking first.

The game ships no long order yet (relieve here is the only one), so an ordered craft or build put down for an urgent
need and taken up again is covered by `LongOrderTest` in `libs/sim`, not here; add its steps when a long order ships.

---

## Pass / fail

**Pass:** an urgent thirst takes Bob off the craft before it is critical, the craft's work is kept
through the drink and through a night's sleep, he sleeps on through an urgent need, the axe is
finished, a very thirsty Bob carries out an order to relieve himself before he drinks, and a tree he leaves half felled
needs only the other half.

**Fail:** Bob crafts on with Thirst at 24 until it is critical (below 10); `workDone` drops to 0 or
lower than it was when he left; an urgent need wakes him; the craft never finishes; or Bob drinks before he
relieves himself as ordered, or breaks off the relief.
