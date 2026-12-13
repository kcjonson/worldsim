# Scenario 32: Low mood

**Status:** ready  
**Last verified:** 2026-12-12: steps 1 to 9 and 23 to 49 by dev verbs and screenshots at 100% and 120%; steps 10 to 22 in the game before; steps 50 to 63 by dev verbs, state readbacks, and screenshots at 100% and 120%, with Clementine and Rosalind in Rin's place; steps 65, 67, 103 to 107 run step by step in the game by dev verbs and state readbacks, with listeners held by teleporting them again rather than Draft; the rest of 50 to 67 and 99 to 108 shown in the game as bursts (all four behaviors, the task line's count, one Log entry per receiver with its count, a switch of listener, a listener given up on as he walked off, the marker's flash at each burst, the longest line whole in the Log, and lint at 100% and 120%), not run step by step; steps 109 to 119 run in the game by dev verbs, state readbacks, the ui tree, and screenshots, lint at 100% and 120%, with "Eats the last of everything" made a third tendency at 120% to show the longest name whole

A colonist whose mood falls far enough is named in a warning toast, once a drop: hovering at the band's edge tells
the player nothing more for six game hours, though a fall to a worse band does. A low colonist's info panel names
what pulls his mood down under its band. Below his roll line he has episodes: the quiet ones hold it together, dawdle,
wander off alone, sleep in, or go wherever, each with a "Low mood" badge on his card, an orange marker over his head,
and a Log entry with what set it off, and none with a toast. The social ones vent to, snipe at, or argue with another
colonist, or mope among them, each with a warning toast as it starts, and leave the others a thought while they keep
doing what they were doing. The food and property ones stress eat, eat the last of a food, hoard food, scatter a
storage container's goods, or relieve themselves at a station, each with a warning toast, taking from colony stock
even what another colonist was on his way to. A behavior he keeps coming back to becomes a tendency, named in his
dossier's Bio with how often he did it this season. Specs: [Mood](../../design/game-systems/colonists/mood.md)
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

1. `/api/dev/episode?colonist=ID&behavior=human/soil_bed`: a 400, `episode: "human/soil_bed" is no low-mood behavior #ID has`.
2. `/api/state?what=colonists`: Bob has `"episode":null`, and `affinities` lists `human/hold_it_together`,
   `human/dawdle`, `human/wander_off`, `human/oversleep`, `human/go_anywhere`, `human/vent`, `human/snipe`,
   `human/argue`, `human/spread_gloom`, `human/binge_eat`, `human/eat_the_last`, `human/hoard`,
   `human/scatter_stockpile`, and `human/relieve_on_station`.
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

