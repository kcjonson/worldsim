# Scenario 28: Colonists enjoy nature

**Status:** ready  
**Last verified:** 2026-12-25, steps 1 to 21 on the round planet. 2026-11-29

A bored colonist walks to a spot a short way off and enjoys nature there, a long activity that restores a
little Recreation as it goes; ordinary hunger with food close by leaves him there while he is still bored,
critical hunger pulls him away, and he keeps what he gained. Spec:
[queries-and-chains.md](../../technical/queries-and-chains.md#enjoying-nature),
[needs.md](../../design/game-systems/colonists/needs.md#recreation).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081 (in a worktree, your own `--http-port`). Bob's id is in `/api/state?what=colonists`;
ids are large numbers (for example 4294967296), so copy it exactly.

Read the log with a bounded request, `curl.exe -m 3 http://127.0.0.1:8081/stream/logs`, soon after the step
that causes the line: it is a ring of the last 1000 entries. The run's log file under
`%TEMP%\world-sim\logs` has every line.

A game minute passes in a real second at 1x speed, so two game hours of enjoying nature is two real minutes.
Recreation drains 0.01 a game minute, 0.01 a real second at 1x.

---

## Steps

1. Wait 5 s after the game scene is up.
2. Set Bob's Recreation to 20 (`/api/dev/need?colonist=<id>&need=Recreation&value=20`): ok.
3. Read Bob in `what=colonists` within 5 s, or within 35 s when he was mid-harvest (a cut is 30 game minutes and runs to its end): `task.chain` is `human/enjoy_nature`, `task.reason` starts "Recreation at", and `task.workTarget` is within 30 m of Bob's `x`, `y`.
4. Read the log: an `[Action]` line for Bob reads "Started human/enjoy_nature action (7200.0s duration)".
5. Read Bob twice, 10 s apart: `action` is `human/enjoy_nature` both times, his `x`, `y` do not move, and `needs.recreation` has risen by about 0.7 (5 a game hour less its drain).
6. Read Bob's card in `/api/ui/tree` (the colonist list, top-left) and `layoutScale` in `/api/state?what=uiscale`, click the card, then press T (`/api/input?ev=keydown,t&ev=keyup,t`): the decision inspector opens bottom-left, and its "Selected:" line reads "Recreation at ...". The inspector is drawn from the live decision.
7. Read the "Selected:" line in `/api/ui/tree` three times, 2 s apart, while he acts: it reads "(0m away)" each time, and Bob stays on his spot.
8. Press T again: the inspector closes.
9. Give Bob food on the ground 4 m from him (`/api/dev/give?material=Berry&n=5&where=loose&at=<Bob x + 4>,<Bob y>`): ok.
10. Set Bob's Hunger to 40 (`/api/dev/need?colonist=<id>&need=Hunger&value=40`): ok.
11. Read Bob every 2 s for 10 s: `action` stays `human/enjoy_nature`, and he does not move (Recreation is below 30, and his spot is nearer than the food).
12. Set Bob's Recreation to 35: ok. Read Bob within 5 s: `action` is no longer `human/enjoy_nature`, and he eats food he carries (Quick Start crews often gather some early), his `task.reason` "Eating carried food", or walks to the berries, "Eating from a pile (NNm away)" or "Eating harvested food (NNm away)".
13. Set Bob's Recreation to 20 and read Bob within 10 s: `task.chain` is `human/enjoy_nature` again; read him every 5 s until he arrives (at most 60 s; his spot is up to 30 m off in a straight line, he walks 1.1 m a second on mud, and the way round trees is longer): `action` is `human/enjoy_nature`. Note his `needs.recreation`.
14. Give Bob food in his pack (`/api/dev/give?material=Berry&n=3&where=colonist&at=<Bob x>,<Bob y>`), then set his Hunger to 5: ok.
15. Read Bob within 2 s: `action` is `human/eat`, not `human/enjoy_nature`, and `needs.recreation` is no lower than step 13's value, less 0.01 a second since.
16. Read Bob every 2 s until `action` is no longer `human/eat` (a berry every 2 game minutes until Hunger reaches 95 or his pack is empty, about 8 s at 1x from 5): `needs.hunger` is above 90; within 10 s more `task.chain` is `human/enjoy_nature` (Recreation is still below 30).
17. Set Bob's Hunger, Thirst, Energy, Bladder, Digestion, and Hygiene to 100, so no ordinary need on his rung takes him, and his Recreation to 40. Read Bob every 10 s until `action` is no longer `human/enjoy_nature` (at most two minutes: a run under way runs to its end against lower rungs).
18. Set Bob's Recreation to 25 and wait 3 minutes, reading Bob every 30 s: he walks out and enjoys nature for two minutes (`action` is `human/enjoy_nature`), Recreation passes 30 partway and he keeps at it, and the log has "Completed human/enjoy_nature action (restored 10.0%)".
19. Read Bob after that: `task.chain` is no longer `human/enjoy_nature`, and Recreation is about 33.8 (25, plus 10, less 1.2 of drain), less a little for his walk out.
20. Read the run's log file under `%TEMP%\world-sim\logs` from the start of the run: no `[ERROR]` line.
21. Exit the game (`curl.exe "http://127.0.0.1:8081/api/control?action=exit"`): `{"status":"ok","action":"exit","shutdown":"complete"}`.

---

## Pass / fail

**Pass:** Bob walks a short way and enjoys nature, Recreation rises while he does, he stays on his spot
while ordinary hunger has food close by and Recreation is below 30, critical hunger pulls him away without
taking back what he gained, and a whole run lasts two game hours and pays 10.

**Fail:** Bob stands idle with Recreation below 30; Recreation rises only at the end of the action, or not
at all; the inspector's "Selected:" line reads a distance other than 0 m while he acts; ordinary hunger pulls him off his spot while
Recreation is below 30; the interruption drops Recreation back; the action runs on past two game hours or
ends when Recreation passes 30.
