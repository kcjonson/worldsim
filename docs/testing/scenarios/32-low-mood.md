# Scenario 32: Low mood

**Status:** ready  
**Last verified:** 2026-12-12: steps 1 to 9 and 23 to 49 by dev verbs and screenshots at 100% and 120%; steps 10 to 22 in the game before; steps 50 to 63 by dev verbs, state readbacks, and screenshots at 100% and 120%, with Clementine and Rosalind in Rin's place

A colonist whose mood falls far enough is named in a warning toast, once a drop: hovering at the band's edge tells
the player nothing more for six game hours, though a fall to a worse band does. A low colonist's info panel names
what pulls his mood down under its band. Below his roll line he has episodes: the quiet ones hold it together, dawdle,
wander off alone, sleep in, or go wherever, each with a "Low mood" badge on his card, an orange marker over his head,
and a Log entry with what set it off, and none with a toast. The social ones vent to, snipe at, or argue with another
colonist, or mope among them, each with a warning toast as it starts, and leave the others a thought while they keep
doing what they were doing. Specs: [Mood](../../design/game-systems/colonists/mood.md)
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

1. `/api/dev/episode?colonist=ID&behavior=human/binge_eat`: a 400, `episode: "human/binge_eat" is no low-mood behavior #ID has`.
2. `/api/state?what=colonists`: Bob has `"episode":null`, and `affinities` lists `human/hold_it_together`,
   `human/dawdle`, `human/wander_off`, `human/oversleep`, `human/go_anywhere`, `human/vent`, `human/snipe`,
   `human/argue`, and `human/spread_gloom`.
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

23. Spawn a Crafting Area near Bob (`/api/dev/spawn?def=CraftingArea&at=<x+4>,<y>&n=1&scatter=0`; another spot if refused).
24. Spawn Woody Bushes, Reeds, and Small Stones near him as scenario 01 does.
25. `/api/dev/craft?recipe=Recipe_AxePrimitive&n=1&at=<station>`: Bob cuts and carries for it, then crafts, his card reading the work.
26. While he works, `/api/dev/episode?colonist=ID&behavior=human/hold_it_together`: `what=colonists` shows the same chain, step, and action as before, `"episode":null`; no badge, no marker.
27. His Log (All): a "Kept it together. Resigned. Mood cause: Bottled up" block; his Needs breakdown's "Bottled up" count is one higher.
28. `/api/dev/need?colonist=MARA&need=energy&value=25`: Mara lies down to sleep.
29. `/api/dev/episode?colonist=MARA&behavior=human/hold_it_together`: she sleeps on, her card reading her sleep.
30. `/api/dev/episode?colonist=MARA&behavior=human/dawdle`: a 400, `episode: #MARA is asleep, and "human/dawdle" would wake him`.
31. `/api/dev/episode?colonist=ID&behavior=human/dawdle`: Bob stops where he is; no toast.
32. His card reads "Dawdling" on an empty track with a "LOW MOOD" badge beside his name; a small orange marker stands over his head.
33. His panel's task line reads "Dawdling" with no percent and an empty bar.
34. His Log: a "Dragged my feet. Bored. Mood cause: Bottled up" block, with one of its lines under it.
35. Press Draft on his panel (it takes direct control): a toast, "Bob" over "Needs a moment before taking orders"; he is not taken over.
36. `/api/dev/order?colonist=ID&order=relieve_here`: a 400, `order: #ID is in an episode`.
37. `/api/ui/lint` with his card showing the badge: `"count":0`.
38. Escape, Settings, Interface size 120%, Back, Escape; `/api/ui/lint`: `"count":0`; then back to 100% the same way.
39. Give him `ate_good_meal`, `talked_with_friend`, and `slept_in_bed` (step 15), then `/api/dev/time?skip=30m` at a time: the episode ends as his mood reaches his roll line (45 at Sanity 10, 35 at Sanity 20), the badge and the marker gone.
40. `/api/dev/episode?colonist=ID&behavior=human/wander_off`: his card reads "Wandering off alone" with the badge; he walks 15 to 30 m off, the marker over him, and stands there.
41. Once he stands there, `/api/dev/time?skip=3h`: the episode is over, the badge and marker gone; his Log has "Walked it off. Relieved. +3 mood, 6 hours" after a "Wandered off alone" block.
42. `/api/dev/episode?colonist=ID&behavior=human/oversleep`: his card reads "Sleeping in" with the badge; he lies down where he is, or walks to a bed he knows within 50 m.
43. `/api/dev/time?speed=3`, and watch `what=colonists`: rested, he only lies in, and his `"episode"` turns null after about 4 game hours; tired (energy 50 first), he sleeps until his energy is full, then lies in 4 h more.
44. `/api/dev/time?speed=1`: his Log has "Slept it off" after a "Stayed in bed" block.
45. `/api/dev/need?colonist=ID&need=bladder&value=50`.
46. `/api/dev/episode?colonist=ID&behavior=human/go_anywhere`: his card reads "Going wherever"; he relieves himself where he stands for 5 game minutes (5 s at speed 1), and a bio pile is left there; the episode ends with the act; his Log has a "Went wherever" block.
47. Where a tree's canopy covers Bob during an episode, the marker still shows over his head, above the canopy.
48. Spawn Rin beside Bob (`/api/dev/colonist?at=<x+2>,<y>&name=Rin`), who stays Content.
49. Lower Bob's mood under 30 (steps 5 and 6, then a skip) and set `/api/dev/time?speed=3`: within a few real minutes `what=colonists` shows an episode Bob rolled himself (at mood 20 the roll's chance is about 12% a game hour), its label on his card with the badge, while Rin's `episode` stays null; set `speed=1`.

