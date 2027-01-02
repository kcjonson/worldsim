# Scenario 32: Low mood

**Status:** ready  
**Last verified:** 2026-12-25, steps 1 to 132 and 134 to 137 on the round planet. 2026-12-14, regression pass over the finished behavior migration (WOR-1406). 2026-12-13, in the game by dev verbs, state readbacks, and screenshots: steps 1 to 20 as setup; 12 and 13 with the game running, with the game's own pause, and with the app paused; 23 to 32, 40 and 41, 44 and 45 (tired), 49, 51 to 53, 55, 56, 59 to 62 with Rin and Clementine pinned, 69 to 71, 73 to 76, the binge (79 to 81) with Berries, 82 to 92 with Mushroom Stew, 98 and 99, 105 to 108 and 114 with Rin and Ada pinned, and 115, 119 to 122 (lint at 100%); 73 to 77 again on a fresh game, where the roll weighed `human/hoard` (2.58 at mood 19.8, 8.8 m from the Storage Box) and drew it. Step 108 ran out its hours after five bursts. Every other step was last run on 2026-12-12, before these edits

A colonist whose mood falls far enough is named in a warning toast, once a drop: hovering at the band's edge tells
the player nothing more for six game hours, though a fall to a worse band does. A low colonist's info panel names
what pulls his mood down under its band. Below his roll line he has episodes: the quiet ones hold it together, dawdle,
wander off alone, sleep in, or go wherever, each with a "Low mood" badge on his card, an orange marker over his head,
and a Log entry with what set it off, and none with a toast. The social ones vent to, snipe at, or argue with another
colonist, or mope among them, each with a warning toast as it starts, and leave the others a thought while they keep
doing what they were doing. The food and property ones stress eat, eat the last of a food, hoard food, scatter a
storage container's goods, or relieve themselves at a station, each with a warning toast, taking from colony stock
even what another colonist was on his way to. A behavior he keeps coming back to becomes a tendency, named in his
dossier's Bio with how often he did it in the last 15 days. Specs: [Mood](../../design/game-systems/colonists/mood.md)
(Behaviors, Where it shows in the UI, Toasts and alerts) and
[Behavior data migration](../../development-log/plans/2026-12-14-behavior-data-migration.md) (ticket 43, stage 3 design).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on
127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). `ID` is Bob's id from
`/api/state?what=colonists`. A mood is lowered with thoughts, never by emptying needs: a critical need would end
any episode. Some thoughts weigh differently with a colonist's attributes (`accident_in_public` is -8, not -20, at
Sanity 15 and up), so step 3 sets the ones they read to the middle. Once Bob is under his roll line he may have
episodes of his own between steps; that is the game, and `what=colonists` shows the one he is in.

- **Thoughts last a game day.** A section that comes after a long skip lowers his mood again first. "Lower his mood"
  is `bottled_up` 30 times, then `/api/dev/time?skip=12h`: his mood reads about 38, band Low, under his roll line (45
  at Sanity 10). "Lower his mood under 25" adds `accident_in_public` and `slept_on_ground` before a 16 h skip: about
  20. Any relief he gets ends the whole `bottled_up` stack.
- **A skip moves the clock only.** `/api/dev/time?skip=` ages thoughts and moves his mood, and nothing he is doing
  advances: a sleeper stays asleep at the energy he had. To let an act run, use `speed=` and wait.
- **Cooldowns.** After an episode ends he rolls nothing until its cooldown passes (a day at most), whichever behavior
  it was. Before a step that waits for a roll of his own, `/api/dev/time?skip=25h`, then lower his mood.
- **Pinning.** Hold a colonist in place by teleporting him back to his spot whenever `what=colonists` shows him more
  than 1 m off it (a shell loop polling once a real second does it). Selecting someone else does not undo it, as Draft
  would; read a pinned colonist's state and thoughts in `what=colonists`, or select him. Pin only the colonist on the
  receiving end: a teleport is refused for a colonist in an episode, and teleporting restarts what he is doing.
  After a teleport, let a few seconds run before `episode`; a colonist has not looked round a new place while paused.
- **Waking a sleeper.** `/api/dev/need?colonist=<id>&need=energy&value=100`, select him, and press Draft twice: the
  first press wakes and takes him, the second lets him go.
