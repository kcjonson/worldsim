# Scenario 46: Items that are their own thing

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet (RelWithDebInfo): steps 1 to 7, 9, 10, and 12; 8 and 11 need a hunt and were not run. 2026-12-22 (RelWithDebInfo): what each step checks, but over one longer session and not in this order; piles were selected by the dev verb, not by a click. Again on 2026-12-23: steps 1 to 3, step 9, and in a new game steps 1, 2, 4 to 7, and 12 (owners changed by the dev verb). Steps 4 and 12 were changed on 2026-12-26 and not run since. 2027-01-01 (RelWithDebInfo), step 13

An axe or a carcass is one thing with its own id, material, and owner, and keeps them wherever it goes ([Items that are their own thing](../../technical/physical-stack-inventory.md#items-that-are-their-own-thing)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. Pause. X,Y is dry open ground beside the first colonist, Bob. After every step read `/api/state?what=items`: each item has the id, material, and owner it had, exactly one place, and `faults` is empty. Set needs to 95 (`/api/dev/need`) before each wait, so they work rather than eat.

1. `/api/dev/colonist?at=X,Y&n=1&name=Ada`. `/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=hands&at=<Bob>&madeOf=Stick`, and again with `madeOf=SmallStone`: two items, the stick axe in Bob's right hand and the stone one in his left.
2. `/api/dev/owner?thing=<stick axe>&colonist=<Bob>` and `/api/dev/owner?thing=<stone axe>&colonist=<Ada>`. Run a second (`time?speed=1`, then `speed=0`): the stone axe is Ada's now, so Bob puts it down: a pile at his feet, still hers. Select Bob and open Gear: "L: --  R: Primitive Axe, Stick", with no owner named, since the axe is his own.
3. `/api/dev/spawn?def=StorageBox&at=<X+6>,Y`, and `/api/dev/give?material=Wood&n=20&where=loose&at=X,<Y+6>`. `time?speed=2`: when Bob goes for the wood he hangs his axe on his belt to take it in both arms. If Ada takes it all, give more. His Gear tab has "Primitive Axe, Stick" under "Belt:", and the stone axe is still in its pile.
4. Pause. `/api/dev/give?material=AxePrimitive&n=1&where=loose&at=<X+2>,<Y+2>&madeOf=Stick`, and `/api/dev/owner?thing=<pile>&colonist=<Ada>`. Click the pile: "Primitive Axe, Stick", "Quantity: 1", and Ada in the "Owner:" menu. Pick Shared there. `/api/dev/kill?colonist=<the stone axe's pile>`, or it would be hauled to the shelves below as well.
5. `/api/dev/spawn?def=Shelf&at=<X-6>,Y`, `/api/dev/storage?at=<X-6>,Y&item=AxePrimitive&min=1&max=1`, then `time?speed=1`: pile, pack, storage container.
6. Pause. `/api/dev/spawn?def=Shelf&at=<X-6>,<Y+6>`, `/api/dev/storage?at=<X-6>,<Y+6>&item=AxePrimitive&priority=Critical&min=1&max=1`, and `/api/dev/storage?at=<X-6>,Y&item=AxePrimitive&priority=Low&min=0&max=1`. `time?speed=1`: the axe goes from the first shelf to a pack to the second.
7. Pause. `/api/dev/spawn?def=Shelf&at=<X-6>,<Y-6>`, `/api/dev/storage?at=<X-6>,<Y-6>&item=AxePrimitive&priority=Critical&min=1&max=1`, and the second shelf's rule set to `priority=Low&min=0&max=1`. `time?speed=1`, and pause while the axe is in a pack. `/api/dev/kill?colonist=<id>` for all three shelves, then `time?speed=1`: it is set down as a pile.
8. `/api/dev/spawn?def=RedDeer&at=X,<Y-4>&n=1&scatter=0`, select it, and press Hunt: a carcass appears in a pile, goes to both hands (one place, not two), then to the storage box.
9. `/api/dev/give?material=AxePrimitive&n=2&where=colonist&at=<Ada>`: each axe in her pack is a row of its own in the panel's Gear tab and on the personnel file's Inventory tab.
10. `/api/dev/spawn?def=CraftingArea&at=X,<Y+8>`. `/api/dev/give?material=SmallStone&n=6&where=storage&at=<X+6>,Y`, and the same with `Stick&n=6` and `PlantFiber&n=6`. `/api/dev/craft?recipe=Recipe_AxePrimitive&n=3&at=X,<Y+8>`. At `time?speed=3` for two days, each axe made is a new item, shared and of no one material.
11. `/api/dev/kill?colonist=<carcass>` is a 400 that names the storage box. `/api/dev/kill?colonist=<storage box>`: the carcass is gone from the list.
12. Pause. `/api/dev/give?material=AxePrimitive&n=1&where=loose&at=<X+2>,<Y-2>`, and `/api/dev/owner?thing=<pile>&colonist=<Ada>`. `/api/dev/kill?colonist=<Ada>`: what she carried is gone, and the axe she owned has no owner.
13. `/api/dev/colonist?at=X,Y&n=1&name=Cy`, and `/api/dev/package?def=Chair&at=<X+2>,Y&target=<X-12>,<Y+2>`. `time?speed=1`, and pause while one of them carries the crate. `/api/dev/kill?colonist=<its carrier>`: the crate is on the ground by where they stood and can be clicked. `time?speed=1`: the other lifts it and sets the chair up at its spot.
