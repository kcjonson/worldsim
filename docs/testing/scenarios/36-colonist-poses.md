# Scenario 36: Colonist poses

**Status:** ready  
**Last verified:** 2026-12-25, a later build on the round planet: step 25's counters now pass (a bed sleeper, the camera panned: no figure mesh rebuilt; its other bed turns not rerun). Earlier that day: steps 5 to 11, 13 to 24, 26 to 31, 33 to 39 pass; 25 fails (figure meshes
are rebuilt when only the camera moves with a bed sleeper); 1 to 4 not run, 12 and 32 not judged. Before that,
2026-12-20, steps 1 to 11, 13 to 25, 28 to 31, 33 to 35, and 37 to 40 on RelWithDebInfo by dev verbs and injected input, the look read from screenshots, after Quick Start moved to the planet's main sheet and outlines took a one pixel least width; steps 12 and 32 not judged (frames a tenth of a second apart are too few to follow one foot or catch a flicker). Steps 21 to 27 again on 2026-12-21 for the scripted blanket, with eleven sleepers at bed turns 0, 90, 135, 180, and 270 and zooms 3, 6, and 15, and steps 25 to 27's counters and live edit once more that day after a cover's script came to be kept between runs and run one a frame. Steps 1 to 4 again on 2026-12-22 (Debug), when the asset manager got its figure preview: pass

A colonist is one skeleton figure, drawn doing what he is doing at any turn: he stands, walks any heading,
works at a bush and at a bench, and sleeps on the ground and in a bed. Spec:
[skeleton-figures.md](../../technical/rendering/skeleton-figures.md) (WOR-1487, Skeleton colonists).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Bob's id
is in `/api/state?what=colonists`, with his `x` and `y` (BX, BY). To look at him:
`/api/control?action=camera&anchor=entity:<id>&zoom=6`, then `/api/ui/screenshot`.

A spawn is `/api/dev/spawn?def=<def>&at=<x>,<y>&n=1&scatter=0&turn=<degrees>`: `turn` is degrees clockwise,
with the item's front down the screen at 0. Pick spots on open ground clear of trees:
`/api/dev/flora?rect=<x0>,<y0>,<x1>,<y1>` reads `"trees":0` and `"canopyCover":0` over such ground, and Quick Start
has a clearing from (-55, -3) to (-43, 3), about 50 m west of the landing. A spawn that refuses its spot answers 400: move it a metre.

The camera call centres on him once and does not follow, so repeat it before each screenshot of a walk. Tree
canopies cover a colonist under them: look at the screen first and use ground with no canopy over it.
`/api/dev/time?speed=0` holds everyone still for a screenshot, and `speed=1` lets them go. After a skip or a
night slept through, `/api/dev/time?set=10:00` brings the daylight back.

Steps 1 to 4 are the asset manager (`asset-manager --background`, port 8070).

---

## Steps

### Asset manager

1. Search `Human`: one row, `Human`, drawn as a dressed person. There is no `Human_down`, `Human_up`, `Human_left`, or `Human_right`.
2. Click it: a `FIGURE` badge, a clip picker on `stand` that lists his clips as `clips.xml` names them (`stand`, `walk`, `trudge`, `stomp`, `limp`, `bounce`, `work`, `workAtSurface`, `sleep`, `sit`, `carry`, `hold`), and he stands facing you in a shirt, trousers, and shoes. The summary counts no error for him.
3. Pick `walk`: he walks on the spot, facing you, legs and arms swinging, and stays inside the preview. Pick `sleep`: he lies on his back.
4. Search `Shirt`: one row under Garments, its thumbnail a person. Click it: a `GARMENT` badge, and the preview shows the figure wearing the shirt and nothing else.

### Standing and walking

