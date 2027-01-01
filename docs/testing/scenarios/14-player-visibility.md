# Scenario 14: player visibility

**Status:** draft  
**Last verified:** 2026-12-27, steps 60 and 61, added that day. 2026-12-25, a later build on the round planet: steps 1, 8, 9, 13, 16 to 21, 23, 26, 27 and 29 to 33 now pass. Earlier that day, steps 1 to 57, on the round planet. Passed: 1 to 7, 10 to 12, 14 to 16, 18, 19, 22 to 25, 27, 29 to 57. Failed: 8, 9, 13 and 26 (trees were not sight bodies, so no trunk triangles and no forest depth), and 17 and 20 (with the TestTallBox standing, the dimming drew nothing). The flat-map build passed both. 21 was judged by `visibility`'s `seenSquareMeters` only. At step 28 no triangle showed by eye.

Colonists reveal the ground: bright in sight, tinted once seen, black never seen, with soft edges, faint triangles behind trunks, and soft-sided shadows behind walls and tall bodies; colonists see over anything lower than their eyes, a BigRock included. Specs: [player-visibility.md](../../technical/player-visibility.md), [sight-softening.md](../../technical/sight-softening.md).

---

## Setup

Launch as [../README.md](../README.md) says and take Quick Start. It is seeded, so the landing is the same each run: forest, the drop at (-26, 25) (`/api/state?what=landing`), with a river south-west of it. Teleport Bob to (-23, -29) before step 1 (`/api/dev/teleport?colonist=<id>&to=-23,-29`): every place he walks to below is round there, north of the river and west of the creek. The sight steps spawn a `BigRock` (1.5 m tall, so too low to block sight) and a `TestTallBox` (2 m tall, 1.2 m square and centred on the spawn point, the tall opaque body; the spawn goes by the placement rules, so its whole square must be clear buildable ground). The verbs used are `/api/dev/` `spawn`, `ground`, `select`, `walls`, `opening`, `door`, `colonist`, `kill`, `teleport`, `reveal`, `time`, and `visibility?x=&y=` (seen, visible); `/api/state?what=doors` gives each door's `id` and whether it is open. To order drafted Bob to a point, jump the camera there and right-click the window's centre. Once he is drafted, never left-click empty ground with no tool active: that deselects him, which releases him. +y is south.

---

## Steps

