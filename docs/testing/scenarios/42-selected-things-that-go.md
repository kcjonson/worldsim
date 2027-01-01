# Scenario 42: Selected things that go

**Status:** ready  
**Last verified:** 2026-12-25, on the round planet, steps 1 to 16. 2026-12-27 (Debug), steps 9, 10, and 14

A selection ends when its thing is gone, whatever took it: the panel closes, the outline goes, and the next Escape opens the pause menu rather than clearing a selection nobody can see. A thing that turned into another stays selected: a crate that is installed, a blueprint that is built, an extension that merges into its foundation. The crafting and storage dialogs close by the same rule.

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. X,Y is a spot near the colonist with 8 m by 6 m of open ground right and down of it (`/api/dev/ground?pts=...` reads `buildableNow` true). Set his needs to 100 (`/api/dev/need`) before each wait, so he works rather than eats.

1. `/api/dev/give?material=AxePrimitive&n=1&where=colonist`. Click a tree near him and press Chop, and leave it selected at `/api/dev/time?speed=3`: when the tree falls, its panel closes.
2. Click the wood it left: the panel reads Wood and a quantity. `/api/dev/spawn?def=StorageBox&at=<X+9>,<Y>`: the quantity drops as he hauls, and the panel closes with the last of it.
3. Pause (`time?speed=0`). `/api/dev/foundation?pts=X,Y;X+6,Y;X+6,Y+5;X,Y+5&material=Wood&built=1`, then `/api/dev/walls?pts=X+3,Y+0.1;X+3,Y+4.9&material=Wood&thickness=Standard&built=1&close=0`, then `/api/dev/opening?type=Door&seg=<the wall's id>&t=0.5&thickness=Regular&built=1`: a floor with a wall across it and a door in the wall. Run a second (`time?speed=1`, then `speed=0`).
4. Click the door and press Demolish: the panel closes. Click the door again: its panel is back, with `Open and close` picked of its three choices and `Door: Closed`.
5. `time?speed=3`: once he has taken the door down, the panel closes.
6. The same with the wall (Demolish segment), then the floor (Demolish foundation).
7. `/api/dev/foundation?pts=X,Y;X+3,Y;X+3,Y+2;X,Y+2&material=Wood&built=0`, click it, then `/api/dev/complete?id=<its entity>`: its panel stays, and Demolish foundation takes Cancel's place.
8. Extend it: `/api/dev/foundation-modify?id=<its id>&pts=X+3,Y;X+5,Y;X+5,Y+2;X+3,Y+2`, click the extension (its panel reads "Extends"), and `/api/dev/complete?id=<the extension's entity>`: the panel turns to the foundation it merged into, its area 10 m².
9. `/api/dev/kill?colonist=<id>` for the storage box of step 2, so he has nothing to haul. `/api/dev/package?def=StorageBox&at=<X+5>,<Y+4>&target=<X+2>,<Y+4>`, and click the crate: the panel reads "Packaged (waiting to be installed)". Let time run: once he has set it up, the same panel has a bar reading "Empty" and "0 / 50 slots", with Configure and Move.
10. `/api/dev/kill?colonist=<the box's id>`: the panel closes. Escape: the pause menu opens. Escape closes it.
11. Steps 9 and 10 with `def=CraftingArea`: set up, the panel reads "Crafting Area", "Status: Idle", Open Crafting Menu, and Move.
12. Before the kill, queue a Primitive Axe from that menu: the panel reads "Crafting: Primitive Axe (0/1)" and "Primitive Axe x1" under Work Orders, in the names the dialog uses.
13. Set up another Crafting Area, open its menu, and kill it with the dialog open: the dialog and the panel close together, and the next Escape opens the pause menu.
14. The same with a Storage Box: Configure, type 7 in Wood's Minimum, open its Priority menu, and kill the box: the menu, the dialog, and the panel all close, and the next Escape opens the pause menu.
15. Pause, `/api/dev/spawn?def=RedDeer&at=<X+4>,<Y+4>&n=1&scatter=0`, click the deer, and kill it (`kill?colonist=<its id>`): the panel closes.
16. `/api/dev/reveal?on=1`, move the camera 1.5 km off (`/api/control?action=camera&x=1500&y=-600&zoom=6`), and click a tree there. Move the camera back to the colonist: that ground unloads and the panel closes.