5. Game, camera on Bob at zoom 6 while he stands: a person with a head larger than life, short hair, shirt, trousers, shoes, a dark rim round every part. No part is missing or apart from the body.
6. Click his head, 0.6 m up the screen from his ground point (the camera's `visible` box in `/api/state?what=camera` gives the window point): he is selected, and a yellow line runs round his whole shape, head and arms included, with no gap and no box.
7. Click the ground 0.4 m to the right of his feet: nothing is selected and the line is gone.
8. Select Bob (`/api/dev/select?colonist=<id>`) and click Draft in his panel: the button reads Release. He follows orders only while he stays selected; clicking the ground or anything else lets him go.
9. Right-click the ground 10 m below him on the screen: he walks toward you, legs alternating, arms swinging against the legs, face showing. The yellow line follows his legs and arms as they swing.
10. Right-click 10 m above him: he turns round smoothly, with no jump from one view to another, and walks away showing the back of his head.
11. Right-click to his left, his right, and each of the four diagonals in turn: he strides the way he goes each time, and every change of heading is a smooth turn.
12. Watch one planted foot through a few steps at zoom 10: it stays put on the ground while the body passes over it.
13. Let him stop: he stands, arms a little out from his sides, still facing the way he walked.

### Working

14. Click Release, and spawn a bush 3 m from him (`def=Flora_BerryBush`).
15. Set his Hunger to 40 (`/api/dev/need?colonist=<id>&need=Hunger&value=40`): he eats what he carries first. Set it again until his `inventory` holds no food: his task reads "Gathering food" and he walks to a bush.
16. When `action` is `harvest`: he has turned to face the bush, leans in a little, and his right arm swings at it. Two screenshots a quarter second apart differ at the arm. Where his `y` is greater than the bush's (he is the nearer to you, as when he walks up from its left or right at a `y` 0.1 m more than its own), he is drawn over the bush, arm and all; where it is less, the bush covers what of him is behind it.
17. Click his raised arm where it is clear of his body: he is selected, and the yellow line goes round the arm.
18. Spawn a Workbench 4 m from him at `turn=0`, drop 4 Wood and 12 Plant Fiber beside it (`/api/dev/give?material=Wood&n=4&where=loose&at=<x>,<y>`, then `material=PlantFiber&n=12`), and queue a bed (`/api/dev/craft?recipe=StrawBed&n=1&at=<bench x>,<bench y>`).
19. When `action` is `craft`: he stands at the middle of the bench's front, not toward either end whichever side he walked up from (his `x` is within 0.1 m of the bench's), squarely facing it with his back to you, both hands resting on the worktop, not through it and not hanging at his sides. Put six colonists right beside him (`/api/dev/colonist?at=<x>,<y>&n=1` each, half a metre off him on all sides but the bench's): pushed away from it, he steps back and works on, within 0.1 m of where he stood.
20. Repeat steps 18 and 19 at a second Workbench, spawned 10 m off at `turn=135` with its own Wood and Plant Fiber: he stands at the middle of that bench's front and faces it square on at its angle too, hands on the top.

### Sleeping

21. On open ground, set his Energy to 3 (`need=Energy&value=3`): within a few seconds `action` is `human/sleep` and he lies on his back where he stood, eyes closed, one knee raised.
22. Set Energy to 100, run `/api/dev/time?speed=3` until he wakes, then `speed=1`: he stands again.
23. Spawn a `StrawBed` at `turn=0`, teleport him beside its front (`/api/dev/teleport?colonist=<id>&to=<x>,<y>`), and set Energy to 3: he lies along the mattress, raised onto it, head at the pillow end, eyes closed, under the green blanket: it is spread from the foot of the mattress to his chest and hangs down the mattress's side, with a lighter band along its upper edge, which may sit a little askew. His head, neck, shoulders, and the pillow show; his arms and legs do not, and the cloth rises over them in one smooth mound with a dark rim round it and a crease line or two. The folded blanket at the foot is not seen as well. Look at zooms 3, 6, and 15: nothing of him pokes through, and the cloth sits square on the mattress.
24. Click the blanket where it rises over his legs: he is selected, and the yellow line runs round his head, his shoulders, and the raised cloth, not round a standing shape and not round the bed. Click the flat blanket at a foot corner of the mattress: the bed is selected, not him.
25. Wake him as in step 22 and repeat step 23 with four more beds, each 10 m from the last and made his before he sleeps (select it, set "Owner: Bob" in its panel), at `turn=90`, `turn=135`, `turn=180`, and `turn=270`: each time he lies along the bed he was put beside, turned with it, head at the pillow end, under the blanket, which lies square on the mattress at every turn. At `turn=90` his head is up the screen, and his chin and mouth show over his neck. At `turn=270` his head is toward you and his chest shows under the blanket's edge. Each bed he has left shows its blanket folded at the foot again, as an empty bed does. `/api/state?what=uprights` reads `figures.meshesBuilt` and `figures.coverScriptRuns` 0 while he sleeps. Note `figures.coverScriptRunsTotal` and `figures.meshBuildsTotal`, pan the camera for ten seconds with him on the screen, and read them again: neither has moved. Change the zoom from 6 to 3: `coverScriptRunsTotal` still has not moved. A colonist asleep on a `SleepingSpot` (spawn it with no bed free, he takes a free bed first) has no blanket, as on bare ground in step 21.
26. Spawn four more beds 4 m apart at `turn=0` with a colonist asleep in each (`/api/dev/colonist?at=<x>,<y>`, then Energy 3): no two blankets are alike. One is pulled up a little higher, one's upper edge is more askew, and the mounds and creases differ. Each stays as it is from frame to frame and from zoom to zoom. Read `/api/state?what=uprights` over and over while they lie down: `figures.coverScriptRuns` is 0 or 1 at every read and never more, and once all are asleep `figures.cachedCloths` and `coverScriptRunsTotal` have each grown by one a sleeper. Nobody is left lying uncovered.
27. With one of them asleep, open `assets/shared/scripts/blanket.lua` beside the exe (`build/apps/world-sim/<config>/assets/shared/scripts/`), change `upToParam + uniform` to `upToParam - 0.32 + uniform`, and save. The sleeper's blanket does not change. Wake him and put him back to bed: his blanket now reaches only his waist, and his arms lie on top of it. Put the line back.

### Marker

28. With him awake, lower his mood as scenario 32 does (`/api/dev/thought?colonist=<id>&type=bottled_up` 30 times, then `/api/dev/time?skip=12h`, his needs set back to 100: his mood reads about 40, band Low; at a higher mood the verb answers ok and no episode holds), then `/api/dev/episode?colonist=<id>&behavior=human/dawdle`: a round marker stands just above the top of his head, clear of his hair, not at his feet. It stays above his head while he stands.

### In front and behind

29. Once his mood is back (`/api/dev/time?skip=25h`, needs set to 100), teleport a waking Bob to 0.5 m in front of the centre of the Workbench at `turn=0` (below it on the screen; at 1 m he stands clear of it): he is drawn over the bench.
30. Teleport him to 0.6 m behind its centre (above it on the screen): the bench covers his legs, and his head and shoulders show over it. Then teleport him to 0.3 m past the foot end of a Straw Bed at `turn=0`, level with its middle: his arm and near foot draw over the bed's end, not under it.
31. Do the same 0.5 m in front of and behind the foot of a tree trunk (a teleport nearer than that is refused as an obstacle): in front he covers the trunk; behind, the trunk covers him.
32. Draft him and walk him past the trunk close on each side: he does not flicker between in front and behind as his legs swing.
33. Spawn a second colonist (`/api/dev/colonist?at=<x>,<y>&name=Al`) behind the centre of a Straw Bed Bob sleeps in, as near as a teleport allows (0.65 m): Bob is drawn over the bed, and Al stands behind it, drawn over neither the bed nor Bob. Teleport Al to 0.3 m past the bed's foot end, 0.2 m north of its middle, and spawn a third colonist at the same end 0.3 m south of its middle: both are drawn over the bed's end and over Bob's blanket where they reach it, and the southern one is drawn over the northern one where they overlap, whichever was spawned first. Select the northern one: his yellow line is drawn over Bob and the bed and under the southern one.

### Zoom

34. With Bob standing and facing you, jump the camera to him at zoom 0.5, then 1 (`...camera&anchor=entity:<id>&zoom=<z>`): he is a few pixels of flat colour, still a person in a shirt and trousers with hair, with no dark rim swallowing him.
35. Zoom 3 (the default): rims on every part, two tones on the torso and head, eyes as dark dots, his hair, a belt.
36. Zoom 6: eyes as dark dots and a mouth, limbs shaded in two tones, and `/api/state?what=uprights` reads about 7,000 to 8,000 figure triangles for one colonist against about 1,500 to 1,900 at zoom 3. The eye whites, brows, button line, and belt buckle are drawn but about a pixel each, so they do not read yet.
37. Zoom 15: a full face (eye whites, brows, nose, mouth), the shirt's button line, the belt buckle, cheeks, a glint in each eye, strand lines in the hair. No gaps between parts and no faceted outlines.
38. Step through 0.5, 1, 3, 6, and 15 again while he walks: at every one he reads as a walking person, and nothing pops in or out except the details above.
39. `/api/state?what=uprights`: `figures.drawn` is the number of colonists in view and `figures.orderLoops` is 0. Read it a few times while several colonists walk: `figures.meshesWaited` is 0 but in the frame a colonist first appears, lies down, sits, gets up, or takes something up or puts it down, and `figures.meshesBehind` is at most the number walking. No colonist blinks, goes missing, or slides along in one pose. With some colonists on the screen and others far off it, jump the zoom (3 to 6): everyone on the screen has his finer mesh within a few frames and `meshesWaited` stays 0. Jump the camera to the others: they are there in the first frame, in the zoom's own detail.
40. Exit both apps (`/api/control?action=exit` on each port).
