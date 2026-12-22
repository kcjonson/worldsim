# Scenario 16: Rooms inside rooms

**Status:** draft  
**Last verified:** 2026-12-22, steps 1 to 6, the areas from `what=rooms` and the panels. 2026-12-13: every step, in full, at these points on main. Before that, steps 1 to 6 on 2026-11-20 at 960fb407 and steps 7 to 15 on 2026-11-20 at 5a44ce85

A closed wall loop standing free inside another is its own room. Each keeps its own name, floor
tint, outline, label, and click target, whichever loop was built first. It also covers the builder of a
closing wall, who finishes it from outside the room it closes.

---

## Preconditions

Fresh launch (Quick Start). Full launch and environment setup in [../README.md](../README.md).

---

## Setup

Turn reveal on (`/api/dev/reveal?on=1`). The ground near the landing is dotted with trees, which a
foundation clears, so stand the loops on a built foundation, 20 x 7 m
(`/api/dev/foundation?pts=-48,-22;-28,-22;-28,-15;-48,-15&material=Wood&built=1`, no colonist needed), then wait
two seconds, since a loop stamped the instant it is built is refused. Its inside has room for 5 x 5 m
twice, 10 m or more apart: the first spot's corner is `X0,Y0` = -46,-21 and the second's `X1,Y1` = -34,-21.
Frame the spot with `/api/control?action=camera&x=<X0+2.5>&y=<Y0+2.5>&zoom=3`. `/api/state?what=rooms`
lists the rooms with their areas; the look is read off the toasts, the overlay, and the room panel.

---

## Steps

1. Stamp the outer loop (`/api/dev/walls?pts=<X0>,<Y0>;<X0+5>,<Y0>;<X0+5>,<Y0+5>;<X0>,<Y0+5>&material=Wood&thickness=Standard&built=1&host=0&close=1`): a "Room formed" toast names a room.

2. Stamp the inner loop (`pts=<X0+2>,<Y0+2>;<X0+3>,<Y0+2>;<X0+3>,<Y0+3>;<X0+2>,<Y0+3>`, same other parameters): the toast names only the new room, and the outer room keeps its name.

3. Turn the rooms overlay on (the ROOMS button or R): both floors are tinted the same strength, both rooms are outlined, and each room's name is drawn once (the two names overlap near the centre, since the inner room is 1 m wide).

4. Click inside the inner room (`/api/input?ev=click,x,y`, logical pixels; see the README's input row for reading them off a screenshot): its panel, bottom left, shows 1.0 m2.

5. Click the outer room's floor, away from the inner loop: its panel shows 24.0 m2, "Wall material: Wood", "Openings: none", and "Floor material: Wood", and `/api/ui/lint` reads `"count":0`.

6. Move the camera to the second spot, build the inner loop first and the outer loop second, same parameters: the toasts, names, and clicks come out as in steps 1 to 5, and the inner room keeps the name it got first.

The builder of a closing wall. The colonist's id and position come from `?what=colonists`, the foundations' ids (FOUND_ID) and the walls from `?what=construction`. A 5 m Standard wall is 5 game hours of work for one builder, 5 real minutes at speed 1.

7. Stamp a second built foundation, north of Setup's, `foundation?pts=-48,-13;-28,-13;-28,-6;-48,-6&material=Wood&built=1`: it lists `Built`.
8. Set `time?speed=0`, then stamp three built walls of a square on it, `walls?pts=-46,-7;-46,-12;-41,-12;-41,-7&material=Wood&thickness=Standard&host=<FOUND_ID>&built=1&close=0`: three walls list `Built`.
9. Blueprint the fourth, `walls?pts=-41,-7;-46,-7&material=Wood&thickness=Standard&host=<FOUND_ID>&built=0&close=0`: it lists `Blueprint`.
10. Teleport the colonist inside the square, `teleport?colonist=<ID>&to=-43.5,-9.5`: they read (-43.5, -9.5).
11. `give?material=Wood&n=2&where=site`, then `time?speed=1`: the colonist walks out of the square through the gap and builds the wall from its far side (y about -6.5).
12. Poll until the fourth wall lists `Built`: the colonist stands outside the square (y above -6.6, or x below -46.4 or above -40.6), and a "Room formed" toast shows.
13. Repeat steps 8 to 12 ten metres east (add 10 to every x) with a built door, `opening?type=Door&pt=-33.5,-12&built=1` after step 8: the colonist builds from the inside (y below -7.4, the side they are nearer), and once the wall lists `Built` they can leave through the door (y below -12.4 within a minute).
14. Stamp a third built foundation, further west than the first two, on dry ground, `foundation?pts=-70,-22;-50,-22;-50,-15;-70,-15&material=Wood&built=1`, spawn a second colonist, `colonist?at=-60,-18`, set `time?speed=0`, top up both colonists' Hunger, Thirst, and Energy to 95 (`need?colonist=<ID>&need=<NEED>&value=95`; a colonist who stops inside to meet a need is not waited for), and on it stamp two built walls of a square, `walls?pts=-68,-16;-63,-16;-63,-21&host=<FOUND_ID>&built=1&close=0`, and blueprint the other two, `walls?pts=-63,-21;-68,-21;-68,-16&host=<FOUND_ID>&built=0&close=0` (both with `material=Wood&thickness=Standard`). Teleport the first colonist to (-67.2, -18.5) and the second to (-65.5, -20.2), both inside, then `give?material=Wood&n=4&where=site` and `time?speed=1`: both walls list `Built`, a "Room formed" toast shows, and neither colonist is inside the square (each has x below -68.4 or above -62.6, or y below -21.4 or above -15.6).
15. Blueprint one wall that closes nothing, `walls?pts=-58,-18;-53,-18&host=<FOUND_ID>&built=0&close=0` (same material and thickness), select the second colonist (`select?colonist=<ID>`), press Draft in their panel, teleport them onto its line, `teleport?colonist=<ID>&to=-55.5,-18`, and `give?material=Wood&n=2&where=site`: the first colonist builds it, its progress reaches 1 and it stays `Blueprint`, and one "Wall waiting" toast names the second colonist. Teleport the second colonist to (-55.5, -16.5): the wall lists `Built`.

---

## Pass / fail

**Pass:** two rooms, never one merged or renamed; both tinted equally, outlined, and named once each;
the clicks read 1.0 m2 and 24.0 m2, in either build order. Every closing wall completes with its
builders outside the room it closes (steps 12 and 14), a room with a door is built from the side the
colonist is nearer and left by its door (step 13), and the wall in step 15 waits, with one toast, until
the drafted colonist steps off it.

**Fail:** the second loop renames or replaces the first room, the outer tint covers or dims the
inner floor, a name is missing or names the wrong room, or a click inside the inner room opens the outer
one. A closing wall completes with a builder inside the room it closes, a wall completes with the
drafted colonist on its line, or the step 15 toast is missing or repeats.