- **Pressing a toast.** A toast stays 8 real seconds, and the stack closes up as older ones go, so read its place from
  `/api/ui/tree` just before pressing (a tree position times `layoutScale` from `/api/state?what=uiscale` is the
  window position). A press that lands where a toast was hits the ground and deselects.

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
10. `/api/dev/time?skip=30m`: no second toast.
11. Move the camera away: `/api/control?action=camera&x=100&y=100`.
12. Press his toast (Preconditions, Pressing a toast), with the game running or paused: Bob is selected.
13. The camera is centred on him.
14. His panel: the bar reads his percent (20 to 29) and "Very low"; under it, "Mood cause: Bottled up".
15. `/api/dev/thought?colonist=ID&type=ate_good_meal`, then `type=talked_with_friend`, then `type=slept_in_bed`: his target reads 34.
16. `/api/dev/time?skip=150m`: his band is Low again.
17. `/api/dev/thought?colonist=ID&type=slept_on_ground`: his target falls under 30.
18. `/api/dev/time?skip=2h`: his band is Very low again, within six game hours of the first toast: no new toast.
19. Spawn a colonist (`/api/dev/colonist?at=<x,y near Bob>&name=Mara`) and give her `accident_in_public` alone:
    she stays Content, and her panel shows no "Mood cause" line.
20. Give Mara `bottled_up` 30 times and skip 10 game hours: she is below Content, and her panel reads "Mood cause: Bottled up".
21. `/api/ui/lint` with a panel open: `"count":0`.
22. Top bar's Menu, Settings, Interface size 120%, Back, Escape; select Bob: the cause line fits, and `/api/ui/lint` is `"count":0`.

### The quiet episodes

Interface size back to 100%. `MARA` is Mara's id; `<x,y>` is where Bob stands. Wait out any episode he is in first.

23. Spawn a Crafting Area near Bob (`/api/dev/spawn?def=CraftingArea&at=<x+4>,<y>&n=1&scatter=0`; a 400 "Not buildable ground" means another spot).
24. `/api/dev/spawn?def=Flora_WoodyBush&at=<x+3>,<y+3>&n=4&scatter=2`, `def=Flora_Reed&at=<x-3>,<y+3>&n=3&scatter=2`, and `def=SmallStone&at=<x+2>,<y-2>&n=4&scatter=1`: each answers ok.
25. `/api/dev/craft?recipe=Recipe_AxePrimitive&n=3&at=<station>`: Bob and Mara cut and carry for it, then craft, their cards reading the work.
26. While Bob's task line reads that work, `/api/dev/episode?colonist=ID&behavior=human/hold_it_together`: `what=colonists` shows the same task as before and `"episode":null`; no badge, no marker.
27. His Log (All): a "Kept it together. Resigned." block, its "Mood cause" naming his largest pull down at that moment, if any; his Needs breakdown's "Bottled up" count is one higher.
28. `/api/dev/need?colonist=MARA&need=energy&value=5`: Mara lies down to sleep.
29. `/api/dev/episode?colonist=MARA&behavior=human/hold_it_together`: she sleeps on, her card reading her sleep.
30. `/api/dev/episode?colonist=MARA&behavior=human/dawdle`: a 400, `episode: #MARA is asleep, and "human/dawdle" would wake him`.
31. Lower Bob's mood (Preconditions): his mood reads about 38, band Low.
32. `/api/dev/episode?colonist=ID&behavior=human/dawdle`: Bob stops where he is; no toast.
33. His card reads "Dawdling" on an empty track with a "LOW MOOD" badge beside his name; a small orange marker stands over his head.
34. His panel's task line reads "Dawdling" with no percent and an empty bar.
35. His Log: a "Dragged my feet. Bored. Mood cause: Bottled up" block, with one of its lines under it.
36. Press Draft on his panel (it takes direct control): a toast, "Bob" over "Needs a moment before taking orders"; he is not taken over.
37. `/api/dev/order?colonist=ID&order=relieve_here`: a 400, `order: #ID is in an episode`.
38. `/api/ui/lint` with his card showing the badge: `"count":0`.
39. Top bar's Menu, Settings, Interface size 120%, Back, Escape; `/api/ui/lint`: `"count":0`; then back to 100% the same way.
40. Give him `ate_good_meal`, `talked_with_friend`, and `slept_in_bed` (step 15): his target reads about 52, over his roll line.
41. `/api/dev/time?skip=30m` at a time: his mood climbs about 2.6 a skip, and the episode ends as it passes his roll line (45 at Sanity 10), the badge and the marker gone.
42. `/api/dev/episode?colonist=ID&behavior=human/wander_off`: his card reads "Wandering off" with the badge, and his panel "Wandering off alone"; he walks 15 to 30 m off, the marker over him, and stands there.
43. Once he stands there, `/api/dev/time?skip=3h`: the episode is over, the badge and marker gone; his Log has "Walked it off. Relieved. +3 mood, 6 hours" after a "Wandered off alone" block.
44. `/api/dev/episode?colonist=ID&behavior=human/oversleep`: his card reads "Sleeping in" with the badge; he lies down where he is, or walks to a bed he knows within 50 m.
45. `/api/dev/time?speed=3`, and watch `what=colonists`: rested, he only lies in, and his `"episode"` turns null after about 4 game hours; tired (energy 50 before step 44), he sleeps until his energy reads 100 (about 8 game hours on the ground), then lies in about 4 h more.
46. `/api/dev/time?speed=1`: his Log has "Slept it off" after a "Stayed in bed" block.
47. `/api/dev/need?colonist=ID&need=bladder&value=50`.
48. `/api/dev/episode?colonist=ID&behavior=human/go_anywhere`: his card reads "Going wherever"; he relieves himself where he stands for 5 game minutes (5 s at speed 1), and a bio pile is left there; the episode ends with the act; his Log has a "Went wherever" block.
49. `/api/dev/spawn?def=Flora_TreeOak&at=<x+1>,<y>&n=1&scatter=0`, teleport Bob under its canopy beside the trunk, `/api/dev/episode?colonist=ID&behavior=human/oversleep`, and zoom in: the orange marker shows over his head, above the canopy.
50. Spawn Rin beside Bob (`/api/dev/colonist?at=<x+2>,<y>&name=Rin`), who stays Content.
51. `/api/dev/time?skip=25h`, past the cooldowns his episodes left.
52. Lower Bob's mood under 25 (Preconditions): `what=colonists` reads about 20.
53. `/api/dev/time?speed=3`: within a few real minutes `what=colonists` shows an episode Bob rolled himself, its label on his card with the badge, and his `lastRoll` lists what it weighed, while Rin's `episode` stays null; set `speed=1`.

