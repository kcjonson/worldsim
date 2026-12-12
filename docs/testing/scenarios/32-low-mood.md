# Scenario 32: Low mood

**Status:** ready  
**Last verified:** 2026-12-12: steps 1 to 8 in one game by dev verbs, the header and the toast read from screenshots at 100% and 120%

A colonist whose mood falls far enough is named in a warning toast, once a drop, and his info panel names what
pulls his mood down under its band. No low-mood behavior ships, so the dev verb that starts one says so. Specs:
[Mood](../../design/game-systems/colonists/mood.md) (Where it shows in the UI, Toasts and alerts) and
[Behavior data migration](../../technical/behavior-data-migration.md) (ticket 43, stage 3 design).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on
127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). `ID` is Bob's id from
`/api/state?what=colonists`. A mood is lowered with thoughts, never by emptying needs: a critical need would end
any episode.

---

## Steps

1. `/api/dev/episode?colonist=ID&behavior=human/vent`: a 400, `{"error":"episode: no low-mood behavior is loaded"}`.
2. `/api/state?what=colonists`: Bob has `"episode":null` and `"affinities":[]`.
3. `/api/dev/thought?colonist=ID&type=bottled_up` 30 times and `type=accident_in_public` once, then
   `/api/dev/time?skip=13h`: his mood is in the 30s, "Low", and no toast names him.
4. `/api/dev/time?skip=2h`: his mood is below 30; a warning toast reads "Bob" over "Very low", once.
5. `/api/dev/time?skip=1h`: no second toast.
6. Move the camera away (`/api/control?action=camera&x=100&y=100`) and press his toast (it stays 8 s): he is
   selected and the camera centres on him.
7. His info panel: the mood bar reads "24% Very low" (his percent), and under it "Mood cause: Bottled up". Select a
   colonist with every need met and no bad thought: the bar reads "100% Content" and there is no cause line.
8. Give a colonist with every need met `accident_in_public` alone and select him: "Mood cause: Had an accident in
   public" fits the panel; `/api/ui/lint` answers `"count":0`, at 100% and again at 120% (Escape, Settings,
   Interface size 120%, Back, Escape).
