# Scenario 39: Colonist bodies

**Status:** ready  
**Last verified:** 2026-12-21 (Debug): the six, the relaunch, the wall, the refusals, the outlines, the markers, the bench with the four ends of the range, and the mesh table pass; the six rolled colonists and three at the ends of the range took their beds and were covered right, given the wait of step 14; what they wear (steps 16 to 24): the roll, the Gear tab, the six outfits on a lean and a heavy body at four turns, the coats walking, zoom 3, the beds, and the bench pass. Hair and beards (steps 25 to 31) pass: every style at eight turns, the beards, helmets, lying, seated, and twelve from behind. The relaunch was not run again with `worn`. Step 17 again on 2026-12-22 (Debug), when the Gear tab came to draw the colonist himself: passes, on Bob in the Coat and then the Guard outfit, and on the largest body in four outfits. Once more that day after the Gear tab's figure turned to the front, with Settler, Traveller, Guard, and Coat. Steps 17 and 23 on 2026-12-23 (RelWithDebInfo), with the Equipped and Inventory tabs: pass, but a tree hid whether the Traveller who slept on the ground had his pack again. Step 17 once more that day with the clothing slots.

Every colonist is his own person: a body rolled when he is made, from the ranges and palettes in the Human's
`body.xml`, and drawn as that body whatever he does. Spec:
[skeleton-figures.md](../../technical/rendering/skeleton-figures.md), sections 4.3, 4.5 to 4.8, and 4.13 (WOR-1487, Skeleton colonists).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Quick Start
has a clearing from (-27, -72) to (-16, -63), 35 m north of the landing; the steps use it.

`/api/state?what=colonists` lists each colonist's `body`: `height` (metres), `legs`, `shoulders`, `hips`,
`girth`, `muscle`, `chest`, `head`, and `skin` and `hairColor` as places in their palettes, with `skinHex`
and `hairColorHex` the colours, and `worn`: the garments he has on, innermost first, each with its `material` and `colors`. `/api/dev/time?speed=0` holds everyone still for a screenshot, and `speed=1`
lets them go. To look: `/api/control?action=camera&x=<x>&y=<y>&zoom=15`, then `/api/ui/screenshot`.

---

## Steps

### Six people

1. `/api/dev/time?speed=0`, then spawn six colonists a metre apart: `/api/dev/colonist?at=<x>,-67&name=C<i>` for `x` from -24.5 to -19.5. Each answers `entities` with one id.
2. Read `what=colonists`: each of the six has a `body`, no two alike. Every `height` is from 1.52 to 1.92, `girth`, `muscle`, and `chest` from 0 to 1, `skin` from 0 to 5, `hairColor` from 0 to 7, `hairStyle` is one of `Bald`, `Crop`, `Short`, `Bun`, `Bob`, `Long`, and `Crest`, and `beard` is `none`, `stubble`, or `full` (`none` for every `Bun` and `Bob`). Note the six bodies.
3. Camera on them at zoom 15: six people who differ. The taller ones stand taller, in the order their `height`s say; a high `girth` is wider through the waist and a high `muscle` broader in the shoulders and arms; their skins and hair are the colours `skinHex` and `hairColorHex` name. Each has the hair `hairStyle` names, and a beard where `beard` names one, and is dressed (step 16 says in what), and no part of anyone is missing, apart from the body, or poking through his clothes.
4. Zoom 3 (the default): they still read as different people by height, skin, and hair.

### Against a wall

5. Put up a wall along the north of the clearing (`/api/dev/walls?pts=-25,-70;-19,-70&host=0`) and show it at full height (`/api/dev/wall-view?view=full`). A wall is 2.5 m tall.
6. `/api/dev/reveal?on=1`, since the wall hides the ground north of it from them and unseen ground is shaded, their heads with it. Spawn the two ends of the range against the wall's south face: `/api/dev/colonist?at=-23,-69.85&name=Tall&height=1.92` and `at=-21,-69.85&name=Short&height=1.52`. `what=colonists` reads those heights back.
7. Camera on them at zoom 15: both stand in front of the wall and well under its top. The tall one's crown comes a little past halfway up the wall's face and the short one's about two fifths of the way; the short one's crown is level with the tall one's eyes. Neither reads as tall as the wall, and the tall one reads about a quarter taller than the short one.
8. `/api/dev/colonist?at=-22,-69&height=2.4` is a 400 that names the range (`1.52 to 1.92`), and nobody is spawned. So is `skin=6`.

