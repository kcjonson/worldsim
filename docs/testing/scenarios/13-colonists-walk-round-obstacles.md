# Scenario 13: colonists walk round obstacles

**Status:** ready  
**Last verified:** 2026-12-14, regression pass over the finished behavior migration (WOR-1406). 2026-11-12, steps 6 and 8 rewritten and run 2026-11-13, step 11 added 2026-12-04 and its wandering part (from setting his needs on) run that day, steps 13 to 20 added and run 2026-12-14, steps 18 to 20 changed and 21 to 27 added for the terrain pace and run that day

A colonist walks into fresh dense ground and goes round the obstacles, and panning the camera away
changes nothing. The nav mesh ends at the meshed area, the union of every mover's limit, and grows as they walk. Spec: [nav-mesh-variable-resolution.md](../../technical/nav-mesh-variable-resolution.md)
(4.4 to 4.7).

---

## Steps

Build `world-sim` (RelWithDebInfo), launch it with `--background --no-settings` and no other flags, click Enter Expedition, then Quick Start. The dev server is on 127.0.0.1:8081. A camera jump is `curl.exe "http://127.0.0.1:8081/api/control?action=camera&x=<x>&y=<y>&zoom=<z>"`. Quick Start lands in a forest by a river. Player visibility is on: ground nobody has seen is black, and a move order onto it walks the colonist to the edge of seen ground (scenario 14). Steps 3 to 5 and 10 want orders to land where clicked, so they run with reveal on (`curl.exe "http://127.0.0.1:8081/api/dev/reveal?on=1"`), and steps 6 to 9 with it off (`...reveal?on=0`). Steps 15, 16, 18 to 20, and 24 to 27 order him to a point by a camera jump onto it at zoom 3 and a right-click at the middle of the window. A surface's speed modifier is in [Biome ground covers](../../design/features/game-view/biome-ground-covers.md#movement-speed-modifiers) (Grass 0.95, GrassTall 0.88, Mud 0.55, a Wood floor 1.15); `curl.exe "http://127.0.0.1:8081/api/dev/ground?pts=<x>,<y>"` names the `surface` at a point.

