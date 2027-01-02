# Scenario 33: A Storage Box takes every category it holds

**Status:** ready  
**Last verified:** 2027-01-01, steps 1, 2, 9, and 23 (Waste ticked by `/api/dev/storage`). 2026-12-25, steps 1 to 15 on the round planet. 2026-12-11, steps 1 to 5 and 7 to 9 on a Quick Start game by dev verbs, step 7 read from a screenshot at 100%; step 6 (berries) is unverified; steps 9 to 11 on 2026-12-22; steps 1, 2, 7, and 9 to 14 on 2026-12-23, step 13 with Boots in place of the Shirt; steps 9, 18, and 19 on 2026-12-27 (Debug, at 6aeac7ef0, before owned things counted in shared storage). 2026-12-27 (Debug), steps 1 to 23, 9 to 23 numbered anew (17 to 19, 21, and 22 were 14 to 16, 18, and 19). 2027-01-01 (RelWithDebInfo), steps 1 to 22, 21 and 22 in a second box. 2027-01-01 (RelWithDebInfo), steps 1 to 6, 8, and 24, the box 58 m off and the trees 75 m, the axe 63 m from its Shelf at 1x, without the Work table

A Storage Box starts with one rule each for raw materials, food, and clothing, and loose raw materials and food are
hauled to it with no rule added. One step puts a shirt in the box by hand; clothing carried in from the ground is [scenario 48](./48-garments-are-things.md). Spec: [storage-system.md](../../design/features/storage-system.md) (Default Behavior).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on
127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Bob is the only colonist. Read his `id`,
`x`, and `y` from `/api/state?what=colonists` (note as `BOB_ID`, `BX`, `BY`) and check
`/api/dev/ground?pts=<BX+4>,<BY>` reads `buildableNow` true; else pick another open spot near him.

---

## Steps