### The outline and the marker

9. Select the tall one (`/api/dev/select?colonist=<id>`): the yellow line runs round his whole shape, over the top of his head and hair, with no gap. Select the short one: the same, round his own smaller shape.
10. Click the tall one's head (the camera's `visible` box in `what=camera` gives the window point; his head is about 0.7 m up the screen from his feet): he is selected. Click the same height over the short one's feet: that is air above his head, and he is not selected.
11. Give each an episode as scenario 36 step 28 does (with time running, `speed=1`, or the thoughts do not lower his mood): the round marker stands just above each one's own head, higher for the tall one, clear of the hair on both.

### Each one walks, works, and sleeps

12. `speed=1`. Draft one of the six (select him, click Draft) and right-click 8 m away: he walks as himself, the same height, build, skin, and hair at every step and every heading. Do it for the tallest and the shortest.
13. Spawn a Workbench with Wood and Plant Fiber beside it and queue four beds, as scenario 36 step 18 does. Whoever takes the craft stands at the middle of the bench's front facing it, hands on the worktop. A short one stands nearly upright with a hand on the top either side of his head; a tall one bends over the bench from the hips, his head out over the top and his hands under it. Nobody's hands are in the air over the top or short of the bench. To see the ends of the range, spawn `height=1.92&girth=1&muscle=1&chest=1`, `height=1.92&girth=0&muscle=0`, `height=1.52&girth=1&muscle=1&chest=1`, and `height=1.52&girth=0&muscle=0` and `/api/dev/kill` each crafter once he has been seen, so the next takes the bench.
14. Spawn Straw Beds 3 m apart at `turn=0`, and a colonist at each end of the range a metre in front of each (`height=1.92&girth=1&muscle=1&chest=1`, `height=1.92&girth=0&muscle=0`, `height=1.52&girth=1&muscle=1&chest=1`, `height=1.52&girth=0&muscle=0`), and a few seconds later give each Energy 3 (`/api/dev/need?colonist=<id>&need=Energy&value=3`). The wait matters: a bed is one he has seen, sight is taken every fifth frame, and a colonist made to sleep in the frames before his first look knows no bed and lies down where he stands, whatever his body. Each lies along his mattress under the blanket, head on the pillow. The blanket's mound is longer under a tall sleeper and higher over a heavy one; nobody's feet, arms, or belly poke through it, and the tallest one's feet do not stick out past the foot of the cloth.
15. Click the blanket over a sleeper's legs: he is selected and the line runs round his head, shoulders, and the raised cloth.

### What they wear

