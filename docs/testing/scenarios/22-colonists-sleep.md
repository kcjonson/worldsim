# Scenario 22: Colonists sleep

**Status:** ready  
**Last verified:** 2027-01-01, steps 83 and 84, through the dev verbs. 2026-12-25 on the round planet, steps 1 to 68, 69 to 74 (one more night in 70), and 75 to 81. 2026-12-11 (steps 1 to 24)

A tired colonist with no bed sleeps on the ground where he stands, his Energy rises steadily through
the night while his other needs fall at half speed, and a critical need wakes him with what he has
slept so far. Spec: [needs.md](../../design/game-systems/colonists/needs.md#energy-sleep), and
[Ownership](../../design/game-systems/colonists/ownership.md) for whose bed it is.

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Bob's id
is in `/api/state?what=colonists`; ids are large numbers (for example 4294967296), so copy it exactly.
Keep time at normal speed except where a step says otherwise: a sleep lasts 8 game hours, 480 real seconds at normal speed (a game minute is a real second), so the steps that wait one out set `/api/dev/time?speed=3` (10x, about 48 s) and set `speed=1` again after.

Steps 1 to 26 are the ground, with nothing sleepable placed. Steps 27 on use the two sleepable things
the game ships: the Sleeping Spot (placed for nothing from the Production menu) and the Straw Bed
(made at a Workbench from 4 Wood and 12 Plant Fiber, comes out crated beside it and stays crated until the player places it).

A colonist with a pack or armour on takes them off first (scenario 51), one game minute of `lay_gear_by` before `human/sleep`.

Read the log with a bounded request, `curl.exe -m 3 http://127.0.0.1:<PORT>/stream/logs`, soon after
the step that causes the line (it starts 1000 entries back). An `[AI]` line ends with the target
point, `→ chunk <band>,<number> + (x, y)`, metres from that chunk's middle (`ground` takes it as `x,y@chunk:<band>,<number>`);
read that, not the `(tier N, score N)` part before it.

---

## Steps

1. Wait 5 s after the game scene is up, then note the highest `id` in Bob's `thoughts.recent` (none when the list is missing).
2. Pause (`/api/control?action=pause`).
3. Read Bob's `needs.hunger` and `needs.thirst`: note them as `H0` and `T0`.
4. Set Bob's Energy to 25 (`/api/dev/need?colonist=<id>&need=Energy&value=25`).
5. Resume (`/api/control?action=resume`): Bob's `action` turns `human/sleep`, at once or when the action he was in ends (a fresh Bob is often mid-`Harvest`, which a need that isn't urgent, below 20, doesn't put down).
6. Read the log: an `[AI]` line for Bob reads "Energy at 24% (using ground)" or "Energy at 25% (using ground)".
7. That line's final point is his own position.
8. Read the log again: an `[Action]` line reads "Started human/sleep action (28800.0s duration)".
9. Set `time?speed=3`.
10. Read Bob about 20 s later: `action` still `human/sleep` and `x, y` unchanged.
11. In the same read, `needs.energy` is above 25 and rising: about 25 plus 50 times the share of the 8 hours slept (about 45 a third of the way through).
12. Read the log once the 8 game hours are up (about 48 s at speed 3): "Completed human/sleep action (restored 50.0%)".
13. Set `time?speed=1`.
14. Read Bob: `action` is not `human/sleep` and `needs.energy` is about 75.
15. In the same read, `needs.hunger` is about 19 below `H0` and `needs.thirst` about 29 below `T0` (half what 8 waking hours take, 38 and 58), give or take what passed before he lay down.
16. Straight away read Bob's `thoughts.recent` (it holds only the 5 newest): newer than step 1's id are a `getting_tired`, then exactly one `slept_on_ground`.
17. Read `thoughts.held`: it holds `slept_on_ground`.
18. Set Bob's Energy to 25 again and read until his `action` is `human/sleep`.
19. Set `time?speed=3` and wait about 15 s (about a third of the night).
20. Set `time?speed=1` and read Bob's `needs.energy`: about 40. Note it as `E`.
21. Set Bob's Thirst to 5 (`need=Thirst&value=5`): on the next read his `action` is no longer `human/sleep`.
22. Read Bob: `needs.energy` is still about `E`; he kept what he slept.
23. Read the log until it shows "Completed common/drink action": he walked to the river and drank.
24. Read Bob: `needs.thirst` above 90, and `needs.energy` within 2 of `E` (it drains again while he walks to the water).
25. Set Bob's Energy to 100.
26. Exit the game (`/api/control?action=exit`).

### Sleeping Spot and Straw Bed

Fresh launch. Note Bob's position as `BX, BY`, and pick spots with `/api/dev/ground` that read `buildableNow` true and `/api/dev/flora?rect=<x0>,<y0>,<x1>,<y1>` that reads `"trees":0` over the item and a metre round it: a trunk refuses a spawn with "Not buildable ground" on ground the first call reads buildable. Where the spot steps 27 to 30 name is refused, use the nearest one that is not, in all four.

The setup runs hours of game time at speed 3 (the bed is 50 game minutes of work), so before each sleep from step 44 on, set the sleeper's Hunger, Thirst, Bladder, Digestion, and Hygiene to 100: a need that goes critical partway through the night takes him up, and these steps check where he sleeps and what it pays.

27. Spawn a Workbench 4 m from Bob (`/api/dev/spawn?def=Workbench&at=<BX+4>,<BY>`): `what=stations` lists it.
28. Drop 4 Wood beside it (`/api/dev/give?material=Wood&n=4&where=loose&at=<BX+3>,<BY+2>`).
29. Drop 12 Plant Fiber beside it (`material=PlantFiber&n=12`, same `at`).
30. Queue the bed (`/api/dev/craft?recipe=StrawBed&n=1&at=<BX+4>,<BY>`).
31. Set `/api/dev/time?speed=3`.
32. Read the log until "Crafted 1 x StrawBed (crated beside the station, awaiting placement)".
33. Read `what=placement`: it lists a `StrawBed` beside the bench with no `useAreas` (a crate, not yet set up).
34. Set `time?speed=1`.
35. Click the crate in the world: its panel shows Straw Bed, "Packaged (ready to place)", and a Place button.
36. Click Place: `what=placement` reads `placing`, `def` `StrawBed`.
37. Move the pointer to open ground and click.
38. Bob carries the crate there and sets it up: the log reads "Completed place_packaged action".
39. `what=placement` lists the bed at the new spot with `useAreas`.
40. Open Production, click Crafting Area, and click open ground about 30 m from the bed, then 3 m on: `what=placement` lists a `CraftingArea` at each and still reads `placing`, `def` `CraftingArea`. Open Production again and click Sleeping Spot: `placing`, `def` `SleepingSpot`.
41. Click open ground about 20 m from the bed: `what=placement` lists a `SleepingSpot` at once, with no crate and no colonist work, and still reads `placing`, `def` `SleepingSpot`. Click the same spot again: nothing more is placed. Move the pointer 3 m on: its ghost follows at the same turn. Press Esc: `what=placement` reads `none`.
42. Set `time?speed=3` for the sleeps that follow.
43. Teleport Bob to stand 2 m from the bed's front, its south side (`/api/dev/teleport?colonist=<id>&to=<x>,<y>`).
44. Set his Energy to 25: his task's `workTarget` is the bed's position.
45. Read Bob: `action` is `human/sleep`, standing in the strip along the bed's front.
46. Read the log once the 8 game hours are up: "Completed human/sleep action (restored 70.0%)".
47. Read Bob's `thoughts.recent`: it gains `slept_in_bed`. In `what=placement` the bed's `owner` is Bob's id.
48. Share the bed again (`/api/dev/owner?thing=<bed>`). Teleport Bob to stand 1 m from the spot, on its far side from the bed (the bed more than 15 m farther).
49. Set his Energy to 25: his `workTarget` is the spot.
50. Read the log once the 8 game hours are up: "Completed human/sleep action (restored 55.0%)".
51. No `slept_in_bed` or `slept_on_ground` was added for that sleep.
52. Spawn Al 60 m or more from both (`/api/dev/colonist?at=<x>,<y>&name=Al`).
53. Set Al's Energy to 25: his task reads "(using ground)" and he sleeps where he stands.
54. Read the log once the 8 game hours are up: "Completed human/sleep action (restored 50.0%)".
55. Share the spot again (`/api/dev/owner?thing=<spot>`). Spawn Cy 1 m from Bob, near the bed.
56. Pause, and set Bob's Energy to 25 and Cy's Energy to 25.
57. Resume: one of them heads for the bed and the other sleeps on the spot or the ground.
58. While they sleep, they never stand in the bed's strip together.
59. Read both once the 8 game hours are up: each slept through to "Completed human/sleep action", and neither was woken.
60. Set `time?speed=1`.
61. Make a crated bed far from everyone (`/api/dev/package?def=StrawBed&at=<x>,<y>`).
62. Spawn Di 3 m from it and set her Energy to 25: she sleeps on the ground, "(using ground)", not at the crate.
63. Falling asleep with full arms: spawn Ed on open ground with no Sleeping Spot or bed in reach (he would carry it there), crate a chair 2 m from him (`/api/dev/package?def=Chair&at=<x>,<y>`), and place it 12 m off as in steps 35 to 37. While he walks with it, set his Energy to 0 (`need=Energy&value=0`): he lies down where he is, and the crate stands on the ground beside him, clear of his body, and is a thing you can click. `what=placement` lists it there.
64. Set his Energy to 100 and wake him by teleporting him to where he lies (`/api/dev/teleport?colonist=<id>&to=<x>,<y>`): he picks the crate up from where it stands and sets the chair up where you placed it.
65. Do step 63 with a Sleeping Spot 4 m from him, then with a Straw Bed (`/api/dev/spawn?def=<def>&at=<x>,<y>`, two seconds of running time for him to know of it), and Energy 18 instead of 0: he carries the crate there, and it is beside the spot or the bed, never under him or on it.
66. Give Ed an armful (`/api/dev/give?material=Wood&n=4&where=colonist&at=<x>,<y>&slot=hands`, at his own position) and set his Energy to 0 at once: the wood lies on the ground beside him as a pile, and the Gear tab of his panel shows empty hands.
67. Do steps 63 and 66 again with him in a small walled room: the load stays in the room, off him, the walls, and any furniture, no end of a log past a wall. Then with eight crates spawned in the room: the wood lies on a crate before it crosses a wall.
68. Exit the game and launch it again. `time?speed=0`. X,Y is dry open ground near Bob. `/api/dev/colonist?at=<X>,<Y+4>&name=Ana` and `/api/dev/colonist?at=<X+1>,<Y+4>&name=Cy`; `/api/dev/spawn?def=StrawBed&at=<x>,Y` at X, X+4, and X+8, called A, B, and C; `/api/dev/owner?thing=<C>&communal=1`. In `what=placement` each has `owner` null, and only C has `communal` true.
69. Set everyone's Energy to 25 and `time?speed=3`: one sleeps in each bed. While they walk, no bed has an owner; once they are asleep A and B belong to their sleepers, and C is still nobody's.
70. Two more nights the same way, the other needs set to 95 before each: A's and B's owners sleep in their own beds, the third in C, and nothing about the beds changes.
71. `time?speed=0`. Click A: the panel's Owner row names its owner. Its menu lists Shared, Communal, and the three colonists. Pick Communal: the row reads "Communal", and in `what=placement` A has no owner.
72. Pick B's owner in A's menu: A is theirs, and B is shared.
73. Pick Cy in B's menu, then press Move: the crate's Owner row still reads "Cy". Place it 40 m south (north is over the river) and set `time?speed=1`; when it is set up it is still Cy's.
74. Set Cy's Energy to 25 and run: Cy walks past C to B, 40 m off.
75. Put a pack on Cy (`/api/dev/wear?colonist=<Cy>&garment=Backpack`), set Cy's Energy to 25 again, and at `time?speed=1` give B to Bob while Cy walks to it or reads `lay_gear_by` beside it (`/api/dev/owner?thing=<B>&colonist=<Bob>`): Cy sleeps in C, and B is Bob's.
76. Give B back to Cy, then `/api/dev/kill?colonist=<Cy>`: B is shared.
77. Exit the game and launch it again. `time?speed=0`. X,Y is dry open ground near Bob: `/api/dev/colonist?at=<X>,<Y+4>&name=Ana`, `/api/dev/spawn?def=SleepingSpot&at=<X>,<Y>`, the only bed there is, and `/api/dev/owner?thing=<spot>&colonist=<Bob>`. Put a pack on Bob (`/api/dev/wear?colonist=<Bob>&garment=Backpack`).
78. Set Bob's Energy to 25 and `time?speed=1`. While he reads `lay_gear_by`, give the spot to Ana (`/api/dev/owner?thing=<spot>&colonist=<Ana>`): Bob walks off it and sleeps on the ground 1 to 2 m away, and doesn't lay anything by again.
79. Set Ana's Energy to 25: she sleeps in the spot, and no part of either is on the other.
80. Run at `time?speed=3` until both are up. Give the spot back to Bob, set his Energy to 25, and once he sleeps in it give it to Ana: he sleeps on in it. Set his Energy to 100 and teleport him to where he lies to wake him, then set his Energy to 25 again: he sleeps beside the spot.
81. Exit the game and launch it again, with Bob alone, by day. Set his Energy to 25 and `time?speed=1`. Once he lies asleep the brighter area round him is gone and the ground stays shown. `/api/dev/spawn?def=Chair&at=<x>,<y>` 3 m from him: `/api/dev/visibility?x=<x>&y=<y>` has `"seen":true` and `"visible":false`, and his Memory tab lists no Chair.
82. Set his Energy to 100 and teleport him to where he lies: he wakes, the brighter area is back, and his Memory tab lists the Chair.
83. Set his Energy to 100 and `time?speed=0`. Draw a foundation about 4 m square round him and confirm it, so it stays a blueprint. Set his Energy to 25 and `time?speed=1`: he walks off it and sleeps on clear ground, no part of him on the blueprint.
84. Set his Energy to 100, teleport him well clear of it, and set his Energy to 25: he sleeps where he stands.
85. Exit the game.

---

## Pass / fail

**Pass:** Bob lies down where he stands, stays still for 8 game hours, his Energy rises steadily from
25 to about 75 and his hunger and thirst fall at half their waking rate, he records one
`slept_on_ground`, and a critical thirst wakes him to drink, keeping the Energy he had slept.

From step 27: the bed is crafted, stays crated, and is set up where the player places it; the spot is there
the moment it is placed; a sleep pays 70 in the bed, 55 on the spot, and 50 on the ground; the bed
wins over the spot unless the spot is more than 15 m nearer; one sleeper per bed; and a colonist who
has seen no bed, or only a crate, sleeps on the ground.

From step 68: a colonist with no bed owns the shared one they fall asleep in and goes back to it each night, nobody
sleeps in somebody else's or on the ground it covers, and the communal bed is never anybody's.

From step 81: a sleeper sees nothing, and sees what is new once he wakes.

From step 83: nobody sleeps on a blueprint with clear ground near, and away from one he sleeps where he stands.

**Fail:** Bob walks somewhere to sleep with no bed known; Energy falls during the sleep, or holds and
jumps at the end; the night pays a value other than 50 on the ground; hunger or thirst fall at the
waking rate while he sleeps; critical thirst leaves him asleep; a woken sleeper loses what he slept.
