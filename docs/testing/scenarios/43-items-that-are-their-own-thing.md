# Scenario 43: Items that are their own thing

**Status:** ready  
**Last verified:** 2026-12-22 (RelWithDebInfo): what each step checks, but over one longer session and not in this order; piles were selected by the dev verb, not by a click

An axe or a carcass is one thing with its own id, material, and owner, and keeps them wherever it goes ([Items that are their own thing](../../technical/physical-stack-inventory.md#items-that-are-their-own-thing)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. Pause. X,Y is dry open ground beside the first colonist. After every step read `/api/state?what=items`: each item has the id, material, and owner it had, exactly one place, and `faults` is empty. Set needs to 95 (`/api/dev/need`) before each wait, so they work rather than eat.

1. `/api/dev/colonist?at=X,Y&n=1&name=Ada`. `/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=hands&at=<the first colonist>&madeOf=Stick`, and again with `madeOf=SmallStone`: two items, one in each hand.
2. `/api/dev/owner?thing=<item>&colonist=<id>` gives one axe to each colonist. Select the first one and open Gear: "L: Primitive Axe, Small Stone (Ada's)", and the other in the right hand with its own material and owner.
3. `/api/dev/spawn?def=StorageBox&at=<X+6>,Y`, and `/api/dev/give?material=Wood&n=20&where=loose&at=X,<Y+6>`. `time?speed=2`: whoever holds the axes hangs both on the belt to take a load in both arms.
4. Pause. `/api/dev/give?material=AxePrimitive&n=1&where=loose&at=<X+2>,<Y+2>&madeOf=Stick`, and `owner` with the pile's id. Click the pile: "Quantity: 1", "Made of: Stick", "Owner: Ada".
5. `/api/dev/spawn?def=Shelf&at=<X-6>,Y`, `/api/dev/storage?at=<X-6>,Y&item=AxePrimitive&min=1&max=1`, then `time?speed=1`: pile, pack, storage container.
6. A second shelf with `priority=Critical&min=1&max=1`, and the first one's rule set to `priority=Low&min=0&max=1`: storage container, pack, storage container.
7. A third shelf with `priority=Critical&min=1&max=1`, the others at Low. While the axe is in the pack, `/api/dev/kill?colonist=<id>` for the two empty shelves: it is set down as a pile.
8. `/api/dev/spawn?def=RedDeer&at=X,<Y-4>&n=1&scatter=0`, select it, and press Hunt: a carcass appears in a pile, goes to both hands (one place, not two), then to the storage box.
9. `/api/dev/give?material=AxePrimitive&n=2&where=colonist` twice: every axe in the pack is a row of its own in the panel's Gear tab and in the personnel file's.
10. `/api/dev/spawn?def=CraftingArea&at=X,<Y+8>`, give the storage box SmallStone, Stick, and PlantFiber, and `/api/dev/craft?recipe=Recipe_AxePrimitive&n=3`. At `time?speed=3` for two days, each axe made is a new item, shared and of no one material.
11. `/api/dev/kill?colonist=<id>` for the storage box: the carcass in it is gone from the list.