### The social episodes

Wait out any episode Bob is in. `RIN` is Rin's id (step 50). Lower Bob's mood (Preconditions) if it reads over 45.

54. Spawn Clementine 40 m from Bob (`/api/dev/colonist?at=<x>,<y+40>&name=Clementine`) and pin her there, out of reach of a vent; `CLEM` is her id.
55. Pin Rin where he stands (Preconditions, Pinning), then `/api/dev/teleport?colonist=ID&to=<Rin's x - 2>,<Rin's y>`.
56. `/api/dev/episode?colonist=ID&behavior=human/vent&target=RIN`: his card reads "Venting" with the badge; his panel's task line reads "Venting to Rin"; he walks to stand beside Rin.
57. As he starts talking: a warning toast, "Bob" over "Venting to Rin", once.
58. Move the camera away (`/api/control?action=camera&x=100&y=100`), read `/api/state?what=camera`, and press the toast (Preconditions, Pressing a toast): Bob is selected and `/api/state?what=camera` reads his position.
59. Rin stays on his pin; nothing about him changes but his mood.
60. Watch Bob: he vents a minute at a time with a short pause between, six times within 10 game minutes; the marker over his head flashes as each begins, and his task line counts up from "Venting to Rin, 1 of 6" to "6 of 6" (`what=colonists` reads the count as `episode.bursts.landed`, of `episode.bursts.count`).
61. Rin's Log while it runs: one "Got an earful from Bob" entry, its count rising to x6 and its line changing with each burst, ending "Got an earful from Bob x6. Weary. -2 mood, 6 hours".
62. Bob's Log once it ends: "Got it off my chest. Relieved. +8 mood, 12 hours" after a "Vented to Rin" block.
63. `/api/dev/episode?colonist=ID&behavior=human/snipe&target=RIN`: his card reads "Sniping", the toast "Bob" over "Sniping at Rin" as the first remark begins; ten quick remarks within 10 game minutes leave Rin's Log one "Sniped at by Bob x10. Annoyed. -4 mood, 12 hours", and Bob's a "Snapped at Rin" block and no relief.
64. Move Clementine's pin 3 m from Bob and Rin's 35 m from Bob, out of his range, so the argument has only Clementine to go to; then unpin Clementine.
65. `/api/dev/episode?colonist=ID&behavior=human/argue&target=CLEM`: his card reads "Arguing"; his panel's task line and the toast read "Arguing with Clementine". Clementine is not pinned, so she may wander off; Bob follows her between bursts while she stays within 30 m, and the episode is over if she walks past it. Her Log gets one "Argued at by Bob" growing with each burst she heard (to -4, Annoyed; to -6, Furious, at Civility 6 or less), and Bob's "Said my piece. Smug." up to +3 mood, 6 hours, by the bursts he got out.
66. While his card reads "Arguing" (step 65): `/api/ui/lint` gives `"count":0`; then at Interface size 120% (top bar's Menu, Settings, 120%, Back, Escape) and a fresh step 65, the same; back to 100%.
67. Move Rin's pin 4 m from Bob and pin Clementine 6 m from Rin: `/api/dev/episode?colonist=ID&behavior=human/spread_gloom`: his card reads "Moping", the toast "Bob" over "Moping" as the first spell begins; he walks over to either of them, mopes there 5 game minutes, then walks to either again, likelier the one he has moped beside less, six times within the hour, ending with no relief.
68. Rin's and Clementine's Logs: each has one "Sat near a raincloud. Uneasy." growing with the spells he saw (x3 is -1, x6 is -2), its line changing with each.
69. Unpin Rin and `/api/dev/need?colonist=RIN&need=energy&value=5`: he lies down to sleep. Then `/api/dev/episode?colonist=ID&behavior=human/vent&target=RIN`: a 400, `episode: "human/vent" finds no target #RIN for #ID`.
70. Wake Rin (Preconditions, Waking a sleeper), teleport him 15 m from Bob, and keep Clementine pinned 40 m off.
71. `/api/dev/episode?colonist=ID&behavior=human/snipe&target=RIN`, and while Bob walks over, `/api/dev/need?colonist=RIN&need=energy&value=5`: Rin lies down before Bob gets there, and the episode ends with no toast, no relief, and no thought for Rin.
72. Unpin Clementine and teleport her 3 m from Bob; start a vent at her and, once her Log reads "Got an earful from Bob x2", `/api/dev/kill?colonist=CLEM`: with Rin asleep there is nobody else to go to, so the episode ends at his next pick, after the pause at most; Bob's Log has "Got it off my chest" at +3 for the two bursts he got out, and nothing more is said.

### Food, stores, and stations

Wait out any episode Bob is in. Rin slept in step 71: wake him (Preconditions). `<x,y>` is where Bob stands, with no
food plants (a Berry bush or any other) within about 20 m of the Storage Box, and his pack and every colonist's empty of food: a colonist near a bush eats from it, and one with food packed eats that, rather than walk to storage.
`/api/state?what=storage` reads each storage container's goods. Mushroom Stew is a food no bush gives.

73. Spawn a Storage Box 4 m from Bob: `/api/dev/spawn?def=StorageBox&at=<x+4>,<y>&n=1&scatter=0`.
74. `/api/dev/give?material=MushroomStew&n=2&where=storage&at=<x+4>,<y>`: `what=storage` reads 2 Mushroom Stew in it.
75. `/api/dev/need?colonist=ID&need=hunger&value=100`, and `need=digestion&value=100`.
76. `/api/dev/time?skip=25h`, then lower Bob's mood under 25 (Preconditions).
77. `/api/dev/time?speed=3`, setting his hunger to 100 again whenever it reads under 85; once his `lastRoll` in `what=colonists` changes: `human/binge_eat` is not among the behaviors it weighed (he is full), and `human/hoard` is, as long as he stood within 15 m of the Storage Box at the roll (it weighs about 2.6 at mood 20). Set `speed=1` and wait out any episode he rolled; if it was the hoard, he has both Mushroom Stew: step 84 until his pack holds no food, then step 74 again.
78. `/api/dev/need?colonist=ID&need=hunger&value=40`, and `need=digestion&value=100`: what he eats in a binge drains his digestion, and a gut emergency ends the episode unfinished, with no relief.
79. `/api/dev/episode?colonist=ID&behavior=human/binge_eat`: his card reads "Stress eating" with the badge; he walks to the Storage Box, and no toast comes on the way.
80. As he takes from it: a warning toast, "Bob" over "Stress eating", once; `what=storage` reads 1 Mushroom Stew.
81. He eats it where he stands; the episode ends, and his Log has "Comfort food. Content. +3 mood, 6 hours" after a "Stress ate" block.
82. `/api/dev/episode?colonist=ID&behavior=human/hoard`: his card reads "Hoarding food"; the toast comes as he takes, not on the way.
83. He takes the last Mushroom Stew: `what=storage` reads none, `what=colonists` has 1 Mushroom Stew more in his pack, and his Log has "Felt prepared".
84. `/api/dev/need?colonist=ID&need=hunger&value=40`: he eats from his pack and does not walk to the Storage Box; nothing carries his hoard back to it.
85. `what=colonists`: his pack holds no food (if some is left, step 84 again until it is gone).
86. `/api/dev/give?material=MushroomStew&n=2&where=storage&at=<x+4>,<y>`: `what=storage` reads 2 Mushroom Stew in all the colony's storage containers.
87. `/api/dev/need?colonist=ID&need=hunger&value=40`, and `need=digestion&value=100`.
88. `/api/dev/episode?colonist=ID&behavior=human/eat_the_last`: his panel's task line and the toast read "Eating the last Mushroom Stew", his card "Eating the last"; he takes one and eats it, `what=storage` reads 1 Mushroom Stew, and his Log has "Had the last of it" after an "Ate the last Mushroom Stew" block.
89. Spawn Wren 10 m from the Storage Box (`/api/dev/colonist?at=<x+4>,<y+10>&name=Wren`), her pack empty; `WREN` is her id.
90. `/api/dev/need?colonist=ID&need=hunger&value=40`, and `need=digestion&value=100`.
91. `/api/dev/need?colonist=WREN&need=hunger&value=20`: her `task.reason` reads "Eating from storage (NNm away)", and she sets off for the Storage Box.
92. While she is on her way, `/api/dev/episode?colonist=ID&behavior=human/eat_the_last`: Bob takes the last Mushroom Stew, and Wren turns for other food she knows, or goes without; `what=storage` reads no Mushroom Stew, and once Bob's episode is over, Wren's Log has "Bob ate the last of it. Annoyed. -2 mood, 6 hours".
93. `/api/dev/give?material=Wood&n=30&where=storage&at=<x+4>,<y>`.
94. Pin Rin 3 m from the Storage Box, within sight of it.
95. `/api/dev/episode?colonist=ID&behavior=human/scatter_stockpile`: his card reads "Making a mess", the toast "Bob" over "Making a mess of the stores" as he takes; he takes a packful of one kind of goods from the box (Wood, or the Small Stone haulers have put there), walks 2 to 6 m, and drops it in a loose pile.
96. As the pile lands, Rin's Log has "Watched Bob trash the stores. Annoyed. -4 mood, 12 hours"; once it is over, Bob's has "Let off steam. Relieved. +8 mood, 12 hours".
97. Unpin Rin: within a few game minutes a colonist hauls the scattered pile back to storage.
98. `/api/dev/episode?colonist=ID&behavior=human/scatter_stockpile` once more, and watch `what=colonists`: the moment goods show in his pack, `/api/dev/time?speed=0`.
99. `/api/dev/need?colonist=ID&need=energy&value=5`, then `/api/dev/time?speed=1`: the episode ends, what he holds goes down in a pile where he stands (his pack holds none; a hauler may soon take it back to the box), he lies down to sleep, nobody gets "Watched Bob trash the stores", and he has no relief.
100. Spawn a Workbench 3 m from Bob.
101. `/api/dev/need?colonist=ID&need=bladder&value=50`.
102. `/api/dev/episode?colonist=ID&behavior=human/relieve_on_station`: his task line and the toast read "Fouling the Workbench", his card "Fouling a station"; he relieves himself at its foot for 5 game minutes, and a bio pile stays there; his Log has "Petty revenge" after a "Left a present by the Workbench" block.
103. `/api/dev/craft?recipe=StrawBed&n=1&at=<the Workbench>`: colonists still walk past the pile and craft at the Workbench, and `what=stations` reads it usable.
104. `/api/ui/lint` with his card showing "Making a mess" or "Stress eating": `"count":0`; the same at Interface size 120%.

### Who he goes to

Wait out any episode Bob is in. Bob slept in step 99 and Rin may be asleep: wake each (Preconditions), and set
every need of Bob, Rin, and Ada to 100 so none of them leaves to tend one. Lower Bob's mood (Preconditions). Spawn Ada
(`/api/dev/colonist?at=<x>,<y+60>&name=Ada`); `ADA` is her id. Pin Rin and Ada where each step puts them (Preconditions,
Pinning), moving a pin when a step moves them, and keep every other colonist more than 30 m from Bob.

105. Pin Rin 2 m from Bob, then `/api/dev/episode?colonist=ID&behavior=human/vent&target=RIN`: Bob walks up and vents.
106. Once his task line reads "Venting to Rin, 1 of 6", move Rin's pin 4 m away: Bob walks after him, and the next burst lands where Rin stands ("2 of 6"; `episode.bursts.landed` reads 2).
107. Once it reads "3 of 6" (`episode.bursts.landed` 3), move Rin's pin 45 m away and Ada's 2 m from Bob: Bob's next burst goes to Ada, his task line reads "Venting to Ada, 4 of 6", and no new toast comes.
108. Once it is over (its hours can run out after five bursts, with the walking): Rin's Log reads "Got an earful from Bob x3" and Ada's x2 or x3, both -1, and Bob's relief is +7 for five bursts, +8 for six.
109. Pin Rin 2 m from Bob and Ada 60 m off, and start a vent at Rin.
110. Once his task line reads "3 of 6" (`episode.bursts.landed` 3), move Rin's pin 40 m away: at the next pick, after the pause, the episode ends with nobody in range, and Bob's Log has "Got it off my chest. Relieved. +4 mood, 12 hours".
111. `/api/dev/time?skip=7h`, past the 6-hour cooldown the vent left, so the next roll can come; lower Bob's mood again, pin Rin and Ada 60 m from Bob in different directions, and set `/api/dev/time?speed=3`.
112. Once his `lastRoll` in `what=colonists` changes: none of `human/vent`, `human/snipe`, `human/argue`, and `human/spread_gloom` is among the behaviors it weighed, measured to where Rin and Ada stand; set `speed=1`. If that roll started an episode, wait it out and skip its cooldown (12 h at most) before the next step.
113. Move Ada's pin 25 m from Bob, set `speed=3`, and at his next roll: `human/vent`, `human/argue`, and `human/spread_gloom` are weighed and `human/snipe` (20 m) is not; set `speed=1`.
114. Pin Ada 6 m from Bob and Rin 5 m from him on the other side; start a vent at Ada, and as Bob walks move Ada's pin 2 m farther from him each real second (at speed 1): within a few real seconds his task line reads "Venting to Rin", and the bursts land on Rin.

### Tendencies

Unpin everyone. Spawn Tess 3 m from Bob (`/api/dev/colonist?at=<x+3>,<y>&name=Tess`); `TESS` is her id. She stays
Content, so she rolls nothing of her own. Her dossier: select her and press the panel's eye button; it opens on Bio.
Close it before each dev call and open it again to read it, or leave it open: it updates as she changes.

115. Her picks are counted over the last 15 days (24-hour days), so the steps below run well inside that.
116. Set her work ethic to the middle of its range (`/api/dev/attribute?colonist=TESS&attribute=work_ethic&value=10`), since dawdle's baseline follows it and her spawn rolled it between 4 and 16. Her Bio: a TENDENCIES divider under her traits, and "None" under it.
117. `/api/state?what=colonists`: each of Tess's `affinities` has `"tendency":null` and `"recentPicks":0`.
118. `/api/dev/episode?colonist=TESS&behavior=human/hold_it_together` 6 times: her `human/hold_it_together` affinity reads 1.9 with `"tendency":null` and `"recentPicks":6`; her Bio still reads "None".
119. Once more: it reads 2.05, `"tendency":"Bottles things up"`, `"recentPicks":7`; her Bio has a "Bottles things up" row with "7 times in the last 15 days" at its right, and no "None".
120. `/api/dev/episode?colonist=TESS&behavior=human/dawdle`, then wait until her `"episode"` is null (content, she stops within a game minute or two). Repeat until she has dawdled 7 times.
121. Her Bio lists "Bottles things up", then "Drags their feet", each with "7 times in the last 15 days": both affinities read 2.05 in `what=colonists`, and the Bio orders rows by affinity, highest first, keeping the behavior list's order on a tie.
122. `/api/ui/lint` with her Bio showing: `"count":0`.
123. Close her dossier. Interface size 120% (top bar's Menu, Settings, 120%, Back, Escape), and her dossier again: each row shows its whole name and count, and `/api/ui/lint` reads `"count":0`. Back to 100%.
124. `/api/dev/time?skip=360h` (15 days), then a few real seconds at speed 1: her Bio lists "Drags their feet" alone, with nothing at its right; dawdle, her last pick, holds its affinity, and "Bottles things up" has drifted under 2.0 and is gone.
125. One more dawdle (step 120 once): "Drags their feet" reads "once in the last 15 days".

### His stance

The stance a mood gives is the figure's `<postures>` table (`docs/technical/rendering/skeleton-figures.md`, 4.10). `what=colonists` names the one held as `posture`. Use a colonist standing idle for the stance steps: over work or a load in the arms the limbs are the clip's and only the lean, head, and face change, and each mood but Content has a walk of its own (step 133). Steps 130 to 133 put his mood under his roll line, where he may roll an episode of his own: run them on step 127's colonist straight after his episode ends, inside its cooldown, with no skip between. Whenever `what=colonists` shows him an `episode`, his `posture` is `upset` and not his band's, and the step is read again once it ends.

126. A fresh colonist, `/api/dev/colonist?at=<x>,<y>`, mood Content, camera at the default zoom (`zoom=3`): `posture` is `content`; he stands easy, head a little to one side, one forearm slightly raised.
127. `/api/dev/episode?colonist=<id>&behavior=human/vent` at speed 1, default zoom, and look at him before looking for the marker: once he stops to vent, his stance alone says upset, hands on his hips with the elbows out and feet apart, clearest from the front and from behind. `posture` is `upset`. Then the marker is over his head as before.
128. Zoom to 12 on him: his face matches, brows drawn down to the middle, eyes open, mouth turned down.
129. When the episode ends his `posture` goes back to his band's.
130. `/api/dev/mood?colonist=<id>&value=40`: `posture` is `tired`; he slumps, head hung and tilted, eyes half shut zoomed in. `value=20` (Very low): still `tired`.
131. `value=5`, with `"episode":null`: `posture` is `hurt`; he is doubled over with his arms across his middle and his knees bent, eyes screwed shut zoomed in. It reads as an ache, not an injury.
132. `value=70`, then `value=54`: his panel reads "54% Content" and `posture` is `content`. `value=52`: "Low" and `tired`. `value=56`: still "Low" and `tired`. `value=58`: "Content" and `content`. A mood at a band's edge flips neither, and the two never disagree.
133. With his mood at 40, order him across the foundation and watch him walk, then let him work at a Workbench and eat on a Wooden Chair: he trudges, bent over with his arms hanging, his feet low, and his head lolling, and no planted foot slides; his hands stay on the bench, and seated his hands stay on his thighs and his feet on the ground. No limb snaps or pokes through him. Then walk him the same way with `/api/dev/posture?colonist=<id>&posture=` `upset` (a stomp, knees high and arms stiff), `hurt` (a limp, arms across his middle, lurching to one side at every other step, which tells it from tired from behind too), `joyful` (knees up, arms swinging wide), and `content` (the plain walk): at the default zoom the five are told apart, and each covers the distance in the same time.
134. Asleep (`need=energy&value=2`, speed 3 until he sleeps): `posture` is `null` and his face is the sleeping one. On open ground beside a chair he lies down clear of it, a step or so off.
135. `/api/dev/posture?colonist=<id>&posture=joyful`: arms flung up and out, laughing; `postureForced` is true. `posture=mood` gives his stance back to his mood. `posture=limp` is a 400 naming the five.
136. A moment of joy: a fresh colonist standing idle, mood Content, speed 1, `/api/dev/thought?colonist=<id>&type=learned_recipe`: `posture` is `joyful` at once and his arms go up, and about half a minute later it is `content` again. The same thought while he walks to an order: he walks on and arrives as he would have. While he is asleep: `posture` stays `null` and he sleeps on.
137. `/api/state?what=uprights` across step 130 on a colonist standing still: `figures.meshBuildsTotal` rises by one a posture, `meshesWaited` stays 0, and `meshesBehind` is 0 again at once.
