# Scenario 50: The supply chain

**Status:** ready  
**Last verified:** 2026-12-25, on the round planet, all steps (1 to 21): 1 to 15 in one world, 16 to 19 in another, and 20 and 21 in a third. 2026-12-27 (RelWithDebInfo), step 22. 2026-12-27 (Debug), steps 1 to 10, 16, and 23. 2026-12-27 (RelWithDebInfo), steps 22 to 26. Steps 28 to 31 not run yet.  

Three colonists feed each other without a click: Ann fells trees, Bob stocks the box, and Cid makes chairs, then builds, out of it. See [Work priorities](../../design/game-systems/colonists/work-priorities.md).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. Pause (`/api/dev/time?speed=0`). With `/api/dev/spawn?n=1&scatter=0`, a `def=StorageBox` at -20,-28 and a `def=Workbench` at -24,-27. `/api/dev/colonist?n=1&name=Ann&at=-28,-25`, then `/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=belt&at=-28,-25` for her axe; Cid at -22,-25.5. Teleport Bob to -20,-25. Run at `speed=3`, and fill their needs (`/api/dev/need?colonist=<id>&need=<name>&value=100`) every few game hours so that nobody stops to sleep. From here on nobody is moved by hand: with no work they stroll about where they last worked, ate, or slept, near enough for Bob to see the logs.

1. Select the box and press Configure. Type 60 in Wood's Minimum and 100 in its Maximum, and press Enter: Wood's count is amber, with no icon. Close it.
2. P opens the work table. Tick Show all work, then P twice, so it opens with every row in view. Set the three as in [scenario 44](44-work-priorities-table.md), steps 4 to 6: Ann without Hauling, Crafting, or Construction; Bob with Stock alone; Cid with Crafting and Workbenches alone. Everyone reads `~` in Food, Crafting, Gathering, and Hauling. Close it.
3. Run. Ann fells a tree, the logs lie at its stump, and she walks to the next with no logs on her.
4. Bob carries the logs to the box, 13 at most a trip.
5. In the box's Configure, untick everything but Wood, or Bob goes on bringing in the stones lying about. Ann stops once the box and the logs on the ground hold 60 Wood. The box ends at 60 or over, and nobody has work: the table reads "3 idle".
6. Select the bench, open its crafting, and queue 15 Wooden Chairs. Cid takes Wood from the box, two at a time, and the chairs come out as crates round the bench.
7. The box falls under 60. Ann goes for a tree by herself. Bob hauls the logs, and the box is at 60 or over again.
8. Fifteen crates. Bob made none of them, and Ann carried no logs.
9. Orders, Chop, and drag over two trees: Ann fells those two, and Bob hauls their logs, though the box is over its minimum.
10. Set Wood's Minimum to 150 and its Maximum to 200 in the box's dialog, and switch Ann's Gathering off in the table: Fell trees, Materials, and Workbench show the hours done. Two game hours later Fell trees reads "Nobody allowed" in red. Switch it on: she is at a tree at once.
11. Build, Foundation: a rectangle from -18.5,-33.5 to -16,-31. In the table, Cid: Crafting off, Construction on, and Build sites on. He carries 13 Wood from the box to the site and builds the floor.
12. Ann fells the next tree and Bob fills the box again behind the builder.
13. `/api/dev/storage?at=-20,-28&item=SmallStone&max=<the SmallStone the box holds in what=storage, plus 4>`, and `/api/dev/give?material=SmallStone&n=4&where=loose&at=-12,-26`. As soon as Bob has the stones (`inventory` in `/api/state?what=colonists`), `/api/dev/give?material=SmallStone&n=4&where=storage&at=-20,-28`: the box is full when he gets there. He sets his four down beside it and goes on with none on him.
14. `/api/dev/storage?at=-20,-28&item=Stick&takes=0`. In the table, switch Ann's Hauling on. Two `Flora_WoodyBush` with `/api/dev/spawn?n=1&scatter=0`, at -30,-30 and -33,-30. Orders, Harvest, and drag over both. Nothing takes sticks, so she sets each bush's down beside it, a pile by each, and goes on with none on her. Switch her Hauling off.
15. Queue 30 more chairs, Cid back on Crafting, and leave their needs alone for two days. They sleep, eat, and drink by themselves. Idle, nobody is off by himself: in `what=colonists` `idlesAbout` is, once he has slept, mostly where he last did, he is within 10 m of it nearly always, and Bob is never over 30 m from the box. The logs are picked up within an hour or so of falling, unless Bob is asleep.

