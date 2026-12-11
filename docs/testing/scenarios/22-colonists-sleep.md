# Scenario 22: Colonists sleep

**Status:** ready  
**Last verified:** 2026-11-20

A tired colonist with no bed sleeps on the ground where he stands, the sleep pays its Energy at
its end, and a critical need wakes him. Spec:
[needs.md](../../design/game-systems/colonists/needs.md#energy-sleep).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Bob's id
is in `/api/state?what=colonists`; ids are large numbers (for example 4294967296), so copy it exactly.
Keep time at normal speed except where a step says otherwise: a sleep lasts 8 game hours, 480 s at normal speed, so the steps that wait one out set `/api/dev/time?speed=3` (10x, about 48 s) and set `speed=1` again after.

Steps 1 to 16 are the ground, with nothing sleepable placed. Steps 17 on use the two sleepable things
the game ships: the Sleeping Spot (placed for nothing from the Production menu) and the Straw Bed
(made at a Workbench from 4 Wood and 12 Plant Fiber, comes out crated beside it and stays crated until the player places it).

Read the log with a bounded request, `curl.exe -m 3 http://127.0.0.1:<PORT>/stream/logs`, soon after
the step that causes the line (it starts 1000 entries back). An `[AI]` line ends with the target
point `(x, y)`; read that, not the arrow or the `(tier N, score N)` part before it.

---

## Steps

1. Wait 5 s after the game scene is up, then note the highest `id` in Bob's `thoughts.recent` (none when the list is missing).
2. Pause (`/api/control?action=pause`) and set Bob's Energy to 25 (`/api/dev/need?colonist=<id>&need=Energy&value=25`).
3. Resume (`/api/control?action=resume`): Bob's `action` turns `human/sleep`, at once or when the action he was in ends (a fresh Bob is often mid-`Harvest`, which a need that isn't critical doesn't interrupt).
4. Read the log: an `[AI]` line for Bob reads "Energy at 24% (using ground)" or "Energy at 25% (using ground)", and its final `(x, y)` is his own position.
5. Read the log again: an `[Action]` line reads "Started human/sleep action (480.0s duration)".
6. Set `time?speed=3`. Read Bob about 20 s after that line: `action` still `human/sleep`, `x, y` unchanged, `needs.energy` still about 25 (it does not fall while he sleeps), and `needs.hunger` lower than before the sleep.
7. Read the log once the 480 s are up (about 48 s at speed 3): "Completed human/sleep action (restored 50.0%)".
8. Set `time?speed=1`. Read Bob: `action` is not `human/sleep` and `needs.energy` is about 75.
9. Straight away read Bob's `thoughts.recent` (it holds only the 5 newest): newer than step 1's id are a `getting_tired`, then exactly one `slept_on_ground`.
10. Read `thoughts.held`: it holds `slept_on_ground`.
11. Set Bob's Energy to 25 again and read until his `action` is `human/sleep`; note his `needs.energy`.
12. Set Bob's Thirst to 5 (`need=Thirst&value=5`): on the next read his `action` is no longer `human/sleep`.
13. Read the log until it shows "Completed common/drink action": he walked to the river and drank.
14. Read Bob: `needs.thirst` above 90, `needs.energy` about 25 and no higher than step 11's value, and `action` is `human/sleep` again.
15. Set Bob's Energy to 100.
16. Exit the game (`/api/control?action=exit`).

### Sleeping Spot and Straw Bed

Fresh launch. Note Bob's position as `BX, BY`, and pick spots with `/api/dev/ground` that read `buildableNow` true.

17. Spawn a Workbench 4 m from Bob (`/api/dev/spawn?def=Workbench&at=<BX+4>,<BY>`): `what=stations` lists it.
18. Drop 4 Wood beside it (`/api/dev/give?material=Wood&n=4&where=loose&at=<BX+3>,<BY+2>`).
19. Drop 12 Plant Fiber beside it (`material=PlantFiber&n=12`, same `at`).
20. Queue the bed (`/api/dev/craft?recipe=StrawBed&n=1&at=<BX+4>,<BY>`).
21. Set `/api/dev/time?speed=3`.
22. Read the log until "Crafted 1 x StrawBed (crated beside the station, awaiting placement)".
23. Read `what=placement`: it lists a `StrawBed` beside the bench with no `useAreas` (a crate, not yet set up).
24. Set `time?speed=1`.
25. Click the crate in the world: its panel shows Straw Bed, "Packaged (ready to place)", and a Place button.
26. Click Place: `what=placement` reads `placing`, `def` `StrawBed`.
27. Move the pointer to open ground and click: Bob carries the crate there and sets it up (the log reads "Completed place_packaged action"), and `what=placement` lists the bed at the new spot with `useAreas`.
28. Open Production and click Sleeping Spot: `what=placement` reads `placing`, `def` `SleepingSpot`.
29. Click open ground about 20 m from the bed: `what=placement` lists a `SleepingSpot` at once, with no crate and no colonist work.
30. Teleport Bob to stand 2 m from the bed's front (`/api/dev/teleport?colonist=<id>&to=<x>,<y>`).
31. Set his Energy to 25: his task's `workTarget` is the bed's position.
32. Read Bob: `action` is `human/sleep`, standing in the strip along the bed's front.
33. Read the log once the 480 s are up (speed 3): "Completed human/sleep action (restored 70.0%)".
34. Read Bob's `thoughts.recent`: it gains `slept_in_bed`.
35. Teleport Bob to stand 1 m from the spot, on its far side from the bed (the bed more than 15 m farther).
36. Set his Energy to 25: his `workTarget` is the spot.
37. Read the log once the 480 s are up (speed 3): "Completed human/sleep action (restored 55.0%)", and no `slept_in_bed` or `slept_on_ground` is added.
38. Spawn Al 60 m or more from both (`/api/dev/colonist?at=<x>,<y>&name=Al`).
39. Set Al's Energy to 25: his task reads "(using ground)" and he sleeps where he stands.
40. Read the log once the 480 s are up (speed 3): "Completed human/sleep action (restored 50.0%)".
41. Spawn Cy 1 m from Bob, near the bed.
42. Pause, and set Bob's Energy to 25 and Cy's Energy to 25.
43. Resume: one of them heads for the bed and the other sleeps on the spot or the ground; they never stand in the bed's strip together.
44. Read both once the 480 s are up (speed 3): each slept through to "Completed human/sleep action", and neither was woken.
45. Make a crated bed far from everyone (`/api/dev/package?def=StrawBed&at=<x>,<y>`).
46. Spawn Di 3 m from it and set her Energy to 25: she sleeps on the ground, "(using ground)", not at the crate.
47. Exit the game.

---

## Pass / fail

**Pass:** Bob lies down where he stands, stays still for 8 game hours, gains 50 Energy at the end and not
before, records one `slept_on_ground`, and a critical thirst wakes him to drink without paying the
sleep.

From step 17: the bed is crafted, stays crated, and is set up where the player places it; the spot is there
the moment it is placed; a sleep pays 70 in the bed, 55 on the spot, and 50 on the ground; the bed
wins over the spot unless the spot is more than 15 m nearer; one sleeper per bed; and a colonist who
has seen no bed, or only a crate, sleeps on the ground.

**Fail:** Bob walks somewhere to sleep with no bed known; Energy rises or falls during the sleep; the sleep
pays a value other than 50 on the ground; critical thirst leaves him asleep; a woken sleep pays out.
