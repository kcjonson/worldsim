# Scenario 55: Colonists choose their clothes

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet (RelWithDebInfo), steps 1 to 12, read from the state views; boots and helmet looked at on screen  

Colonists change for a real stretch of work, for an outfit they are given, and for bed, and otherwise leave their clothes alone ([When they choose](../../technical/outfits.md#when-they-choose)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). X,Y is dry open ground beside the first colonist, Bob. What each colonist has on, what for, and why they last chose are in `/api/state?what=clothing`; `changing` (the steps left) is in `what=colonists`. Set Ana's needs back to 100 between steps. `faults` in `what=items` is empty throughout.

1. `/api/dev/time?speed=0`. Spawn Ana (`/api/dev/colonist?at=X,<Y+1>&n=1&name=Ana`), remove Bob (`/api/dev/kill?colonist=<Bob>`), and dress her (`/api/dev/wear?colonist=<Ana>&outfit=Settler`). Spawn a Storage Box at X+8,Y, and put `Boots`, a `PaddedJacket`, and a `LongCoat` in it (`/api/dev/give?material=Boots&n=1&where=storage&at=<X+8>,Y`). Give her an `AxePrimitive` with `slot=belt`, and 20 `Berry`.
2. Run at speed 2 for a while: with nothing set up she keeps her shirt, trousers, and shoes, and `changing` stays empty.
3. `/api/dev/outfit?name=Felling&slot=Footwear&types=Boots`, then `/api/dev/condition?is=activity&work=fell_trees&outfits=Felling`. Spawn one `Flora_TreeOak` at X-6,Y-4, let her see it, and mark it (`/api/dev/mark?kind=chop&at=<X-6>,<Y-4>`): she fells it in her shoes.
4. Spawn three oaks close together about X-47,Y-2, some 55 m from the box (the river runs just south-west of them), let her see them, and send her back to the box; then mark them: she puts the boots on before she sets off for the first. On screen she has boots on as she chops. They are hers now, on for the condition, and her shoes are still hers, in the box or her pack.
5. The boots stay on until the last oak is down. Then she changes back into her shoes.
6. `/api/dev/outfit?name=Guard&slot=Outerwear&types=PaddedJacket`, then `/api/dev/clothing?colonist=<Ana>&outfit=Guard`: she puts the jacket on, and her `answers` have Outerwear met for `assigned`.
7. `/api/dev/outfit?name=Guard&slot=Head&types=Helmet`: with no helmet about, `answers` says "no Head in the colony" under Head, and she keeps on what she has. Put a `Helmet` in the box (`/api/dev/give?material=Helmet&n=1&where=storage&at=<X+8>,Y`): the reason goes at once, and she fetches it and puts it on. It is on her head on screen.
8. `/api/dev/clothing?colonist=<Ana>&outfit=none`. Spawn Ben, dress him (`outfit=Coat`), and tell Ana to wear his coat (`/api/dev/clothing?colonist=<Ana>&wear=<coat>`): he takes it off, lays it on the ground when she next chooses (about an hour), and she puts it on. It is hers.
9. Remove Ben. Give Ana a `Breastplate` and a `Backpack` (`/api/dev/wear?colonist=<Ana>&garment=Breastplate`), and spawn a `StrawBed` at X+4,Y+3. `/api/dev/outfit?name=Night&slot=Footwear&types=Nothing`, then `/api/dev/condition?is=sleep&outfits=Night`: by day nothing changes.
10. Set her Energy to 25: her shoes come off before she lies down, and the pack, plate, and helmet as they always do.
11. Let the night run out at speed 3, setting her other needs to 95 now and then: the pack, plate, and helmet go back on, then her shoes, and she stays dressed.
12. Exit the game (`/api/control?action=exit`).