From nothing, in a fresh launch with nobody holding an axe: the same setup without the `give`, a `def=CraftingArea` at -21.5,-31.5, and the numbers and roles of steps 1 and 2. Then with `/api/dev/give?where=loose`, 2 `SmallStone` at -18,-31, 1 `Stick` at -18,-30.4, and 1 `PlantFiber` at -18,-31.8.

16. In the box's Configure dialog Wood has a red icon that says "Needs an Axe".
17. Queue 1 Primitive Axe at the crafting area and 15 Wooden Chairs at the bench. Cid carries the four things in and makes the axe, which ends on the ground beside the crafting area.
18. Ann fetches the axe untold and fells a tree with it.
19. Cid starts on the chairs with the first logs. Bob fills the box, and Cid draws on it.

Thirsty with no water known, in a fresh launch at `speed=1`: `/api/dev/colonist?n=1&name=Ann&at=-350,-250`, a `def=CraftingArea` at -346,-250, and with `/api/dev/give?where=loose`, 2 `SmallStone` at -348,-247, 1 `Stick` at -350,-247, and 1 `PlantFiber` at -349,-248. `/api/dev/craft?recipe=Recipe_AxePrimitive&n=1&at=-346,-250`.

20. While Ann is making the axe, set her Thirst to 20. She leaves it at once and walks about, turn after turn. Her card reads "Seeking food/water" inside its tile, her panel "Looking for food or water", and in `what=colonists` `needsWithNoSource` is `["thirst"]`. She does no work while she knows of no water.
21. Teleport her to -20,-40, a few metres from the river. She sees the river, walks straight to it, and drinks, and `needsWithNoSource` is empty from the moment she sees it.

A refill before more stones, in a fresh launch with Bob alone at -20,-25: a `def=StorageBox` at -20,-28 and another at -5,-28, `/api/dev/give?material=Wood&where=storage` for 10 in the first and 60 in the second, and `/api/dev/spawn?def=SmallStone&at=-26,-24&n=8&scatter=3`.

22. Run. As soon as Bob has his first stones (`inventory` in `/api/state?what=colonists`), `/api/dev/storage?at=-20,-28&item=Wood&min=14`: he picks up no more, but for one he may be reaching for already, puts the stones he has in a box, fetches Wood from the far box to the near one, and then goes back for the other stones.

One total between two gatherers, in a fresh launch, paused, with nobody holding an axe: Bob at -20,-25, Ann at -28,-25, a `def=StorageBox` at -20,-28, and `/api/dev/spawn?def=Flora_WoodyBush&at=-26,-30&n=5&scatter=3`. The box: `item=SmallStone&takes=0`, `item=PlantFiber&takes=0`, then `item=*&category=RawMaterial&min=10`.

23. Run. Both pick the bushes and carry in, and neither starts another cut once 10 raw materials are in the box or on their way to it, counting what a cut under way will give. A bush gives one stick a cut, so the storage container ends at exactly 10.

Other work before a far stone, in a fresh launch, paused, with Bob alone at -20,-50 and no box: with `/api/dev/give?where=loose&n=1` a `SmallStone` at -20,-65. Run a second so that he sees it (he sees about 40 m), and pause. Teleport him to -20,-25, then a `def=StorageBox` at -20,-28, a `SmallStone` at -21,-25, and a `Stick` at -14,-25.