### The social episodes

Wait out any episode Bob is in. `RIN` is Rin's id (step 48).

50. Spawn Clementine 3 m from Bob (`/api/dev/colonist?at=<x>,<y+3>&name=Clementine`); `CLEM` is her id.
51. Hold Rin still: select him and press Draft on his panel; he stands where he is until you release him (Draft again). Then `/api/dev/teleport?colonist=ID&to=<Rin's x - 2>,<Rin's y>`.
52. `/api/dev/episode?colonist=ID&behavior=human/vent&target=RIN`: his card reads "Venting" with the badge; his panel's task line reads "Venting to Rin"; he walks to stand beside Rin.
53. As he gets there: a warning toast, "Bob" over "Venting to Rin", once.
54. Move the camera away (`/api/control?action=camera&x=100&y=100`), read `/api/state?what=camera`, and press the toast while it shows (8 s): Bob is selected and `/api/state?what=camera` reads his position.
55. Rin stands where he was held; nothing about him changes but his mood.
56. 10 game minutes after he got there the episode ends: Rin's Log has "Got an earful from Bob. Weary. -2 mood, 6 hours"; Bob's has "Got it off my chest. Relieved. +8 mood, 12 hours" after a "Vented to Rin" block.
57. `/api/dev/episode?colonist=ID&behavior=human/snipe&target=RIN`: his card reads "Sniping", the toast "Bob" over "Sniping at Rin" as he reaches Rin; 2 game minutes later Rin's Log has "Sniped at by Bob. Annoyed. -4 mood, 12 hours", and Bob's a "Snapped at Rin" block and no relief.
58. `/api/dev/episode?colonist=ID&behavior=human/argue&target=CLEM`: his card reads "Arguing"; his panel's task line and the toast read "Arguing with Clementine". Clementine is not held, so she may wander more than 5 m off and end it sooner; either way her Log gets "Argued at by Bob. Annoyed. -4 mood, 12 hours" (Furious, -6, at Civility 6 or less) and Bob's "Said my piece. Smug. +3 mood, 6 hours".
59. While his card reads "Arguing" (step 58): `/api/ui/lint` gives `"count":0`; then at Interface size 120% (Escape, Settings, 120%, Back, Escape) and a fresh step 58, the same; back to 100%.
60. Teleport Clementine within 3 m of Bob and Rin, with Rin still held: `/api/dev/episode?colonist=ID&behavior=human/spread_gloom`: his card reads "Moping", the toast "Bob" over "Moping"; Rin and Clementine have "Sat near a raincloud. Uneasy. -2 mood, 6 hours" with the line "Bob is a whole raincloud."; an hour later it is over, with no relief.
61. Release Rin (Draft), let him fall asleep (`/api/dev/need?colonist=RIN&need=energy&value=25`), then `/api/dev/episode?colonist=ID&behavior=human/vent&target=RIN`: a 400, `episode: "human/vent" finds no target #RIN for #ID`.
62. With Rin awake 4 m off, `/api/dev/need?colonist=RIN&need=energy&value=25` and at once `/api/dev/episode?colonist=ID&behavior=human/snipe&target=RIN`: Rin lies down before Bob gets there, and the episode ends with no toast, no relief, and no thought for Rin.
63. Start a vent at Clementine and, once Bob is venting, `/api/dev/kill?colonist=CLEM`: the episode ends at once, with no relief and no thought.
