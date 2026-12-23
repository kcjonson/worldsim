# Scenario 50: Inventory tab

**Status:** ready  
**Last verified:** 2026-12-23 (RelWithDebInfo), every step by injected input, once at 100% and once with the interface at 120% throughout (step 9 there goes to 100%), the look read from screenshots

A colonist's details list what they carry and, past a divider, what they own and keep elsewhere ([Inventory tab](../../design/game-systems/colonists/equipment.md#inventory-tab)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). `/api/dev/time?speed=0`. X,Y is dry open ground beside the first colonist, Bob. A colonist's details are the eye button in the panel that opens when they're selected. `/api/ui/lint` counts 0 on the tab after every step. An injected scroll needs a `move` to the same point first.

1. `/api/dev/colonist?at=<X+4>,Y&n=1&name=Ana`, `/api/dev/wear?colonist=<Ana>&outfit=Settler`, and open Ana's details: nine tabs on one line, Equipped and Inventory side by side. Inventory: both hands "Empty", "Belt" 0 of 2, "Pack" 0 of 10, "0.0 of" what she can carry, and "Owned, kept elsewhere" 0 with nothing under it.
2. `/api/dev/give?material=Wood&n=4&where=colonist&slot=hands&at=<Ana>`: one "Both hands" box, "Wood x4", and the weight goes up.
3. `/api/dev/colonist?at=<X+8>,Y&n=1&name=Nell`, `/api/dev/wear?colonist=<Nell>&outfit=Traveller`, and `/api/dev/give?where=colonist&at=<Nell>` with `material=AxePrimitive&n=1&slot=hands&madeOf=Stick`, the same with `madeOf=SmallStone`, `material=AxePrimitive&n=2&slot=belt`, `material=Berry&n=12&slot=pack`, and `material=Stick&n=8&slot=pack`. On her Inventory tab: "Primitive Axe, Small Stone" in the left hand and "Primitive Axe, Stick" in the right, two rows under Belt with 2 of 2, "Backpack, Canvas" under Back with 2 of 10, and the berries and the sticks each with their amount and weight. Carry on the Gear tab of her panel has the same weight.
4. Spawn two Storage Boxes and two Shelves (`/api/dev/spawn?def=StorageBox&at=...`), and give the first box to Nell (`/api/dev/owner?thing=<box>&colonist=<Nell>`). Put 40 shirts in each box (`/api/dev/give?material=Shirt&n=40&where=storage&madeOf=RustLinen&at=...`), 10 axes on each shelf, and 200 axes on the ground (`where=loose`, 20 at a time and 3 m apart). Give every item with no owner in `/api/state?what=items` to Nell. The total is the items of hers that aren't on her, and 1 for the box; "Nell's Storage Box" is first, "On the ground" last, and the two shelves are a place each. What she carries is hers now, and nothing on her tabs has "(Nell's)" after it. The dialog is as tall as it was.
5. Scroll the list to its end, with the pointer to the right of the names: it goes past every place to the last thing, with no gaps, and the left side stays. Scroll back until the second Storage Box's heading is the top line, and `/api/dev/stow` one of its shirts into Nell's: the lines in view stay where they were.
6. Press a place's heading: its things go and its count stays. Down and Enter close the next one. Look at the Memory tab and come back: both are still closed. Press both, the lower one first so the other's things don't push it out of view: they open.
7. With the tab open, `/api/dev/stow?item=<a shirt of hers>&in=<the other box>`: within a second one count is lower and the other higher, and the total is the same. `/api/dev/stow?item=<it>&in=<Nell>`: it is a row under her pack and the total is 1 lower.
8. `/api/dev/owner?thing=<another shirt in a box>&colonist=<Bob>`: her total is 1 lower at once. In Bob's details it is under that box's name.
9. Menu, Settings, Interface size 120%, and open Nell's details: nine tabs on one line, both sides and the weight inside the dialog. Set it back to 100%.
