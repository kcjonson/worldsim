# Scenario 40: Colonists sit

**Status:** ready  
**Last verified:** 2026-12-27 on the round planet, steps 1 to 17; step 6 failed at turn 0 with the 1.92 m sitter, who hides the whole or nearly the whole chair; step 2 moved onto the clearing. 2026-12-25 on the round planet (RelWithDebInfo): steps 2 to 17 by dev verbs, the look read from screenshots at zoom 15 and zoom 3; step 1 not run. Step 13 was read from frames too far apart to catch a single wrong frame  

A colonist who eats with a free chair he has seen in reach sits on it to eat: on the seat, turned with the
chair, in front of its back when the back is away from you and behind it when it is toward you, his feet on
the ground. Then he stands and walks off. Spec:
[skeleton-figures.md](../../technical/rendering/skeleton-figures.md), sections 4.9, 4.12, 5.3, 5.9, and 5.11 (WOR-1487, Skeleton colonists; WOR-1482, colonist sitting).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Quick Start
has open grass from (34, -38) to (46, -32), north-east of the landing across no water; the steps use it.
`/api/dev/reveal?on=1` shows it whoever has seen it.

A spawn is `/api/dev/spawn?def=Chair&at=<x>,<y>&n=1&scatter=0&turn=<degrees>`: `turn` is degrees clockwise,
with the chair's front down the screen at 0. `/api/dev/time?speed=0` holds everyone still for a screenshot, and
`speed=1` lets them go. To look: `/api/control?action=camera&x=<x>&y=<y>&zoom=15`, then `/api/ui/screenshot`.

A colonist is seated while `what=colonists` reads his `action` as `human/eat` and his `nav.taskState` as
`Arrived`. A meal lasts a few seconds at `speed=1`, so stop the clock the moment everyone is seated.

Step 1 is the asset manager (`asset-manager --background`, port 8070).

---

## Steps

### The chair

1. Asset manager, search `Chair` and click it: a wooden chair with a seat of three boards on two front legs, and a back of two posts and a rail that stands a little behind the seat with a gap between. The summary counts no error or warning for it. With Collider ticked, two outlines show: one round the seat and one round the back. In the row of turns under the preview, the seat and the back keep their places at every turn, with no part of one drawn through the other.

### Sitting to eat

2. Game. `speed=0`. Spawn six chairs 1.8 m apart at `y=-37`, `x` from 34.6 to 43.6, at turns 0, 35, 90, 150, 180, and 250.
3. Spawn a colonist 0.7 m in front of each chair (for a chair at turn `t`, at `x - 0.7 sin t`, `y + 0.7 cos t`) with `height=1.92`, and give each 4 berries where he stands (`/api/dev/give?material=Berry&n=4&where=colonist&at=<x>,<y>`).
4. `speed=1`, half a second later set each one's Hunger to 20 (`/api/dev/need?colonist=<id>&need=Hunger&value=20`), and stop the clock when all six are seated. Each walked to a chair of his own; no two share one.
5. Camera on the row at zoom 15. Each sits on his chair's seat, turned the way the chair faces: facing you at 0, three-quarters at 35, side on at 90, his back to you at 150, 180, and 250. Nobody sits square to you on a chair turned another way.
6. At 0 and 35 the chair's back is behind him: he covers it, and his legs come forward over the seat. At 150, 180, and 250 the back is toward you: the rail and its posts are drawn over his hips and lower back, his head and shoulders show above the rail, and his thighs lie on the seat behind it. At 90 the back stands beside him and covers nothing of him but what is behind it. At no turn does the whole chair cover him or he the whole chair, and no sliver of him shows through a post or of a post through him.
7. Both feet of each are flat on the ground under his knees, his knees are about as far apart as his hips, and his hands lie on his thighs. No foot hangs in the air or is sunk in the ground. At 0 he reads as sitting, not standing: his lap is a short block under his trunk.
8. Kill the six and repeat steps 3 to 7 with `height=1.52`: the same, each a smaller person on the same chairs, feet on the ground.
9. Repeat with `height=1.8&girth=1&muscle=1&chest=1` in the Guard outfit (`/api/dev/wear?colonist=<id>&outfit=Guard`), and with `girth=0&muscle=0` in Coat and in Traveller. All six of each row are drawn, at every turn. The Guard's helmet, pauldrons, and greaves are on him and in their places. The Coat's skirt lies over his lap to his knees, falls a little from them, and covers no part of the chair's back. The Traveller has no pack and no straps while he sits.
10. Zoom 3 (the default): each still reads as a person on a chair, the back showing in front of the three who face away.

### Selected

11. Zoom 15. Select a sitter at 0 (`/api/dev/select?colonist=<id>`): the yellow line runs round his whole shape with no gap. Select the one at 180: the line runs round his head, shoulders, and arms, and stops where the chair's rail covers him; no yellow is drawn over the rail or the posts.
12. Click a sitter's head: he is selected. Click the rail in front of a sitter who faces away: the chair is selected, not he. Click his back just above the rail: he is selected.

### Getting up

13. `speed=1` with one hungry colonist and one chair, a screenshot as often as they come: he walks to the chair, is seated on it facing its front in the next frame he is seen, eats, then stands in front of it and walks off. In no frame is he drawn whole over the chair's back while it is toward you, or under its seat.
14. A Traveller has his pack again once he stands.
15. With the clock stopped and a sitter at turn 0, spawn a colonist a quarter metre to the side of the chair's middle and 0.28 m before it (`/api/dev/colonist?at=<x+0.22>,<y+0.28>`), between the chair's front and the sitter's feet, and another 0.7 m before it: the first is drawn over the chair and under the sitter, the second over the sitter's feet.
16. With six sitters in view set the camera's zoom to 4 and back to 15: all six are drawn at both zooms and in every screenshot between, and `/api/state?what=uprights` shows `meshesWaited` at 0.
17. Exit the game.
