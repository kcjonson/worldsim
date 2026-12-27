# Scenario 51: Colonists change clothes

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet (RelWithDebInfo), steps 1 to 14, read from the state views; the coat on her, the gear by the bed, and the piles looked at. Step 12 was changed on 2026-12-26 and not run since  

Told what to wear, a colonist fetches it and changes between jobs. Packs and armour come off to sleep and go back on in the morning ([dressing](../../design/game-systems/colonists/clothing/dressing.md), [Changing clothes](../../technical/queries-and-chains.md#changing-clothes)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). X,Y is dry open ground beside the first colonist, Bob. A colonist's `worn`, `action`, and `changing` (the steps left) are in `/api/state?what=colonists`; where a garment is, its `owner`, and `putOnFor` are in `/api/state?what=items`. After every step its `faults` is empty.

1. `/api/dev/time?speed=0`. Spawn Ana (`/api/dev/colonist?at=X,Y&n=1&name=Ana`), dress her (`/api/dev/wear?colonist=<Ana>&outfit=Traveller`), and set her needs to 100. Spawn a Storage Box at X+8,Y, and put a coat in it: `/api/dev/give?material=LongCoat&n=1&where=storage&at=<X+8>,Y`. Note the coat's id as COAT; it has no owner.
2. `/api/dev/dress?colonist=<Ana>&wear=<COAT>&for=cold`, then `/api/dev/time?speed=1`: she walks to the box, stands there a moment, and is drawn in the coat. COAT is `worn`, hers, with `putOnFor` `cold`; `changing` is empty.
3. `/api/dev/dress?colonist=<Ana>&off=<COAT>`: she takes it off where she stands. COAT is in her `pack`, still hers, with no `putOnFor`.
4. `/api/dev/wear?colonist=<Ana>&garment=Breastplate`, and give her food: `/api/dev/give?material=Berry&n=12&where=colonist&slot=pack&at=<Ana>`. Spawn a Straw Bed (`/api/dev/spawn?def=StrawBed&at=<X+4>,<Y+3>`). Note the ids of her pack and Breastplate as PACK and PLATE.
5. Set her Energy to 25: she walks to the bed, and her `action` is `lay_gear_by`, then `human/sleep`. She is drawn without the pack and the plate. PACK and PLATE are each drawn on the ground beside the bed, within 1.5 m of its edge and on neither the bed nor each other, still hers; the coat and the berries are held by PACK. Her Inventory tab shows an empty pack, and lists the pack and the plate as hers on the ground and the coat in "Ana's Backpack".
6. Spawn Ben beside her (`/api/dev/colonist?at=<Ana>&n=1&name=Ben`), and let some hours pass at speed 3: PACK and PLATE lie where they did.
7. Set her Energy to 20 again (the hours in step 6 may have rested her) and her Thirst to 5: she gets up as she is, drinks, and, tired still, goes back to bed. PACK and PLATE haven't moved.
8. Let the night run out at speed 3, setting her other needs to 95 now and then (or set her Energy to 100 and wake her with `/api/dev/teleport` to where she lies): she goes to PACK first, then PLATE. Both are `worn`, and the coat and the 12 berries, less what she has eaten, are in her pack.
9. `/api/dev/dress?colonist=<Ana>&wear=<COAT>` and, while her `action` is `put_on_clothes`, set her Thirst to 5: she goes to drink with the change half done, and `changing` still has a step. Once she has drunk she finishes: COAT is on, over PLATE.
10. Set her Energy to 25 and, once she sleeps, her Hunger to 5: she gets up as she is, walks to PACK, takes food from it, eats, and goes back to bed. PACK and PLATE haven't moved, and neither is `worn` in between.
11. A morning: spawn a `CraftingArea` at X+4,Y-4, put 2 `SmallStone`, 1 `Stick`, and 1 `PlantFiber` in the Storage Box, and queue a Primitive Axe (`/api/dev/craft?recipe=Recipe_AxePrimitive&n=1&at=<X+4>,<Y-4>`). While she sleeps set her Hunger to 45, then wake her as in step 8: she puts on PACK and PLATE before anything else, then eats or goes to the craft.
12. Paused, put a `PaddedJacket` in the box as in step 1, and fill her up with `/api/dev/give?n=1&where=colonist&at=<Ana>`: one `AxePrimitive` with `slot=belt`, then `Shoes` with `slot=belt`, `slot=pack`, and `slot=hands`, each until it is refused. (A second axe would be a spare, set down for good: [scenario 47](./47-owners.md), step 25.) Make them all hers (`/api/dev/owner?thing=<id>&colonist=<Ana>`). Tell her to wear the jacket and unpause: she sets one thing down by the box, puts the jacket on, and picks that thing up again. The coat that came off goes in the box, still hers. `changing` ends empty.
13. Send her to bed once more. While she sleeps, `/api/dev/kill?colonist=<Ana>`: PACK and PLATE lie where they did with no owner, and what was in PACK is in piles beside it.
14. Exit the game (`/api/control?action=exit`).
