# Scenario 39: Colonist bodies

**Status:** ready  
**Last verified:** 2026-12-21 (Debug): the six, the relaunch, the wall, the refusals, the outlines, the markers, the bench with the four ends of the range, and the mesh table pass; the six rolled colonists and three at the ends of the range took their beds and were covered right, given the wait of step 14

Every colonist is his own person: a body rolled when he is made, from the ranges and palettes in the Human's
`body.xml`, and drawn as that body whatever he does. Spec:
[skeleton-figures.md](../../technical/rendering/skeleton-figures.md), sections 4.3 and 4.13 (WOR-1487, Skeleton colonists).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Quick Start
has a clearing from (-27, -72) to (-16, -63), 35 m north of the landing; the steps use it.

`/api/state?what=colonists` lists each colonist's `body`: `height` (metres), `legs`, `shoulders`, `hips`,
`girth`, `muscle`, `chest`, `head`, and `skin` and `hairColor` as places in their palettes, with `skinHex`
and `hairColorHex` the colours. `/api/dev/time?speed=0` holds everyone still for a screenshot, and `speed=1`
lets them go. To look: `/api/control?action=camera&x=<x>&y=<y>&zoom=15`, then `/api/ui/screenshot`.

---

## Steps

### Six people

1. `/api/dev/time?speed=0`, then spawn six colonists a metre apart: `/api/dev/colonist?at=<x>,-67&name=C<i>` for `x` from -24.5 to -19.5. Each answers `entities` with one id.
2. Read `what=colonists`: each of the six has a `body`, no two alike. Every `height` is from 1.52 to 1.92, `girth`, `muscle`, and `chest` from 0 to 1, `skin` from 0 to 5, `hairColor` from 0 to 7, `hairStyle` is `Bun`, and `beard` is `none`. Note the six bodies.
3. Camera on them at zoom 15: six people who differ. The taller ones stand taller, in the order their `height`s say; a high `girth` is wider through the waist and a high `muscle` broader in the shoulders and arms; their skins and hair are the colours `skinHex` and `hairColorHex` name. Everyone has a bun, a shirt, trousers, and shoes, and no part of anyone is missing, apart from the body, or poking through his clothes.
4. Zoom 3 (the default): they still read as different people by height, skin, and hair.

### Against a wall

5. Put up a wall along the north of the clearing (`/api/dev/walls?pts=-25,-70;-19,-70&host=0`) and show it at full height (`/api/dev/wall-view?view=full`). A wall is 2.5 m tall.
6. `/api/dev/reveal?on=1`, since the wall hides the ground north of it from them and unseen ground is shaded, their heads with it. Spawn the two ends of the range against the wall's south face: `/api/dev/colonist?at=-23,-69.85&name=Tall&height=1.92` and `at=-21,-69.85&name=Short&height=1.52`. `what=colonists` reads those heights back.
7. Camera on them at zoom 15: both stand in front of the wall and well under its top. The tall one's bun comes a little past halfway up the wall's face and the short one's about two fifths of the way; the short one's crown is level with the tall one's eyes. Neither reads as tall as the wall, and the tall one reads about a quarter taller than the short one.
8. `/api/dev/colonist?at=-22,-69&height=2.4` is a 400 that names the range (`1.52 to 1.92`), and nobody is spawned. So is `skin=6`.

### The outline and the marker

9. Select the tall one (`/api/dev/select?colonist=<id>`): the yellow line runs round his whole shape, over the top of his head and bun, with no gap. Select the short one: the same, round his own smaller shape.
10. Click the tall one's head (the camera's `visible` box in `what=camera` gives the window point; his head is about 0.7 m up the screen from his feet): he is selected. Click the same height over the short one's feet: that is air above his head, and he is not selected.
11. Give each an episode as scenario 36 step 28 does (with time running, `speed=1`, or the thoughts do not lower his mood): the round marker stands just above each one's own head, higher for the tall one, clear of the hair on both.

### Each one walks, works, and sleeps

12. `speed=1`. Draft one of the six (select him, click Draft) and right-click 8 m away: he walks as himself, the same height, build, skin, and hair at every step and every heading. Do it for the tallest and the shortest.
13. Spawn a Workbench with Wood and Plant Fiber beside it and queue four beds, as scenario 36 step 18 does. Whoever takes the craft stands at the middle of the bench's front facing it, hands on the worktop. A short one stands nearly upright with a hand on the top either side of his head; a tall one bends over the bench from the hips, his head out over the top and his hands under it. Nobody's hands are in the air over the top or short of the bench. To see the ends of the range, spawn `height=1.92&girth=1&muscle=1&chest=1`, `height=1.92&girth=0&muscle=0`, `height=1.52&girth=1&muscle=1&chest=1`, and `height=1.52&girth=0&muscle=0` and `/api/dev/kill` each crafter once he has been seen, so the next takes the bench.
14. Spawn Straw Beds 3 m apart at `turn=0`, and a colonist at each end of the range a metre in front of each (`height=1.92&girth=1&muscle=1&chest=1`, `height=1.92&girth=0&muscle=0`, `height=1.52&girth=1&muscle=1&chest=1`, `height=1.52&girth=0&muscle=0`), and a few seconds later give each Energy 3 (`/api/dev/need?colonist=<id>&need=Energy&value=3`). The wait matters: a bed is one he has seen, sight is taken every fifth frame, and a colonist made to sleep in the frames before his first look knows no bed and lies down where he stands, whatever his body. Each lies along his mattress under the blanket, head on the pillow. The blanket's mound is longer under a tall sleeper and higher over a heavy one; nobody's feet, arms, or belly poke through it, and the tallest one's feet do not stick out past the foot of the cloth.
15. Click the blanket over a sleeper's legs: he is selected and the line runs round his head, shoulders, and the raised cloth.

### The same six again

16. `what=uprights`: `figures.bodies` is the number of colonists, and `figures.cachedBytes` is well under 268435456 (256 MiB). Let them all walk about for a few minutes at zoom 3 and read it a few times: it grows by about 22 KiB a mesh, `figures.meshBuildsTotal` rises more slowly at each read, and `figures.meshesDeferred` falls to 0 or 1; it stays under the bound. At zoom 12 with a dozen or more walking it is different, and is meant to be for now: the table reaches the bound, falls back to about three quarters of it, and climbs again, `meshBuildsTotal` rises by one a frame, and most walkers are `meshesDeferred` at any read. Nobody blinks or goes missing; a walker's legs move in fewer steps than his walk has.
17. Exit (`/api/control?action=exit`), launch again, and repeat step 1 with the same six spawns and nothing spawned before them: `what=colonists` reads the same six bodies as step 2, number for number, and Bob's is the same as before too.
18. Exit the game.
