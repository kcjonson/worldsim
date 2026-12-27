# Scenario 33: A Storage Box takes every category it holds

**Status:** ready  
**Last verified:** 2026-12-25, steps 1 to 15 on the round planet. 2026-12-11, steps 1 to 5 and 7 to 9 on a Quick Start game by dev verbs, step 7 read from a screenshot at 100%; step 6 (berries) is unverified; steps 9 to 11 on 2026-12-22; steps 1, 2, 7, and 9 to 14 on 2026-12-23, step 13 with Boots in place of the Shirt; steps 9, 18, and 19 on 2026-12-27 (Debug, at 6aeac7ef0, before owned things counted in shared storage)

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
9. Click the Storage Box, then Configure: the dialog has the box's name, its owner menu, its bar, and two tabs, and is on Configuration. Click Wood in the list: the right column lists one rule, "* All Raw Materials".
10. Type 200 in Min and click Add Rule, then type 800 and click Add Rule again: the right column lists one Wood rule, "Medium, Min: 800, Unlimited", beside "* All Raw Materials", and `what=storage` one `Wood` rule with min 800.
11. Click Add All twice: the right column lists that Wood rule and one "* All Raw Materials".
12. Click "v Raw Materials", then "> Raw Materials": the list closes and opens, and through steps 9 to 12 the dialog stays the size it opened at, with no scrollbar.
13. Clothing is a group below Food with every garment in it, "Shirt" and "Long Coat" among them. Click Shirt, set Priority to High, and click Add Rule: the right column lists a Shirt rule and "* All Clothing".
14. Read Bob's `worn` in `/api/state?what=colonists` and call `/api/dev/stow?item=<his Shirt's id>&in=<the Storage Box's id>`, then `/api/dev/owner?thing=<it>` to share it: Shirt reads 1 in the Configure list, and `what=storage` has it in the box's `inventory`.
15. Escape, with the Storage Box still selected: its panel has a teal bar with the slots in use over it, and under Current, in two columns, each kind of thing in it with how many, the largest count first and Shirt 1 among them. Under Calling for, "Wood" with what the box holds over 800.
16. `/api/dev/give?material=Wood&n=20&where=loose&at=<BX-6>,<BY>` and let time run: while Bob carries it the Wood line ends in "20 on the way", or as many as he took; once he has put it in, Current and the Wood line both have it.
17. `/api/dev/give?material=Wood&n=2000&where=storage&at=<BX+4>,<BY>`: the bar is amber, with "Full" at the left.
18. Click Shirt under Current: the dialog opens on Contents, the Shirt's row in sight with its picture in its own colours, one row an item under Raw Materials, Food, and Clothing, no Owner column, and the bar amber.
19. Click Raw Materials: its rows close, and stay closed as `/api/dev/give?material=Berry&n=1&where=storage&at=<BX+4>,<BY>` comes. Click Configuration, then Contents: the dialog keeps its size, and the rows where they were.
20. Exit the game (`/api/control?action=exit`).

---

## Pass / fail

**Pass:** wood, stone, and berries all go into the Storage Box with no rule added, and a second Add Rule or Add All
replaces the first. The panel shows what is in the box and what it is short of as they change.

**Fail:** Bob wanders with loose wood, stone, or berries in sight and the Storage Box without them; a row names a raw id
or only one category; one item or category has two rules.