16. `what=colonists`: each of the six has `worn`, the garments of one of four outfits in order: Settler (Shirt, Trousers, Shoes), Coat (Shirt, Trousers, Boots, LongCoat), Jacket (Shirt, Trousers, Boots, PaddedJacket), or Traveller (Shirt, Trousers, Boots, Backpack). Nobody lands in the Guard outfit or in Underclothes. A Settler's, Coat's, or Jacket's shirt is made of one of eight cloths, with a darker trim, the trousers of one of four, and a coat or a jacket of one of three; a Traveller's are always Sand Linen and Khaki Twill. Each is drawn in what `worn` says.
17. Open a colonist's details (the eye button) and its Equipped tab: each slot has his garment and what it is made of (for a Coat, `Long Coat, Brown Wool` or another of its three cloths in Outerwear, then his Boots, Trousers, and Shirt), and between them he stands facing you, seen level from head to feet, with his own skin, hair, and build in those garments. With it open, `/api/dev/wear?colonist=<id>&outfit=Guard`: the slots and the figure both change to the helmet and breastplate. With `outfit=Traveller` he has the pack's straps, and `Backpack, Canvas` is in no slot but under BACK on the Inventory tab; with `outfit=Coat` that box reads `Pack`.
18. `speed=0`. Spawn two rows of six, 1.3 m apart, the rows 3 m apart: a lean row (`height=1.78&girth=0&muscle=0&chest=0`) and a heavy row (`height=1.78&girth=1&muscle=1&chest=1`). Dress the six of each row with `/api/dev/wear?colonist=<id>&outfit=<name>` in Underclothes, Settler, Coat, Jacket, Guard, and Traveller. `what=colonists` reads each outfit back, and `outfit=Cape` is a 400 that lists the six names.
19. Order each to a point 1.5 m south so he stands facing you (a colonist spawned with the clock stopped is held mid-stride), `speed=1` until they stand, `speed=0`, camera on them at zoom 15, and read `what=uprights` until `figures.meshesBehind` is 0: until his mesh is built a figure is drawn from a coarser one, with a heavy outline and no face marks. Then: twelve people each in his outfit, each with both legs, brows, and a mouth. Underclothes is a chest band and shorts on bare skin. The Coat's skirt comes below the knee with a belt at the waist. The Jacket is quilted and thicker than a shirt. The Guard has a steel helmet with a ridge and a bar down the nose, a breastplate, a round pauldron on each shoulder, bracers, and greaves over his boots. The Traveller has two straps down his chest and his shirt tucked in, the belt over it, as the Settler's is. On the heavy row nothing of the body or of a garment underneath shows through what is over it, and no garment is cut off short of the body it is on.
20. Order each to a point 2 m north (`/api/dev/order?colonist=<id>&order=relieve_here&at=<x>,<y>`), `speed=1`, and `speed=0` once they stand: from behind, the Traveller's pack is on his back from his shoulders to his waist with a band round it, the helmet covers the Guard's hair, and the Coat's skirt hangs unbroken across the back of both legs. Do the same to the east and to the south-east: the pack stands out behind him at each turn, and each pauldron sits on its own shoulder.
21. Order the two in Coats 6 m off and stop the clock twice mid-stride: both thighs are inside the skirt at every step, with no knee or thigh through the cloth; a shin and boot show below the hem.
22. Zoom 3: each outfit still reads by its colour and shape, the Guard grey and the coats long.
23. Put a Traveller, a Guard, and a Coat to bed as step 14 does: the Traveller sleeps with no pack and no straps, under the blanket or out of it, and nothing lumps the cloth under his back. The Guard sleeps bareheaded in his shirt, his own hair on the pillow, with no helmet, breastplate, or pauldron on him or beside him; the Coat's collar shows above the blanket and its skirt does not show through it. Set a Traveller's Energy to 3 the moment he is spawned, with no bed he has seen: he lies on the ground with no pack and no straps, and has both again when he gets up (`need=Energy&value=100`, then `/api/dev/teleport?colonist=<id>&to=<where he lies>`, which wakes him). The same with a Guard: no armor on the ground, all of it again when he is up. While he sleeps his Equipped tab lists the armor and shows him standing in it.
24. Let a Traveller, a Guard, and a Coat each take the craft at the Workbench as step 13 does: the pack stays on his back as he leans over the top, and the skirt hangs from his hips behind him.

### Hair and beards

`/api/dev/colonist` takes `hairStyle=<name>`, `beard=none|stubble|full`, and `turn=<degrees>` (0 faces the viewer, 90 shows his left side, 180 his back). A built wood floor is a plain ground to judge hair on: `/api/dev/foundation?pts=-27,-72;-15.5,-72;-15.5,-60.5;-27,-60.5&built=1`.

