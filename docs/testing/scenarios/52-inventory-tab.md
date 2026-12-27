# Scenario 52: Inventory tab

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet (RelWithDebInfo), steps 1 to 9, by injected input at 100% and 120%, the look read from screenshots  

A colonist's details list what they carry and, past a divider, what they own and keep elsewhere ([Inventory tab](../../design/game-systems/colonists/equipment.md#inventory-tab)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). `/api/dev/time?speed=0`. X,Y is dry open ground beside the first colonist, Bob. A colonist's details are the eye button in the panel that opens when they're selected. `/api/ui/lint` counts 0 on the tab after every step. An injected scroll needs a `move` to the same point first.

1. `/api/dev/colonist?at=<X+4>,Y&n=1&name=Ana`, `/api/dev/wear?colonist=<Ana>&outfit=Settler`, and open Ana's details: nine tabs on one line, Equipped and Inventory side by side. Inventory: both hands "Empty", "Belt" 0 of 2, "Pack" 0 of 10, "0.0 of" what she can carry, and "Owned, kept elsewhere" 0 with nothing under it.
2. `/api/dev/give?material=Wood&n=4&where=colonist&slot=hands&at=<Ana>`: one "Both hands" box, "Wood x4", and the weight goes up.
3. `/api/dev/colonist?at=<X+8>,Y&n=1&name=Nell`, `/api/dev/wear?colonist=<Nell>&outfit=Traveller`, and `/api/dev/give?where=colonist&at=<Nell>` with `material=AxePrimitive&n=1&slot=hands&madeOf=Stick`, the same with `madeOf=SmallStone`, `material=AxePrimitive&n=2&slot=belt`, `material=Berry&n=12&slot=pack`, and `material=Stick&n=8&slot=pack`. On her Inventory tab: "Primitive Axe, Small Stone" in the left hand and "Primitive Axe, Stick" in the right, two rows under Belt with 2 of 2, "Backpack, Material Two" under Back with 2 of 10, and the berries and the sticks each with their amount and weight. Carry on the Gear tab of her panel has the same weight.
4. Spawn eight Storage Boxes and two Shelves (`/api/dev/spawn?def=StorageBox&at=...`), and give the first box to Nell (`/api/dev/owner?thing=<box>&colonist=<Nell>`). Put 3 shirts of each of the three cloths (MaterialOne, MaterialTwo, ReedCloth) in each box (`/api/dev/give?material=Shirt&n=3&where=storage&madeOf=MaterialOne&at=...`), 10 axes on each shelf, and 12 trousers of each cloth on the ground (`where=loose`, each cloth 3 m from the last). Give every item with no owner in `/api/state?what=items` to Nell. The total is the items of hers that aren't on her, and 1 for the box; "Nell's Storage Box" is first, "On the ground" last, and the two shelves are a place each. Things alike in a place are one row: "Shirt, Material One x3" in a box, "Primitive Axe x10" on a shelf, "Trousers, Material One x12" on the ground, and the box, being one, with no count. A place's count is of its things, 9 for a box. What she carries is hers now, and nothing on her tabs has "(Nell's)" after it. The dialog is as tall as it was.
5. Scroll the list to its end, with the pointer to the right of the names: it goes past every place to the last thing, with no gaps, and the left side stays. Scroll back until the second Storage Box's heading is the top line, and `/api/dev/stow` one of its Material Two shirts into Nell's: two rows' counts change and nothing moves. Stow all three Reed Cloth shirts from Nell's into the second: a row goes from above, and the lines in view stay where they were.
6. Press a place's heading: its things go and its count stays. Down and Enter close the next one. Look at the Memory tab and come back: both are still closed. Press both, the lower one first so the other's things don't push it out of view: they open.
7. With the tab open, `/api/dev/stow?item=<a Material One shirt in her box>&in=<the other box>`: within a second its row there is "x2", one place's count is lower and the other higher, and the total is the same. The next one: no count on the row. The last: no row. `/api/dev/stow?item=<it>&in=<Nell>`: it is a row under her pack and the total is 1 lower.
8. `/api/dev/owner?thing=<another shirt in a box>&colonist=<Bob>`: her total is 1 lower at once. In Bob's details it is under that box's name.
9. Menu, Settings, Interface size 120%, and open Nell's details: nine tabs on one line, both sides and the weight inside the dialog. Set it back to 100%.
