# Scenario 21: Colonists wash

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet, steps 1 to 25 (the dialog's lines in 9 and 11 read on a second wash). 2026-12-12, every step, with the landing river drawn as water; 2026-11-30

A colonist low on Hygiene walks to water it knows and washes there, the way it drinks. Spec:
[needs.md](../../design/game-systems/colonists/needs.md#hygiene).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081. Quick Start lands about 28 m from a river and gives the crew memory of the landing area, so Bob
knows the water at once. Bob's id is in `/api/state?what=colonists`; ids are large numbers (for example 4294967296), so
copy it exactly.

`/stream/logs` never ends, so read it with a bounded request: `curl.exe -m 3 http://127.0.0.1:8081/stream/logs`.
It starts a ring of 1000 entries back, so read it soon after the step that causes the line. The run's log
file under `%TEMP%\world-sim\logs` has the same lines.

---

## Steps

1. Wait 5 s after the game scene is up: Bob has looked around and knows the river.
2. Note the highest `id` in Bob's `thoughts.recent` (none when the list is missing).
3. Read Bob's card in `/api/ui/tree` (the colonist list, top-left) and `layoutScale` in `/api/state?what=uiscale`: its ui px position times `layoutScale` is the point for `/api/input`.
4. Click Bob's card: the info panel opens at the bottom-left with tabs NEEDS, BIO, GEAR, LOG.
5. Press T (`/api/input?ev=keydown,t&ev=keyup,t`): the decision inspector opens.
6. Press the info panel's eye button: the colonist details dialog opens on its BIO tab.
7. Set Bob's Hygiene to 20 (`/api/dev/need?colonist=<id>&need=Hygiene&value=20`): ok.
8. Read the log (`curl.exe -m 3 http://127.0.0.1:8081/stream/logs`): an `[AI]` line for Bob starts "Hygiene at" and ends `→ chunk <band>,<number> + (x, y)`, metres from that chunk's middle; note that point as `x,y@chunk:<band>,<number>`.
9. While he walks, read `/api/ui/tree`: the inspector's "Selected:" line and the info panel's task line read "Hygiene at NN% (NNm away)", naming no place, and the dialog's "Currently:" line reads "Going to Hygiene".
10. Read `/api/dev/ground?pts=<x>,<y>` with step 8's point: `inWater` is true, or `toWaterM` is near 0, so the target is at the river.
11. While he washes (18 game minutes, 18 s at normal speed), read `/api/ui/tree`: the inspector's action line reads "Wash (NN%)", and the dialog's "Currently:" line reads "Fulfilling Hygiene".
12. Read the log again: an `[Action]` line for Bob reads "Started human/wash action (1080.0s duration)", so he walked there and began washing.
13. Read the log again: an `[Action]` line for Bob reads "Completed human/wash action (restored 100.0%)", about 18 s after the start.
14. Read Bob in `what=colonists`: `needs.hygiene` is above 99.
15. Read Bob's `thoughts.recent` entries newer than step 2's id: a hygiene-falls thought such as `filthy` (expected, since Hygiene was set to 20), then exactly one `freshly_washed`.
16. Pause the game (`/api/control?action=pause`): ok.
17. Set Bob's Thirst to 30 (`/api/dev/need?colonist=<id>&need=Thirst&value=30`): ok.
18. Set Bob's Hygiene to 30 (`/api/dev/need?colonist=<id>&need=Hygiene&value=30`): ok.
19. Resume the game (`/api/control?action=resume`): ok.
20. Read Bob in `what=colonists` every second (a drink is 3 game minutes, 3 s at normal speed): his `action` is `common/drink` first and `task.chain` is `common/drink_at_water`; note his `x`, `y` while he drinks.
21. Keep reading: his `action` turns `human/wash` after the drink and `task.chain` is `human/wash_at_water`, with his `x`, `y` within 0.5 m of step 20's, so he washes at the shore point he drank at.
22. Read Bob after both: `needs.thirst` and `needs.hygiene` are both above 90.
23. Press the dialog's NEEDS tab: Hygiene is listed under "Needs" with Hunger, Thirst, Energy, Bladder, Digestion, and Recreation, at full brightness.
24. Read the same tab below that group: Temperature alone is under "Comfort", dimmed.
25. Exit the game (`curl.exe "http://127.0.0.1:8081/api/control?action=exit"`): `{"status":"ok","action":"exit","shutdown":"complete"}`.

---

## Pass / fail

**Pass:** Bob walks to the river and washes, Hygiene rises to full, one `freshly_washed` arrives, and with
Thirst and Hygiene low he does both.

**Fail:** Bob stands still or wanders with low Hygiene while he knows water; the action at the water is
`common/drink` when he went to wash (`task.chain` is `human/wash_at_water`); Hygiene stays low after the wash; a second `freshly_washed` arrives for one
wash.