25. `speed=0`. For each of the seven styles spawn a row at `turn` 0, 60, 90, 135, and 180, 1.3 m apart, with `hairColor=2&skin=1`, and look at zoom 20. Bald is bare skin with ears. Crop is a close cap the colour of skin and hair mixed, ears showing. Short has a side parting, the hairline lower on one side. Bun has a ball on the back of the crown. Bob covers the ears and hangs to the jaw, with one rounded shape behind the neck and no line across the back of the head. Long has a centre parting and hair down the back to the shoulder blades, seen from 90 round to 180 and hidden behind him at 0. Crest is one ridge from brow to nape over a head shaved at the sides. Every style is whole at every turn: no gap in the hair, no notch in its edge, no piece apart from the head, and no ear, nose, or mass of hair see-through.
26. Spawn `hairStyle=Short&beard=stubble` and `beard=full` at `turn` 0, 30, 60, and 90, and a full beard again with `hairColor=0&skin=0` and with `hairColor=4`. Stubble is a shadow on the jaw. A full beard covers the jaw and chin in the hair's colour, hangs a little below the chin, and follows the jaw round as he turns: at 60 it is on the cheek toward you and under the chin, and at 90 the head is over his jaw, and all that shows is a sliver before the face, mostly its dark outline. It never folds, floats off the face, or shows on the back of the head. A mouth shows on it.
27. Dress a Long, a Bob, a Crest, and a bearded Bun as Guards (`/api/dev/wear?colonist=<id>&outfit=Guard`) at the five turns: the helmet covers the crest, the bun, and the bob altogether; the long hair shows below the helmet's rim down the back from 90 round to 180; the beard shows under the helmet.
28. Spawn a Long, a Bob, and a Crest and set each one's Energy to 3 at once with `speed=1` (step 23): each lies on the ground with his hair round his head and nothing of it over his face. Put the same three to bed as step 14 does: the same on the pillow.
29. Seat a Long on a chair as scenario 40 does, at chair turns 0, 90, and 180: his hair is whole on his head and down his back at each. Seat a Long in the Traveller outfit and one in the Coat the same way: the same, with the pack put by.
30. `speed=0`. Spawn a row of `hairStyle=Long` at `turn` 0, 45, 90, 135, 180, 225, 270, and 315 and dress each as a Traveller, and a second row as Coats. The Traveller's pack is over his hair at every turn from the side round to the back, the hair showing between his head and the top of the pack, and no arm or strap is cut by the hair or the pack. The Coat's hair lies whole on the coat's back, over the collar, and under the arm nearer the viewer. Set `speed=1` and watch them walk off: nothing of the hair, the pack, or an arm flickers from one frame to the next.
31. Spawn twelve colonists in a row 0.9 m apart with `turn=180` and nothing else: from behind they are told apart by hair, by its shape as well as its colour, and no two side by side look the same person. Bald heads and crests are the rarest of the seven (about 1 in 15 and 1 in 20).
32. Zoom 3: the styles still differ, by colour and by outline (a crest's ridge, a bun, long hair on the back).

### The same six again

33. `what=uprights`: `figures.people` is the number of colonists in view (a person is a body in an outfit; two colonists alike in both count once), and `figures.heldMeshes` is about the number of colonists by the camera. Let them all walk about for a few minutes at zoom 3, then with twenty or more on the screen at zoom 12, and read it a few times: `heldMeshes` and `heldBytes` stay where they are (`heldBytes` over `heldMeshes` is under 0.4 MiB at zoom 12) however long they walk, and between two reads a few seconds apart `posesDrawnTotal` rises by nearly as much as `posesTotal`. Every walker's legs take every step, and nobody blinks or goes missing. Then turn everyone's mood and outfit about, reload (`/api/control?action=reload`), leave to the main menu, and exit while they walk: each happens at once and nothing is logged as an error.
34. Exit (`/api/control?action=exit`), launch again, and repeat step 1 with the same six spawns and nothing spawned before them: `what=colonists` reads the same six bodies as step 2, number for number, hair style and beard too, and the same `worn` as step 16, garment for garment and colour for colour, and Bob's are the same as before too.
35. Exit the game.