50. Spawn Clementine 40 m from Bob (`/api/dev/colonist?at=<x>,<y+40>&name=Clementine`), out of reach of a vent; `CLEM` is her id.
51. Hold Rin still: select him and press Draft on his panel; he stands where he is until you release him (Draft again). Then `/api/dev/teleport?colonist=ID&to=<Rin's x - 2>,<Rin's y>`.
52. `/api/dev/episode?colonist=ID&behavior=human/vent&target=RIN`: his card reads "Venting" with the badge; his panel's task line reads "Venting to Rin"; he walks to stand beside Rin.
53. As he starts talking: a warning toast, "Bob" over "Venting to Rin", once.
54. Move the camera away (`/api/control?action=camera&x=100&y=100`), read `/api/state?what=camera`, and press the toast while it shows (8 s): Bob is selected and `/api/state?what=camera` reads his position.
55. Rin stands where he was held; nothing about him changes but his mood.
56. Watch Bob: he vents a minute at a time with a short pause between, six times within 10 game minutes; the marker over his head flashes as each begins, and his task line counts up from "Venting to Rin, 1 of 6" to "6 of 6".
57. Rin's Log while it runs: one "Got an earful from Bob" entry, its count rising to x6 and its line changing with each burst, ending "Got an earful from Bob x6. Weary. -2 mood, 6 hours".
58. Bob's Log once it ends: "Got it off my chest. Relieved. +8 mood, 12 hours" after a "Vented to Rin" block.
59. `/api/dev/episode?colonist=ID&behavior=human/snipe&target=RIN`: his card reads "Sniping", the toast "Bob" over "Sniping at Rin" as the first remark begins; ten quick remarks within 10 game minutes leave Rin's Log one "Sniped at by Bob x10. Annoyed. -4 mood, 12 hours", and Bob's a "Snapped at Rin" block and no relief.
60. Teleport Clementine 3 m from Bob (`/api/dev/teleport?colonist=CLEM&to=<x>,<y+3>`), and Rin, still held, 35 m from Bob, out of his range, so the argument has only Clementine to go to.
61. `/api/dev/episode?colonist=ID&behavior=human/argue&target=CLEM`: his card reads "Arguing"; his panel's task line and the toast read "Arguing with Clementine". Clementine is not held, so she may wander off; Bob follows her between bursts while she stays within 30 m, and the episode is over if she walks past it. Her Log gets one "Argued at by Bob" growing with each burst she heard (to -4, Annoyed; to -6, Furious, at Civility 6 or less), and Bob's "Said my piece. Smug." up to +3 mood, 6 hours, by the bursts he got out.
62. While his card reads "Arguing" (step 61): `/api/ui/lint` gives `"count":0`; then at Interface size 120% (Escape, Settings, 120%, Back, Escape) and a fresh step 61, the same; back to 100%.
63. Teleport Rin, still held, 4 m from Bob and Clementine 6 m from Rin: `/api/dev/episode?colonist=ID&behavior=human/spread_gloom`: his card reads "Moping", the toast "Bob" over "Moping" as the first spell begins; he walks over to either of them, mopes there 5 game minutes, then walks to either again, likelier the one he has moped beside less, six times within the hour, ending with no relief.
64. Rin's and Clementine's Logs: each has one "Sat near a raincloud. Uneasy." growing with the spells he saw (x3 is -1, x6 is -2), its line changing with each.
65. Release Rin (Draft), let him fall asleep (`/api/dev/need?colonist=RIN&need=energy&value=25`), then `/api/dev/episode?colonist=ID&behavior=human/vent&target=RIN`: a 400, `episode: "human/vent" finds no target #RIN for #ID`.
66. With Rin awake 4 m off, `/api/dev/need?colonist=RIN&need=energy&value=25` and at once `/api/dev/episode?colonist=ID&behavior=human/snipe&target=RIN`: Rin lies down before Bob gets there, and the episode ends with no toast, no relief, and no thought for Rin.
67. Start a vent at Clementine and, once her Log reads "Got an earful from Bob x2", `/api/dev/kill?colonist=CLEM`: with Rin asleep there is nobody else to go to, so the episode ends at his next pick, after the pause at most; Bob's Log has "Got it off my chest" at +3 for the two bursts he got out, and nothing more is said.

### Food, stores, and stations

Wait out any episode Bob is in, and release Rin. `<x,y>` is where Bob stands; `/api/state?what=storage` reads each
storage container's goods.