1. Zoom 0.5 on Bob: a bright disc round him, a tinted disc about 300 m across, black beyond.
2. Zoom 3 on Bob: 100 m east reads seen, not visible; 300 m east reads neither.
3. Click the crown of a mature tree 80 m east at zoom 6: it is selected, one outline, oak or maple.
4. Jump 250 m out (all black) and click where a tree stands: nothing is selected.
5. Select Bob and click Draft once: his panel says Controlled.
6. Zoom 3 on him: his bright area's edge is a soft fade, no hard line.
7. Jump to (-23, 117), 146 m south of where he starts, at zoom 1: the tint fades into the black, and the black is solid.
8. Press V on Bob: the green rim sits closer to him where trees are dense than where they thin. Press V again.
9. Zoom 12 behind a trunk near him: a faint short triangle behind it, longer behind a thick oak, none reaching the rim.
10. Order him to (-29.6, -67.9): he walks there.
11. Spawn a `BigRock` at (-29.6, -63.9), 4 m south of him: no shadow behind it, the ground past it as bright as round him.
12. Read `visibility?x=-29.6&y=-58.2`, behind the rock: `visible` is true.
13. Read `sightBodies`: none of Bob's bodies is the BigRock, and every trunk is `soft`.
14. Order him to (-29.6, -61.2), past the rock: he walks round it.
15. Order him back to (-29.6, -67.9): he walks round it again.
16. Spawn a `TestTallBox` at (-34.1, -66.9), 4.5 m west of him: the answer's `entities` holds one id; note it.
17. Read `sightBodies`: the box is `opaque`, about 1700 mm across, and a full shadow runs from it to his rim, soft-sided.
18. Read `visibility?x=-37&y=-66.3`, behind the box: `visible` is false.
19. Read `ground` at (-34.1, -66.9), the footprint's middle and the spawn point: `valid` is false.
20. Order him to (-32, -73.2), then to (-24, -73.2): the box's shadow turns, its soft side sliding with no jump.
21. Watch behind him on that walk: the tinted area never shrinks.
22. Order him to (-37, -65.4), past the box on a straight line through it: he walks round its north face.
23. `kill?colonist=<the box's id>`: its shadow and its body are gone.
24. Read `ground` at (-34.1, -66.9): `valid` is true.
25. Order him to (-20, -64.7): he walks there.
26. Spawn a colonist at (-20.5, -63.2), among the trees beside Bob: no trunk's triangle darkens ground the other colonist sees.
27. Remove her: her bright area goes, and his stays.
28. Build a 0.5 m wall from (-15.1, -64.95) to (-15.1, -64.45): a barely visible triangle behind it, about a metre long.
29. Build a 2 m wall from (-15.1, -62.7) to (-15.1, -60.7): a full shadow with soft sides.
30. Build a closed wall loop (-20, -69.2), (-16, -69.2), (-16, -65.2), (-20, -65.2): a 4 m room.
31. Add a door at (-18, -65.2) and a window at (-18, -69.2): a door in the south wall, a window in the north. Note the door's id.
32. Order Bob to (-18, -67.2): once the door reads `closed`, light leaves through the window only. `door?id=<id>&set=always-open`: it leaves by the doorway too, each beam soft-sided.
33. Order him to (-18, -65.9): the beam through the door keeps a bright core.
34. Set the game speed to 0 (`time?speed=0`): no one moves, Bob stays at (-18, -65.9).
35. Spawn a colonist at (-28, -67.2), 8 m west of the room, and run a second (`time?speed=1`, then `speed=0`): along its west wall no dark strip, only the shadows off its two west corners.
36. Remove her.
37. Set the game speed back to 1 (`time?speed=1`): Bob's panel still says Controlled.
38. Order Bob to (-22, -62.2), out the door and past the room's south-west corner: the room's shadow swings round the corner with no jump.
39. Order him to (-25, -330) and twice more north into the black: the tint's edge sits just outside his bright rim, no dark band between.
40. Set 10x (`time?speed=3`), order him north into the black twice more, set 1x: the tint's edge sits within a few metres of his rim.
41. Teleport him to (-23, -29), open Production and click Crafting Area (`production_menu_CraftingArea`), and hover tinted ground at zoom 6: the ghost reads valid.
42. Click: a crafting area is placed, and the tool stays on. Press Escape: it closes.
43. Jump 250 m south into the black, open Production and click Crafting Area again, and hover: the ghost is faint dark red; a click places nothing. Press Escape.
44. Right-click the black 100 m north of his seen ground (the river is south and west of him): a marker at the edge for a second, and Bob walks there and stops.
45. As he arrives: a bright disc opens past the old edge.
46. Right-click the black again: he walks on to the new edge.
47. Turn reveal on: no black, no tint.
48. Right-click 15 m past his seen ground: he walks to the click.
49. Turn reveal off: black and tint return, the ground he opened still tinted.
50. Jump the camera east 300 m at a time to 2.4 km: the Chunks readout never rises, and falls.
51. Teleport Bob to (242, 10) and wait a second: (257, 10) reads seen and visible, (274, 10) neither. Teleport him on to (304, 10) and wait a second: (319, 10) reads seen and visible, (336, 10) neither.
52. Teleport him to (-23, -29) and view (333, 10) at zoom 6: trees drawn up to the seen edge, none cut off along the chunk border at x 337.
53. Jump 4 km east and back: the same picture.
54. Build a wall from (-14, -35) to (-14, -29), 9 m east of Bob, and zoom 20 on it: the tint starts past it, on its east side.
55. Look at its top: light tan, even.
56. Turn reveal on: the top stays as it was. Turn reveal off.
57. Build a closed room from (-25.8, -41.8) to (-18.2, -37.2) with a door in the middle of its south wall and a window 2.5 m to either side. Teleport Bob to (-22.8, -39.5), set the walls to full height, and view (-22, -39.5) at zoom 30: the walls' faces inside the room are lit from foot to top, each evenly. The south wall's outer face is dark but for the glass and the door, and light falls on the ground from under the windows only, the door `closed`. Set it `always-open`: light falls from the doorway too.
58. Set that door `ordinary` and teleport him to (-23, -33): it reads `closed`, the south wall's outer face is lit from foot to top, each other face he can't see is dark, and no light or dark fleck shows on any wall.
59. Set the walls to short: the same faces are lit and dark, the door still `closed`.
60. Lay a built Wood foundation (-46, 0) to (-30, 12) and two built walls on it with a 0.9 m gap between, (-41, 5) to (-38.45, 5) and (-37.55, 5) to (-35, 5). Teleport him to (-38, 5.2) and order him to (-38, 3), then back: as he comes out on either side the ground behind the walls goes dark at once with a soft edge, none of it staying lit for a few steps.
61. Lay one (-27, -1) to (-15, 11) and on it a closed L-shaped room, (-26, 0), (-16, 0), (-16, 4), (-22, 4), (-22, 10), (-26, 10). Teleport him to (-22.4, 3.4) and order him to (-18, 3.4): the south leg goes dark from the inner corner as he passes it.
62. Click Release, then exit.
