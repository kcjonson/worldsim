# Scenario 28: Colonists enjoy nature

**Status:** ready  
**Last verified:** 2026-11-29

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

An action second is a game minute at 1x speed, so two game hours of enjoying nature is two real minutes.
Recreation drains 0.01 a second.

---

## Steps

1. Wait 5 s after the game scene is up.
2. Set Bob's Recreation to 20 (`/api/dev/need?colonist=<id>&need=Recreation&value=20`): ok.
3. Read Bob in `what=colonists` within 5 s: `task.chain` is `human/enjoy_nature`, `task.reason` starts "Recreation at", and `task.workTarget` is within 30 m of Bob's `x`, `y`.
4. Read the log: an `[Action]` line for Bob reads "Started human/enjoy_nature action (120.0s duration)".
5. Read Bob twice, 10 s apart: `action` is `human/enjoy_nature` both times, his `x`, `y` do not move, and `needs.Recreation` has risen by about 0.7 (5 a game hour less its drain).
6. Read Bob's card in `/api/ui/tree` (the colonist list, top-left) and `layoutScale` in `/api/state?what=uiscale`, click the card, press the info panel's eye button, then the dialog's TASKS tab: "Currently" reads "Recreation at ... (Xm away)" with a progress bar.
7. Read the TASKS tab twice more, 2 s apart: the "(Xm away)" does not change, and Bob stays on his spot.
8. Close the dialog.
9. Give Bob food on the ground 4 m from him (`/api/dev/give?material=Berry&n=5&where=loose&at=<Bob x + 4>,<Bob y>`): ok.
10. Set Bob's Hunger to 40 (`/api/dev/need?colonist=<id>&need=Hunger&value=40`): ok.
11. Read Bob every 2 s for 10 s: `action` stays `human/enjoy_nature`, and he does not move (Recreation is below 30, and his spot is nearer than the food).
12. Set Bob's Recreation to 35: ok. Read Bob within 5 s: `action` is no longer `human/enjoy_nature`, his `task.reason` starts "Hunger at", and he eats food he carries (Quick Start crews often gather some early) or walks to the berries.
13. Set Bob's Recreation to 20 and read Bob within 10 s: `task.chain` is `human/enjoy_nature` again; read him every 5 s until he arrives (at most 30 s): `action` is `human/enjoy_nature`. Note his `needs.Recreation`.
14. Give Bob food in his pack (`/api/dev/give?material=Berry&n=3&where=colonist&at=<Bob x>,<Bob y>`), then set his Hunger to 5: ok.
15. Read Bob within 2 s: `action` is `Eat`, not `human/enjoy_nature`, and `needs.Recreation` is no lower than step 13's value, less 0.01 a second since.
16. Read Bob every 5 s until `action` is no longer `Eat`: `needs.Hunger` is above 5; within 10 s more `task.chain` is `human/enjoy_nature` (Recreation is still below 30).
17. Set Bob's Recreation to 25 and wait 3 minutes, reading Bob every 30 s: he keeps enjoying nature until two minutes after the action started (`action` is `human/enjoy_nature`), Recreation passes 30 partway and he keeps at it, and the log has "Completed human/enjoy_nature action (restored 10.0%)".
18. Read Bob after that: `task.chain` is no longer `human/enjoy_nature`, and Recreation is between 30 and 35.
19. Read the run's log file under `%TEMP%\world-sim\logs` from the start of the run: no `[ERROR]` line.
20. Exit the game (`curl.exe "http://127.0.0.1:8081/api/control?action=exit"`): `{"status":"ok","action":"exit","shutdown":"complete"}`.

---

## Pass / fail

**Pass:** Bob walks a short way and enjoys nature, Recreation rises while he does, he stays on his spot
while ordinary hunger has food close by and Recreation is below 30, critical hunger pulls him away without
taking back what he gained, and a whole run lasts two game hours and pays 10.

**Fail:** Bob stands idle with Recreation below 30; Recreation rises only at the end of the action, or not
at all; the "(Xm away)" jitters while he stands still; ordinary hunger pulls him off his spot while
Recreation is below 30; the interruption drops Recreation back; the action runs on past two game hours or
ends when Recreation passes 30.