68. Spawn a Storage Box 4 m from Bob: `/api/dev/spawn?def=StorageBox&at=<x+4>,<y>&n=1&scatter=0`.
69. `/api/dev/give?material=Berry&n=60&where=storage&at=<x+4>,<y>`: `what=storage` reads 60 Berries in it.
70. `/api/dev/need?colonist=ID&need=hunger&value=100`.
71. Lower Bob's mood under 30 (steps 5 and 6) and set `/api/dev/time?speed=3`.
72. Once his `lastRoll` in `what=colonists` changes: `human/binge_eat` is not among the behaviors it weighed (he is full), and `human/hoard` is; set `speed=1` and wait out any episode he rolled.
73. `/api/dev/need?colonist=ID&need=hunger&value=40`.
74. `/api/dev/episode?colonist=ID&behavior=human/binge_eat`: his card reads "Stress eating" with the badge; he walks to the Storage Box, and no toast comes on the way.
75. As he takes from it: a warning toast, "Bob" over "Stress eating", once; `what=storage` reads 58 Berries.
76. He eats them where he stands; the episode ends at full hunger, and his Log has "Comfort food. Content. +3 mood, 6 hours" after a "Stress ate" block.
77. `/api/dev/episode?colonist=ID&behavior=human/hoard`: his card reads "Hoarding food"; the toast comes as he takes, not on the way.
78. He takes every Berry the Storage Box holds (58 at 0.15 kg fit his pack): `what=storage` reads it empty, `what=colonists` has 58 more Berries in his pack, and his Log has "Felt prepared".
79. `/api/dev/need?colonist=ID&need=hunger&value=40`: he eats from his pack and does not walk to the Storage Box; nothing carries his hoard back to it.
80. `/api/dev/give?material=Berry&n=2&where=storage&at=<x+4>,<y>`: `what=storage` reads 2 Berries in all the colony's storage containers.
81. `/api/dev/need?colonist=ID&need=hunger&value=40`.
82. `/api/dev/episode?colonist=ID&behavior=human/eat_the_last`: his panel's task line and the toast read "Eating the last Berry", his card "Eating the last"; he eats both, the Storage Box is empty, and his Log has "Had the last of it" after an "Ate the last Berry" block.
83. `/api/dev/give?material=Berry&n=2&where=storage&at=<x+4>,<y>`.
84. `/api/dev/need?colonist=ID&need=hunger&value=40`.
85. `/api/dev/need?colonist=RIN&need=hunger&value=20`: Rin sets off for the Storage Box.
86. While Rin is on his way, `/api/dev/episode?colonist=ID&behavior=human/eat_the_last`: Rin turns for other food he knows, or goes without, and never takes those two; once Bob's episode is over, Rin's Log has "Bob ate the last of it. Annoyed. -2 mood, 6 hours".
87. `/api/dev/give?material=Wood&n=30&where=storage&at=<x+4>,<y>`.
88. Hold Rin within sight of the Storage Box (Draft).
89. `/api/dev/episode?colonist=ID&behavior=human/scatter_stockpile`: his card reads "Making a mess", the toast "Bob" over "Making a mess of the stores" as he takes; he takes a packful of Wood, walks 2 to 6 m, and drops it in a loose pile.
90. As the pile lands, Rin's Log has "Watched Bob trash the stores. Annoyed. -4 mood, 12 hours"; once it is over, Bob's has "Let off steam. Relieved. +8 mood, 12 hours".
91. Release Rin (Draft): within a few game minutes a colonist hauls the scattered pile back to storage.
92. `/api/dev/episode?colonist=ID&behavior=human/scatter_stockpile` once more.
93. As he lifts the Wood, `/api/dev/need?colonist=ID&need=energy&value=5`: the episode ends, the Wood goes down in a pile where he stands, nobody gets "Watched Bob trash the stores", and he has no relief.
94. Spawn a Workbench 3 m from Bob.
95. `/api/dev/need?colonist=ID&need=bladder&value=50`.
96. `/api/dev/episode?colonist=ID&behavior=human/relieve_on_station`: his task line and the toast read "Fouling the Workbench", his card "Fouling a station"; he relieves himself at its foot for 5 game minutes, and a bio pile stays there; his Log has "Petty revenge" after a "Left a present by the Workbench" block.
97. `/api/dev/craft?recipe=StrawBed&n=1&at=<the Workbench>`: colonists still walk past the pile and craft at the Workbench, and `what=stations` reads it usable.
98. `/api/ui/lint` with his card showing "Making a mess" or "Stress eating": `"count":0`; the same at Interface size 120%.

### Who he goes to

Wait out any episode Bob is in. Rin slept in step 65: `/api/dev/need?colonist=RIN&need=energy&value=100`, and wait
until `what=colonists` shows him awake. Spawn Ada (`/api/dev/colonist?at=<x>,<y+60>&name=Ada`); `ADA` is her id.
Draft takes direct control of one colonist at a time, so hold Rin still with Draft and keep Ada where a step puts
her by teleporting her there again if she wanders; keep every other colonist more than 30 m from Bob.

