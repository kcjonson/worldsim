# Scenario 32: Low mood

**Status:** ready  
**Last verified:** 2026-12-12: steps 1 to 9 and 23 to 39 by dev verbs and screenshots at 100% and 120% (step 23's work was a queued axe at a Crafting Area, the wood haul not taken up); steps 10 to 22 in the game before

A colonist whose mood falls far enough is named in a warning toast, once a drop: hovering at the band's edge tells
the player nothing more for six game hours, though a fall to a worse band does. A low colonist's info panel names
what pulls his mood down under its band. Below his roll line he has episodes: the quiet ones hold it together, dawdle,
wander off alone, sleep in, or go wherever, each with a "Low mood" badge on his card, an orange marker over his head,
and a Log entry with what set it off, and none with a toast. Specs: [Mood](../../design/game-systems/colonists/mood.md)
(Behaviors, Where it shows in the UI, Toasts and alerts) and
[Behavior data migration](../../technical/behavior-data-migration.md) (ticket 43, stage 3 design).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on
127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). `ID` is Bob's id from
`/api/state?what=colonists`. A mood is lowered with thoughts, never by emptying needs: a critical need would end
any episode. Some thoughts weigh differently with a colonist's attributes (`accident_in_public` is -8, not -20, at
Sanity 15 and up), so step 3 sets the ones they read to the middle. Once Bob is under his roll line he may have
episodes of his own between steps; that is the game, and `what=colonists` shows the one he is in.

---

## Steps

1. `/api/dev/episode?colonist=ID&behavior=human/vent`: a 400, `episode: "human/vent" is no low-mood behavior #ID has`.
2. `/api/state?what=colonists`: Bob has `"episode":null`, and `affinities` lists `human/hold_it_together`,
   `human/dawdle`, `human/wander_off`, `human/oversleep`, and `human/go_anywhere`.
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

### The quiet episodes

Interface size back to 100%. `MARA` is Mara's id; `<x,y>` is where Bob stands. Wait out any episode he is in first.

23. Spawn a Crafting Area near Bob, Woody Bushes, Reeds, and Small Stones as in scenario 01, and queue `/api/dev/craft?recipe=Recipe_AxePrimitive&n=1&at=<station>`: Bob cuts and carries for it, then crafts, his card reading the work.
24. While he works, `/api/dev/episode?colonist=ID&behavior=human/hold_it_together`: `what=colonists` shows the same chain, step, and action as before, `"episode":null`; his card has no badge and his head no marker.
25. His Log (All): a "Kept it together. Resigned. Mood cause: Bottled up" block; his Needs breakdown's "Bottled up" count is one higher.
26. `/api/dev/need?colonist=MARA&need=energy&value=25`, and once she sleeps, `/api/dev/episode?colonist=MARA&behavior=human/hold_it_together`: she sleeps on, her card reading her sleep.
27. `/api/dev/episode?colonist=MARA&behavior=human/dawdle` while she sleeps: a 400, `episode: #MARA is asleep, and "human/dawdle" would wake him`.
28. `/api/dev/episode?colonist=ID&behavior=human/dawdle`: Bob stops where he is; his card reads "Dawdling", with no percent, and a "LOW MOOD" badge beside his name; a small orange marker stands over his head; no toast.
29. His Log: a "Dragged my feet. Bored. Mood cause: Bottled up" block, with one of its lines under it.
30. Press Draft on his panel (it takes direct control): a toast, "Bob" over "Needs a moment before taking orders"; he is not taken over.
31. `/api/dev/order?colonist=ID&order=relieve_here`: a 400, `order: #ID is in an episode`.
32. `/api/ui/lint` with his card showing the badge: `"count":0`; the same at Interface size 120% (Escape, Settings, Back, Escape), then back to 100%.
33. `/api/dev/time?skip=6h`: `what=colonists` has his `"episode":null`; the badge and the marker are gone.
34. `/api/dev/episode?colonist=ID&behavior=human/wander_off`: his card reads "Wandering off alone" with the badge; he walks 15 to 30 m off, the marker over him, and stands there.
35. `/api/dev/time?skip=3h`: the episode is over, the badge and marker gone; his Log has "Walked it off. Relieved. +3 mood, 6 hours" after a "Wandered off alone" block.
36. `/api/dev/episode?colonist=ID&behavior=human/oversleep`: his card reads "Sleeping in" with the badge; he lies down where he is, or walks to a bed within 50 m.
37. `/api/dev/time?speed=3` until `what=colonists` has his `"episode":null` (about 12 game hours: the night's sleep and 4 h more), then `speed=1`: his Log has "Slept it off" after a "Stayed in bed" block.
38. `/api/dev/need?colonist=ID&need=bladder&value=50`, then `/api/dev/episode?colonist=ID&behavior=human/go_anywhere`: his card reads "Going wherever"; he relieves himself where he stands and a bio pile is left there; the episode ends at once with the act; his Log has a "Went wherever" block.
39. Spawn Rin beside Bob (`/api/dev/colonist?at=<x+2>,<y>&name=Rin`), who stays Content, and set `/api/dev/time?speed=3`: within a few real minutes `what=colonists` shows an episode Bob rolled himself (under 30, about one in eight game hours), its label on his card with the badge, while Rin's `episode` stays null; set `speed=1`.
