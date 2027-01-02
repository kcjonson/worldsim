# Scenario 23: Colonists relieve themselves

**Status:** ready  
**Last verified:** 2027-01-01, steps 18 to 22, through the dev verbs. 2026-12-25 on the round planet, steps 1 to 17 and the exit. 2026-12-13

A colonist low on Bladder or Digestion picks a spot on the ground off the water, the best of 16 drawn within
20 m of him, relieves himself
there for 2, 4, or 5 game minutes (120, 240, or 300 game seconds in the log, about 2, 4, or 5 real seconds at 1x), a poop leaves a bio pile, and the next spot is drawn toward a pile he knows.
Spec: [needs.md](../../design/game-systems/colonists/needs.md#bladder--poop).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Bob's id
is in `/api/state?what=colonists`; copy it exactly. Keep time at normal speed. Run after scenario 22
in the same game is fine once his `action` is not `human/sleep`.

The Hole in the Ground (`HoleInTheGround`) is the one shipped latrine. Steps 1 to 18 are about the ground, so
have none within 300 m until step 19. The 300 m limit itself is covered by unit tests.

Read the log with a bounded request, `curl.exe -m 3 http://127.0.0.1:<PORT>/stream/logs`, soon after
the step that causes the line. An `[AI]` line ends with the chosen spot,
`→ chunk <band>,<number> + (x, y)`, metres from that chunk's middle (`ground` takes it as `x,y@chunk:<band>,<number>`);
the task's `workTarget` in `what=colonists` is the same spot in metres from the landing.

`thoughts.recent` shows only the 5 newest thoughts and others arrive on their own, so each step that
counts `sweet_relief` reads it straight after that relief, by `id` above the highest seen before.

---

## Steps

1. Wait 5 s after the game scene is up, then note the highest `id` in Bob's `thoughts.recent` (none when the list is missing), and his `x, y`.
2. Set Bob's Bladder to 25 (`/api/dev/need?colonist=<id>&need=Bladder&value=25`): the log has an `[AI]` line for Bob, "Bladder at 24%" or "Bladder at 25%"; note the spot (its `workTarget`). It is within 20 m of his `x, y`.
3. Read `/api/dev/ground?pts=<spot x>,<spot y>`: `valid` is true and `toWaterM` is above 1.9 (or null, water far off).
4. Read the log: "Started human/urinate action (120.0s duration)", then "Completed human/urinate action (restored 100.0%)", and no "Spawned Bio Pile" line.
5. Read Bob: `needs.bladder` is 100 (or a hair under) and `thoughts.recent` has exactly one new `sweet_relief`; note the highest `id`.
6. Set Bob's Digestion to 25: the log reads "Started human/defecate action (240.0s duration)".
7. Read the log: "Spawned Bio Pile at chunk <band>,<number> + (x, y)"; read `/api/dev/ground?pts=<x>,<y>@chunk:<band>,<number>` and note that point's `x, y` as `PX, PY`.
8. Read Bob: `needs.digestion` is 100 and `thoughts.recent` has exactly one new `sweet_relief`; note the highest `id`.
9. Pause and read `/api/dev/ground?pts=<PX+4>,<PY>;<PX+1>,<PY>`: both `valid`, `toWaterM` above 1.5. If not, use `PX-4` and `PX-1` in steps 10 and 11.
10. Note the highest `id` in Bob's `thoughts.recent`, teleport him to `PX+4, PY` (`/api/dev/teleport?colonist=<id>&to=<PX+4>,<PY>`), then set his Bladder and his Digestion to 25.
11. Resume: the `[AI]` line's spot is under 4 m from `PX, PY`, nearer the pile than he stood (see the retry note below).
12. From the final try, read the log: "Started human/relieve_both action (300.0s duration)", then one "Spawned Bio Pile" within 4 m of `PX, PY`.
13. From the final try, read Bob: `needs.bladder` and `needs.digestion` both 100, and `thoughts.recent` has exactly two new `sweet_relief` above the `id` noted in step 10.
14. Set Bob's Thirst to 40 and read the log until it shows "Started common/drink action", then pause: he stays at the shore.
15. Read Bob's `x, y` and `/api/dev/ground` there: `toWaterM` below 1.5.
16. Set his Bladder to 25 and resume.
17. Read the log after "Completed common/drink action": `/api/dev/ground` at the `[AI]` "Bladder at" line's spot reads `toWaterM` above 1.9, and "Started human/urinate action" follows; where he squats it is above 1.5.
18. Pause, draw a foundation about 10 m square round Bob and confirm it, so it stays a blueprint. Set his Digestion to 25 and resume: the `[AI]` line's spot is off the blueprint, and so is the pile.
19. Spawn a hole 10 m from Bob, in his sight (`/api/dev/spawn?def=HoleInTheGround&at=<x>,<y>&n=1&scatter=0`), and set his Digestion to 25: he walks to the hole, the log reads "Completed human/defecate action", his Digestion is 100, and no "Spawned Bio Pile" line follows.
20. Teleport a second colonist to 5 to 10 m from the hole, in sight of it, and set both their Digestions to 25 in one pause, then resume: one uses the hole, the other goes on the ground at once, and one pile is spawned, away from the hole.
21. Set Bob's Digestion to 25 and, while he walks to it, select the hole and press **Remove** in its panel: once he sees it is gone he picks a spot on the ground, and leaves a pile there.
22. Spawn another hole by him, set his Digestion to 25, and press **Remove** in its panel while he uses it: he finishes, his Digestion is 100, and there is no pile.
23. Exit the game (`/api/control?action=exit`).

---

## Pass / fail

**Pass:** each relief picks valid ground more than 1.9 m from water and happens more than 1.5 m from it, logs 120.0s for Bladder, 240.0s for
Digestion, and 300.0s for both (game seconds; about 2, 4, and 5 real seconds at 1x), refills what it served, and only a poop on the ground leaves a bio pile; a known pile
draws the next spot toward it. A hole is used by one colonist at a time and leaves no pile.

**Fail:** a chosen spot within 1.9 m of water, or a relief within 1.5 m of it; Bob stands still or wanders with Bladder or
Digestion below 30; a pee leaves a bio pile; a combined relief leaves two piles or logs other than
300.0s (about 5 real seconds at 1x); a spot more than 20 m from him; three tries of step 11 in a row with no spot nearer the
pile than he stood; a pile left by somebody who used the hole; two in the hole at once, or one waiting for it.

---

## Notes

Step 11's spot is the best of 16 random points, so about one try in four lands on Bob's far side. On a
miss, let the relief finish, take its new pile as `PX, PY`, and repeat steps 9 to 11 (step 10 notes a
fresh highest `id` each time), up to three tries in all; steps 12 and 13 read the final try.

Bob arrives within about half a meter of the spot, short of it on the side he came from, and squats
where he stops, so in step 17 the squat point (his `x, y` while his `action` is `human/urinate`) can be up to 0.4 m nearer
the water than the spot he chose.