99. Teleport Rin 2 m from Bob, then `/api/dev/episode?colonist=ID&behavior=human/vent&target=RIN`: Bob walks up and vents.
100. Once his task line reads "Venting to Rin, 1 of 6", teleport Rin 8 m away: Bob walks after him, and the next burst lands where Rin stands after the teleport ("2 of 6").
101. Once it reads "3 of 6", teleport Rin 45 m away and Ada 2 m from Bob: Bob's next burst goes to Ada, his task line reads "Venting to Ada, 4 of 6", and no new toast comes.
102. Once it is over: Rin's Log reads "Got an earful from Bob x3", Ada's "x3", both -1, and Bob's relief is +8, for all six.
103. Teleport Rin 2 m from Bob and Ada 60 m off, and start a vent at Rin.
104. Once his task line reads "3 of 6", teleport Rin 40 m away: at the next pick, after the pause, the episode ends with nobody in range, and Bob's Log has "Got it off my chest. Relieved. +4 mood, 12 hours".
105. `/api/dev/time?skip=7h`, past the 6-hour cooldown the vent left, so the next roll can come. Teleport Rin and Ada 60 m from Bob, in different directions, again whenever one comes nearer, and set `/api/dev/time?speed=3`.
106. Once his `lastRoll` in `what=colonists` changes: none of `human/vent`, `human/snipe`, `human/argue`, and `human/spread_gloom` is among the behaviors it weighed, measured to where Rin and Ada stand; set `speed=1`. If that roll started an episode, wait it out and skip its cooldown (12 h at most) before the next step.
107. Teleport Ada 25 m from Bob, again whenever either wanders, set `speed=3`, and at his next roll: `human/vent`, `human/argue`, and `human/spread_gloom` are weighed and `human/snipe` (20 m) is not; set `speed=1`.
108. Teleport Ada 6 m from Bob and Rin, held, 5 m from him on the other side; start a vent at Ada, and as Bob walks teleport Ada 2 m farther from him each real second (at speed 1): within a game minute or two his task line reads "Venting to Rin", and the bursts land on Rin.

### Tendencies

Spawn Tess 3 m from Bob (`/api/dev/colonist?at=<x+3>,<y>&name=Tess`); `TESS` is her id. She stays Content, so she
rolls nothing of her own. Her dossier: select her and press the panel's eye button; it opens on Bio. Close it before
each dev call and open it again to read it, or leave it open: it updates as she changes.

109. `/api/state?what=time`: her picks are counted by season, so start well inside one. The day of the season is `(day - 1) % 15 + 1`; at 13 or later, `/api/dev/time?skip=<(16 - that) × 24>h` moves to the first day of the next.
110. Tess's Bio: a TENDENCIES divider under her traits, and "None" under it.
111. `/api/state?what=colonists`: each of Tess's `affinities` has `"tendency":null` and `"picksThisSeason":0`.
112. `/api/dev/episode?colonist=TESS&behavior=human/hold_it_together` 6 times: her `human/hold_it_together` affinity reads 1.9 with `"tendency":null` and `"picksThisSeason":6`; her Bio still reads "None".
113. Once more: it reads 2.05, `"tendency":"Bottles things up"`, `"picksThisSeason":7`; her Bio has a "Bottles things up" row with "7 times this season" at its right, and no "None".
114. `/api/dev/episode?colonist=TESS&behavior=human/dawdle`, then wait until her `"episode"` is null (content, she stops within a game minute or two). Repeat until she has dawdled 7 times.
115. Her Bio lists "Drags their feet", then "Bottles things up", each with "7 times this season". Dawdle ranks first because its affinity is the higher, as `what=colonists` reads (about 2.17 against 2.05).
116. `/api/ui/lint` with her Bio showing: `"count":0`.
117. Interface size 120% (Escape, Settings, 120%, Back, Escape), and her dossier again: each row shows its whole name and count, and `/api/ui/lint` reads `"count":0`. Back to 100%.
118. `/api/dev/time?skip=360h` (a season), then a few real seconds at speed 1: her Bio lists "Drags their feet" alone, with nothing at its right; "Bottles things up" has drifted under 2.0 and is gone.
119. One more dawdle (step 114 once): "Drags their feet" reads "once this season".