24. Run. Bob takes the near stone, brings it to the box, then fetches the stick, and goes for the far stone last, after any stones that lay nearer already, to the east. His task queue (select him, Tasks) shows each haul's distance, level, and waiting.

Two boxes short of one load, in a fresh launch, paused, with Bob alone at -20,-25: a `def=StorageBox` at -20,-28 and another at 10,-28, and with `/api/dev/give?where=loose&n=12` a `Stick` pile at -22,-25. Then `/api/dev/storage?at=-20,-28&item=Stick&min=2` and `/api/dev/storage?at=10,-28&item=Stick&min=10`.

25. Run. Bob takes all 12, puts 2 in the near box and 10 in the far one. Again in a fresh launch with `item=Stick&priority=Critical` for the far box and no minimum: the same. With neither, all 12 go in the near box.

Goods cut for a far box, in a fresh launch, paused: Ann at -28,-30 with Hauling off, a `def=StorageBox` at 40,-28, one `Flora_WoodyBush` with `/api/dev/spawn?n=1&scatter=0` at -30,-30, and `/api/dev/storage?at=40,-28&item=Stick&min=1`.

26. Run until her stick lies by the bush, and pause. Bob at -28,-29.5 with Gathering off, a `def=StorageBox` at -30,-27, and `/api/dev/storage?at=-30,-27&item=Stick&min=1&priority=Critical`. Run: Bob walks the stick to the far box, past the critical one beside him. His task queue shows "cut for it".

A box waiting for one load, in a fresh launch, paused, with Bob alone at -20,-50 and no box: with `/api/dev/give?where=loose&n=1` a `Stick` at -20,-65. Run a second so that he sees it, and pause. Teleport him to -20,-25, then a `def=StorageBox` at -20,-28, 10 `Stick` at -22,-25 (`n=10`), and `/api/dev/storage?at=-20,-28&item=Stick&min=10`.

27. Run. Bob takes the 10 sticks and puts them in the box straight away. The far stick he fetches after that, once nothing better is left.

A load of several kinds. For each of steps 28 to 31 a fresh launch, paused, with Bob alone at -6,-27 and a `def=StorageBox` at 10,-28: `/api/dev/storage?at=10,-28` with `item=*&category=RawMaterial&takes=0`, then `item=Stick`, `item=Shirt`, `item=PlantFiber`, and `item=Wood`. Read `inventory` and `task` in `/api/state?what=colonists`; his panel shows the task's text too. What a box holds is in `what=storage`.

28. `/api/dev/storage?at=10,-28&item=Stick&min=10`, and with `/api/dev/give?where=loose`, 10 `Stick` at -8,-27, 1 `Shirt` at -12,-26, and 1 `PlantFiber` at -28,-25. Run. Bob takes the sticks, then the shirt ("Hauling Shirt to storage"), and walks in with both: "Stocking Stick and Shirt into storage", in either order. Both go in at one visit. The fiber he fetches on another trip.
29. 10 `Stick` at -8,-27 and 1 `Shirt` at -12,-26. Run until he has walked in past x = 0 with both, and pause. A second `def=StorageBox` at -5,-28, `item=*&category=RawMaterial&takes=0` and `item=Shirt` for it, and `item=Shirt&takes=0` for the first. Run: the sticks go in the first box and the shirt in the second. Nothing is left on the ground.
30. The goods of step 29. As he walks in with both, `/api/dev/need?colonist=<id>&need=Thirst&value=20`. He goes to drink with both kinds on him, then brings both in.
31. 3 `Wood` at -8,-27, 2 `Stick` at -9,-27, and 1 `PlantFiber` at -10,-27. He brings all three in one trip, the wood in his arms. On the way his task names one of the three, whichever, and "2 more": "Stocking Plant Fiber and 2 more into storage".