1. `/api/dev/spawn?def=StorageBox&at=<BX+4>,<BY>&n=1&scatter=0`: the call answers ok and a Storage Box stands there.
2. `/api/state?what=storage`: its `rules` are three, `"*"` for `RawMaterial`, `"*"` for `Food`, and `"*"` for `Clothing`, its `inventory` empty.
3. `/api/dev/need?colonist=<BOB_ID>&need=Hunger&value=95`, and the same for Thirst and Energy: each answers ok.
4. `/api/dev/give?material=Wood&n=3&where=loose&at=<BX+2>,<BY+2>`: the call answers `"added":3` and a small heap of logs lies on the ground there.
5. `/api/dev/give?material=SmallStone&n=5&where=loose&at=<BX+2>,<BY-2>`: the call answers `"added":5` and a few stones lie on the ground there.
6. `/api/dev/give?material=Berry&n=5&where=loose&at=<BX+3>,<BY+3>`: the call answers `"added":5` and berries lie on the ground there.
7. Open the Tasks panel: within a few seconds the Storage Box's row reads "Haul Raw Materials, Food, Clothing".
8. Read `what=storage` after about 30 s: the Storage Box holds `Wood` 3, `SmallStone` 5 or more (Bob may know other loose stones near him), and `Berry` (5 unless Bob ate some), with no rule added.
9. Click the Storage Box, then Configure: the dialog has the box's name, its owner menu, its bar, and two tabs, and is on Configuration, a table with every row ticked, Medium, 0, and "No limit", but for Waste and its Bio Pile at the end, which are not ticked; the tick of the Takes heading shows a dash.
10. Type 200 in Wood's Minimum and press Tab. Click the 200: it is selected; type 50 and press Enter: it reads 50. Press Tab, click the 50, and a second later click right of its digits: a caret, nothing selected; type 0: it shows 500; press Escape: 50. Press Tab, click it, type 800, and press Tab: `what=storage` has one `Wood` rule with min 800, and Wood's count is amber, with a red icon after it unless Bob knows of enough wood.
11. Rest the pointer on that icon: it says "Needs an Axe" or "No known source".
12. Set Raw Materials to High: every row under it reads High. Set Stick to Low, then Raw Materials to Critical: Stick alone stays Low. Set Stick to Critical, then Raw Materials to Medium: Stick goes with the rest.
13. Type 5 in Stick's Maximum and press Escape: it reads "No limit" again and the dialog stays open. Type 5 and Enter, then empty it and press Enter: "No limit".
14. Set Raw Materials to High and untick Stick: its row is dim, with dashes, and the ticks of Raw Materials and of the Takes heading show a dash. Click the tick of Raw Materials three times: Stick is ticked again, then no raw material is, then all are, and Raw Materials reads High.
15. Set Wood to Low, untick it, and tick it: a dim row with dashes, then Low and 800 again. Click the Takes heading until no row is ticked, then once more: all are, Waste too, and Wood reads Low and 800. Untick Waste.
16. Click the name Raw Materials, then its arrow: its rows close and open, and nothing is unticked. Through steps 9 to 16 the dialog stays the size it opened at. Clothing is below Food, with every garment under it, "Shirt" and "Long Coat" among them.
17. Read Bob's `worn` in `/api/state?what=colonists` and call `/api/dev/stow?item=<his Shirt's id>&in=<the Storage Box's id>`, then `/api/dev/owner?thing=<it>` to share it: Shirt and Clothing read 1 in Configuration, and `what=storage` has it in the box's `inventory`.
18. Escape, with the Storage Box still selected: its panel has the owner menu, a teal bar with the slots in use over it, and under Current, in two columns, each kind of thing in it with how many, the largest count first and Shirt 1 among them. Under Calling for, "Wood" with what the box holds over 800.
19. `/api/dev/give?material=Wood&n=20&where=loose&at=<BX-6>,<BY>` and let time run: while Bob carries it the Wood line ends in "20 on the way", or as many as he took; once he has put it in, Current and the Wood line both have it. Configure while he carries it: Wood and Raw Materials have the same number in green after their counts, "+20".
20. `/api/dev/give?material=Wood&n=2000&where=storage&at=<BX+4>,<BY>`: the bar is amber, with "Full" at the left.
21. Click Shirt under Current: the dialog opens on Contents, the Shirt's row in sight with its picture in its own colours, one row an item under Raw Materials, Food, and Clothing, no Owner column, and the bar amber.
22. Each category's Count is the sum of the rows under it, with a dash under Material. Click Raw Materials: its rows close and its count stays, and they stay closed as `/api/dev/give?material=Berry&n=1&where=storage&at=<BX+4>,<BY>` comes. Click Configuration, then Contents: the dialog keeps its size, and the rows where they were.
23. `/api/dev/give?material=Misc_BioPile&n=1&where=loose&at=<BX+2>,<BY>` and let a game hour run: the pile stays where it lies. Empty the box of its Wood (`/api/dev/storage?at=<BX+4>,<BY>&item=*&category=RawMaterial&takes=0`, and let Bob carry some out), or spawn a second Storage Box, and tick Waste on it: a colonist brings the pile in, and `what=storage` has `Misc_BioPile` 1.
24. Spawn a Storage Box 60 m or more from every other, and `/api/dev/give?material=Stick&n=6&where=loose` 55 m from it and from every other, where Bob has been: a game hour later the sticks lie where they were, and the Work table counts nothing waiting for them. Set that box's Stick Minimum to 6: Bob brings all six. Give six more 40 m from it: with no minimum short, he brings those too. Give him an axe and mark two trees more than 50 m from every box: all their wood ends up in one. Set down a Crafting Area 60 m from a Shelf, with what an axe takes beside it, and order a Primitive Axe there: he brings the finished axe to the Shelf (a Storage Box takes no tools).
25. Exit the game (`/api/control?action=exit`).

---

## Pass / fail

**Pass:** wood, stone, and berries all go into the Storage Box with no rule added, and each change in
Configuration takes effect at once. The panel shows what is in the box and what it is short of as they change.

**Fail:** Bob wanders with loose wood, stone, or berries in sight and the Storage Box without them; a row names a raw id
or only one category; one item or category has two rules.
