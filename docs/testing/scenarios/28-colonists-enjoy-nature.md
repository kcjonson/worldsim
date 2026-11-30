# Scenario 28: Colonists enjoy nature

**Status:** ready  
**Last verified:** 2026-11-30

A bored colonist walks to a spot a short way off and enjoys nature there, a long activity that restores a
little Recreation as it goes; hunger pulls him away and he keeps what he gained. Spec:
[queries-and-chains.md](../../technical/queries-and-chains.md#enjoying-nature),
[needs.md](../../design/game-systems/colonists/needs.md#recreation).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081 (in a worktree, your own `--http-port`). Bob's id is in `/api/state?what=colonists`;
ids are large numbers (for example 4294967296), so copy it exactly.

Read the log with a bounded request, `curl.exe -m 3 http://127.0.0.1:8081/stream/logs`, soon after the step
that causes the line; the run's log file under `%TEMP%\world-sim\logs` has the same lines.

An action second is a game minute at 1x speed, so two game hours of enjoying nature is two real minutes.

---

## Steps

1. Wait 5 s after the game scene is up.
2. Set Bob's Recreation to 20 (`/api/dev/need?colonist=<id>&need=Recreation&value=20`): ok.
3. Read Bob in `what=colonists` within 2 s: `task.chain` is `human/enjoy_nature`, `task.reason` starts "Recreation at", and `task.workTarget` is within 30 m of Bob's `x`, `y`.
4. Read the log: an `[Action]` line for Bob reads "Started human/enjoy_nature action (120.0s duration)".
5. Read Bob twice, 10 s apart: `action` is `human/enjoy_nature` both times, his `x`, `y` do not move, and `needs.Recreation` has risen by about 0.7 (5 a game hour less its drain).
6. Read Bob's card in `/api/ui/tree` (the colonist list, top-left) and `layoutScale` in `/api/state?what=uiscale`, click the card, press the info panel's eye button, then the dialog's NEEDS tab: Recreation is under "Needs" with Hunger, Thirst, Energy, Bladder, Digestion, and Hygiene at full brightness; Temperature alone is under "Comfort", dimmed.
7. Press the dialog's TASKS tab: "Currently" reads "Recreation at ..." with a progress bar.
8. Close the dialog. Note Bob's `needs.Recreation`.
9. Give Bob food (`/api/dev/give?material=Berry&n=3&where=colonist&at=<Bob x>,<Bob y>`): ok.
10. Set Bob's Hunger to 5 (`/api/dev/need?colonist=<id>&need=Hunger&value=5`): ok.
11. Read Bob within 2 s: `action` is `Eat`, not `human/enjoy_nature`, and `needs.Recreation` is no lower than step 8's value, less 0.05 a second since.
12. Read Bob after he eats: `needs.Hunger` is above 5, and once nothing else is below its seek level `task.chain` is `human/enjoy_nature` again, since Recreation is still below 30.
13. Set Bob's Recreation to 25 and wait 2.5 minutes, reading Bob every 30 s: he enjoys nature for two minutes (`action` is `human/enjoy_nature`), Recreation passes 30 partway and he keeps at it, and the log has "Completed human/enjoy_nature action (restored 10.0%)".
14. Read Bob after that: `task.chain` is no longer `human/enjoy_nature`, and Recreation is about 33.
15. Read the load log from the start of the run: no `[ERROR]` line, and no `[WARN]` line but the font atlas ones.

---

## Pass / fail

**Pass:** Bob walks a short way and enjoys nature, Recreation rises while he does, hunger pulls him away
without taking back what he gained, a whole run lasts two game hours and pays 10, and the needs tab lists
Recreation with the needs he acts on.

**Fail:** Bob stands idle with Recreation below 30; Recreation rises only at the end of the action, or not
at all; the interruption drops Recreation back; the action runs on past two game hours or ends when
Recreation passes 30; Recreation is dimmed under "Comfort".
