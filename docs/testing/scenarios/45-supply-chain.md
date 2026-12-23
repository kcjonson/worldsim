# Scenario 45: The supply chain

**Status:** ready  
**Last verified:** 2026-12-23 (RelWithDebInfo), steps 1 to 12 in one world and 13 to 16 in another, by injected mouse and keys, dev verbs for the setup, `/api/state`, and the log

Three colonists feed each other without a click: Ann fells trees, Bob stocks the box, and Cid makes chairs, then builds, out of it. See [Work priorities](../../design/game-systems/colonists/work-priorities.md).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. Pause (`/api/dev/time?speed=0`). With `/api/dev/spawn?n=1&scatter=0`, a `def=StorageBox` at -20,-28 and a `def=Workbench` at -24,-28. `/api/dev/colonist?n=1&name=Ann&at=-28,-25`, then `/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=belt&at=-28,-25` for her axe; Cid at -22,-25.5. Teleport Bob to -20,-25. Run at `speed=3`, and fill their needs (`/api/dev/need?need=<name>&value=100`) every few game hours so that nobody stops to sleep. An idle colonist wanders, and Bob fetches only logs he has seen: whenever a tree falls while he is over 12 m from the box, teleport him back to -20,-25.

1. Select the box and press Configure. Pick Wood, set Min 60 and Max 100, and press Add Rule: the rule reads "Source known [OK]". Close it.
2. P opens the work table. Tick Show all work, then P twice, so it opens with every row in view. Set the three as in [scenario 44](44-work-priorities-table.md), steps 4 to 6: Ann without Hauling, Crafting, or Construction; Bob with Stock alone; Cid with Crafting and Workbenches alone. Everyone reads `~` in Food, Crafting, Gathering, and Hauling. Close it.
3. Run. Ann fells a tree, the logs lie at its stump, and she walks to the next with nothing in her pack but her axe.
4. Bob carries the logs to the box, 13 at most a trip.
5. Ann stops once the box and the logs on the ground hold 60 Wood. The box ends at 60 or over, and nobody has work: the table reads "3 idle".
6. Select the bench, open its crafting, and queue 15 Wooden Chairs. Cid takes Wood from the box, two at a time, and the chairs come out as crates round the bench.
7. The box falls under 60. Ann goes for a tree by herself. Bob hauls the logs, and the box is at 60 or over again.
8. Fifteen crates. Bob made none of them, and Ann carried no logs.
9. Orders, Chop, and drag over two trees: Ann fells those two, and Bob hauls their logs, though the box is over its minimum.
10. Set the Wood rule to Min 150 and Max 200, and switch Ann's Gathering off in the table: Fell trees, Materials, and Workbench show the hours done. Two game hours later Fell trees reads "Nobody allowed" in red. Switch it on: she is at a tree at once.
11. Build, Foundation: a rectangle from -17.5,-32 to -15,-29.5. In the table, Cid: Crafting off, Construction on, and Build sites on. He carries 13 Wood from the box to the site and builds the floor.
12. Ann fells the next tree and Bob fills the box again behind the builder.

From nothing, in a fresh launch with nobody holding an axe: the same setup without the `give`, a `def=CraftingArea` at -20,-31.5, and the rule and the roles of steps 1 and 2. Then with `/api/dev/give?where=loose`, 2 `SmallStone` at -18,-31, 1 `Stick` at -18,-30.4, and 1 `PlantFiber` at -18,-31.8.

13. The box's rule reads "Needs a tool [no Axe]".
14. Queue 1 Primitive Axe at the crafting area and 15 Wooden Chairs at the bench. Cid carries the four things in and makes the axe, which ends on the ground beside the crafting area.
15. Teleport Ann to -28,-25. She fetches the axe untold and fells a tree with it.
16. Cid starts on the chairs with the first logs. Bob fills the box, and Cid draws on it.
