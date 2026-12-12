# Scenario 32: Low mood

**Status:** ready  
**Last verified:** 2026-12-12: steps 3 to 9 and 15 to 19, 21, and 22 in one game by dev verbs, read from screenshots at 100% and 120%; steps 1, 2, 10 to 14 in the game before (the toast press with a second colonist)

A colonist whose mood falls far enough is named in a warning toast, once a drop: hovering at the band's edge tells
the player nothing more for six game hours, though a fall to a worse band does. A low colonist's info panel names
what pulls his mood down under its band. No low-mood behavior ships, so the dev verb that starts one says so.
Specs: [Mood](../../design/game-systems/colonists/mood.md) (Where it shows in the UI, Toasts and alerts) and
[Behavior data migration](../../technical/behavior-data-migration.md) (ticket 43, stage 3 design).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on
127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). `ID` is Bob's id from
`/api/state?what=colonists`. A mood is lowered with thoughts, never by emptying needs: a critical need would end
any episode. Some thoughts weigh differently with a colonist's attributes (`accident_in_public` is -8, not -20, at
Sanity 15 and up), so step 3 sets the ones they read to the middle.

---

## Steps

1. `/api/dev/episode?colonist=ID&behavior=human/vent`: a 400, `{"error":"episode: no low-mood behavior is loaded"}`.
2. `/api/state?what=colonists`: Bob has `"episode":null` and `"affinities":[]`.
3. `/api/dev/attribute?colonist=ID&attribute=sanity&value=10`, and the same for `social_need` and `kindness`.
4. Select Bob: his mood bar reads "100% Content" (or a little under) and there is no "Mood cause" line.
5. `/api/dev/thought?colonist=ID&type=bottled_up` 30 times.
6. `/api/dev/thought?colonist=ID&type=accident_in_public` once: `what=colonists` shows his mood target at 20.
7. `/api/dev/time?skip=13h`: his mood reads 30 to 40, band Low, and no toast names him.
8. His panel: "Mood cause: Bottled up" under the bar.
9. `/api/dev/time?skip=2h`: his mood is under 30; a warning toast reads "Bob" over "Very low".
10. `/api/dev/time?skip=1h`: no second toast.
11. Move the camera away: `/api/control?action=camera&x=100&y=100`.
12. Press his toast while it shows (it stays 8 s): Bob is selected.
13. The camera is centred on him.
14. His panel: the bar reads his percent (20 to 29) and "Very low"; under it, "Mood cause: Bottled up".
15. `/api/dev/thought?colonist=ID&type=ate_good_meal`, then `type=talked_with_friend`, then `type=slept_in_bed`: his target reads 34.
16. `/api/dev/time?skip=2h`: his band is Low again.
17. `/api/dev/thought?colonist=ID&type=slept_on_ground`: his target falls under 30.
18. `/api/dev/time?skip=2h`: his band is Very low again, within six game hours of the first toast: no new toast.
19. Spawn a colonist (`/api/dev/colonist?at=<x,y near Bob>&name=Mara`) and give her `accident_in_public` alone:
    she stays Content, and her panel shows no "Mood cause" line.
20. Give Mara `bottled_up` 30 times and skip 10 game hours: she is below Content, and her panel reads "Mood cause: Bottled up".
21. `/api/ui/lint` with a panel open: `"count":0`.
22. Escape, Settings, Interface size 120%, Back, Escape; select Bob: the cause line fits, and `/api/ui/lint` is `"count":0`.