1. Read the colonists (`curl.exe "http://127.0.0.1:8081/api/state?what=colonists"`: Bob's `id`, `x` and `y` as BID, BX, BY), select him (`curl.exe "http://127.0.0.1:8081/api/dev/select?colonist=<BID>"`), click Draft in his panel, and `...camera&x=<BX>&y=<BY>&zoom=3`: his task reads "Controlled".
2. Right-click a spot in the forest about 40 m from Bob, away from the river and the other colonists: a marker shows, he walks there going round every trunk on the way, never through one, and never stops dead or steps back as trees come in ahead of him.
3. Turn reveal on. Repeat step 2 five times, each from where he stands and in the same direction, about 200 m past where anyone has been: the same each time; screenshots along the way show no trunk he walked through.
4. Right-click a spot about 40 m ahead again, then at once `...camera&x=<BX+2000>&y=<BY>&zoom=3` and poll `what=colonists` every few seconds for 30 s: Bob's `x` and `y` keep moving toward the spot and stop on it.
5. `...camera&x=<Bob's x>&y=<Bob's y>&zoom=3`: he stands at the spot with no trunk under him, as he would had the camera stayed.
6. Turn reveal off. Move the camera 300 m past where Bob has been and right-click there on the black: a marker shows at the edge of seen ground, not at the click, and Bob walks to it and stops.
7. Press N, then `...camera&x=<BX>&y=<BY>&zoom=0.5`: the nav overlay's mesh round the landing is a disc about 150 m in radius (plus the band Bob walked), and nothing is drawn past its edge.
8. On the side of the disc away from Bob's walk, right-click about 40 m outside its edge: the marker shows at the edge of seen ground inside the mesh, and Bob walks there and stops.
9. Right-click just inside the disc's edge on that side, then about 40 m farther out each time the mesh reaches it, three times: the mesh grows along his way ahead of him, and he never stands at its edge for more than a moment.
10. Turn reveal on (the loop's middle is unseen). Walk Bob, in orders of about 30 m, round a loop about 150 m across (a smaller one meshes its own middle) that starts and ends on the walked band, then across the middle of the loop: the loop leaves an unmeshed hole, and walking across it fills it.
11. Press N to hide the overlay and click Release in Bob's panel. Set each of his needs to 100 (`curl.exe "http://127.0.0.1:8081/api/dev/need?colonist=<BID>&need=<id>&value=100"` for each id in his `needs`) and give him a berry (`...api/dev/give?material=Berry&n=1&where=colonist`), so nothing but wandering is left to him, and poll `what=colonists` for 30 s: he takes short walks of 2.4 to 8 m about where you released him, a moment's pause between them, never into a trunk (`idlesAbout` holds that spot, its `drawn` null). His card reads "Wandering"; press T: the task list's "Selected:" line reads "All needs satisfied", and the queue shows `[Idle] All needs satisfied - score 0`.
12. Draft him, then right-click a spot about 40 m from Bob, and while he walks read his position (`what=colonists`) and `...camera&x=<x>&y=<y>&zoom=12` with what it gave: his legs and arms swing over his yellow selection outline, which stays behind him.
13. Select Bob and read his `x` and `y` as BX, BY: his panel reads "Controlled" (drafted in step 12; don't click Draft again, which releases him).
14. Lay a built wall 10 m long from 2 m east of him at a slant, free at both ends (`curl.exe "http://127.0.0.1:8081/api/dev/walls?pts=<BX+2>,<BY>;<BX+7>,<BY+8.66>&close=0"`): `what=construction` lists it `Built`, its far end at <BX+7>,<BY+8.66>.
15. Order him to P1, at <BX+5.2>,<BY+8.54> (1.5 m to one side of the wall, level with a spot on it 1 m short of its far end): he arrives, and his `what=colonists` entry reads `"movement":{"active":false` within 0.15 m of the marker.
16. Order him to P2, at <BX+7.8>,<BY+7.04> (1.5 m to the other side, level with the same spot), then to P1, four times each way: he goes round the far end and arrives the same way every time, and never stands still with `movement.active` true.
17. Lay a built Wood floor 12 m long east of the wall (`curl.exe "http://127.0.0.1:8081/api/dev/foundation?pts=<BX+10>,<BY-1>;<BX+22>,<BY-1>;<BX+22>,<BY+1>;<BX+10>,<BY+1>&material=Wood&built=1"`): `what=construction` lists it `Built`. Bob is still drafted from step 12.
18. Order him to <BX+8>,<BY>, 2 m west of the floor: he arrives, and his `movement.groundSpeedScale` reads the modifier of the surface `ground` names under him (Grass, 0.95, at the Quick Start landing).
19. Order him to <BX+21>,<BY>, across the floor: `movement.groundSpeedScale` reads the ground's modifier until he steps onto the floor at <BX+10>, then 1.15 until he stops.
20. Order him to <BX+11>,<BY>, 10 m back along the floor, reading `what=colonists` and `what=time` together as fast as they answer: from the first reading with `movement.active` true to the first with it false, `simulationSeconds` moves 240 to 262 game seconds (5 to 20 more if timed from the order; a late first reading shortens it), where a 10 m order takes 297 divided by the ground's modifier (313 on Grass).
21. `curl.exe "http://127.0.0.1:8081/api/dev/ground?pts=-24.5,99.5;-23.5,99.5;-22.5,99.5;-21.5,99.5;-20.5,99.5;-19.5,99.5;-18.5,99.5;-17.5,99.5;-16.5,99.5;-15.5,99.5;-14.5,99.5"`, a straight 10 m stretch south of the landing: all eleven points answer `surface` Grass and `valid` true.
22. The same for -22.5,80.5 to -12.5,80.5, every metre: all eleven answer GrassTall and `valid` true.
23. The same along the row -73,10 to -63,10, every metre, by the creek: all eleven answer Mud and `valid` true.
24. Teleport him to -24.5,99.5 (`curl.exe "http://127.0.0.1:8081/api/dev/teleport?colonist=<BID>&to=-24.5,99.5"`), then order him to -14.5,99.5, timed as in step 20: `movement.groundSpeedScale` reads 0.95 the whole way, and the walk takes 303 to 322 game seconds. He stops 0.1 m short of the spot, so he walks 9.9 m at 2 m per game minute scaled by the ground's modifier: 297 divided by 0.95 is 313.
25. Teleport him to -22.5,80.5 and order him to -12.5,80.5: the scale reads 0.88 the whole way, and the walk takes 327 to 348 (297 divided by 0.88 is 338).
26. Teleport him to -73,10 and order him to -63,10: the scale reads 0.55 the whole way, and the walk takes 524 to 556 (297 divided by 0.55 is 540).
27. Lay a built Wood floor round the Mud row, the rectangle with corners -74,9.5, -62,9.5, -62,10.5, and -74,10.5 (`curl.exe "http://127.0.0.1:8081/api/dev/foundation?pts=-74,9.5;-62,9.5;-62,10.5;-74,10.5&material=Wood&built=1"`), teleport him to -73,10, and order him to -63,10: `ground` at -68,10 still names Mud, the scale reads 1.15 the whole way, and the walk takes 250 to 266 (297 divided by 1.15 is 258).
28. `curl.exe "http://127.0.0.1:8081/api/control?action=exit"`.

In a world where one of the stretches in steps 21 to 23 is not one surface, find another with the `ground` verb: probe a line every metre until eleven points in a row answer the same `surface` and `valid` true, and use its ends in place of those in steps 24 to 27.
