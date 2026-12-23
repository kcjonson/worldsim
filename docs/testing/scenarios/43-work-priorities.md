# Scenario 43: Work priorities

**Status:** ready  
**Last verified:** 2026-12-23 (RelWithDebInfo): every step, by dev verbs and `/api/state`; steps 1 to 11 on an earlier build

The player turns a kind of work off for a colonist, or ranks it 1 to 9, and he follows it. There is no screen for it yet; the dev verb `work-priority` sets what the table will.

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. Work with the time stopped (`/api/dev/time?speed=0`) and let it run at `speed=3` to watch. Keep everyone's needs up (`/api/dev/need`). `what=colonists` gives each one's id and what he is doing (`task`).

1. `/api/dev/teleport?colonist=<bob>&to=-16,-31`, `/api/dev/spawn?def=StorageBox&at=-16,-28`, `/api/dev/storage?at=-16,-28&item=Wood&min=0&max=40`, and `/api/dev/give?material=Wood&n=20&where=loose&at=-24,-34`. Let time run: Bob hauls the Wood to the box.
2. While he walks to the pile, `/api/dev/work-priority?colonist=<bob>&row=hauling&set=forbid`: he turns away at once and takes no more Wood.
3. `what=work-priorities`: Bob's `set` is `{"hauling":"forbid"}`, and `stock_materials` in his `rows` is `"forbid"` too. Everyone's `shared` says the same, as he is the only colonist.
4. `set=inherit` on the same row: he goes back to hauling.
5. Forbid it again once he has Wood in his hands: he puts that load in the box, and takes no more.
6. `/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=belt&at=<his spot>`, `/api/dev/storage?at=-16,-28&item=Wood&min=40&max=40`: he goes to cut a tree. Once he is chopping, forbid `fell_trees`: he stops with the tree standing. Then `/api/dev/storage?at=-16,-28&item=Stick&min=20&max=20`: he goes from bush to bush for Sticks. Once he is cutting one with Sticks from another in his pack, forbid `gather_plants`: he stops at once, carries those Sticks to the box, and cuts no more. Put it back with `set=inherit` and `min=0&max=0`.
7. `/api/dev/work-priority?colonist=everyone&row=crafting&set=forbid`, then `/api/dev/colonist?at=-13,-27&name=Cid`: `what=work-priorities` has Cid's `crafting` at `"forbid"`, and Cid hauls the loose Wood, as nobody forbade him that.
8. `/api/dev/kill` Cid. `/api/dev/spawn?def=Workbench&at=-46,-28`, `/api/dev/craft?recipe=Chair&n=5&at=-46,-28`, `row=hauling&set=inherit`, `row=crafting&set=on`, `row=stock&set=forbid`, `row=fell_trees&set=on`, and mark one tree near the box (`/api/dev/mark?kind=chop&at=x,y`). Teleport Bob beside that tree and let time run: he chops it. Set `supply` to 1 and `fell_trees` to 9 first and teleport him there again: he leaves the tree and goes to work on the chairs. (A teleport ends what he was doing; he chooses as he lands, so set the rows before it.)
9. `row=stock&set=inherit`, then `/api/dev/package?def=StorageBox&at=-20,-24&target=-12,-22`. Forbid `construction` while he carries the crate: he still sets it up.
10. `set=0`, `row=nothing`, and `colonist=999` each answer 400 and change nothing.
11. Set `construction`, `fell_trees` and `gather_plants` back with `set=inherit`. With Wood in the first box, no Sticks, and the second box empty: `/api/dev/storage?at=-12,-22&item=Wood&min=5&max=5` and `/api/dev/storage?at=-16,-28&item=Stick&min=3&max=3`. With `hauling` at 1 and `gathering` at 9 he brings the Wood across first, then goes to a bush. Raise both minimums and maximums (10 and 5) and swap the numbers: he goes to the bush first.

## A chopper, a hauler, and a crafter

A fresh launch, time stopped. Everyone's needs kept up. Keep Bob and Cid near the base while they idle (`teleport`): they fetch only goods they have seen.

12. Beside Bob, `colonist?at=-30,-27&name=Ann` and `colonist?at=-20,-26&name=Cid`, a `StorageBox` at -16,-28, a `Workbench` at -20,-30, and an axe on Ann's belt. `storage?at=-16,-28&item=Wood&min=60&max=100`. Let time run: Ann goes to cut a tree.
13. While she chops, forbid Ann `hauling`, `crafting`, and `construction`; Bob `food`, `gathering`, `crafting`, `construction`, and `supply`; Cid `food`, `gathering`, `construction`, and `hauling`, then set his `supply_workbenches` on. Ann chops on without starting again.
14. The tree falls and all its Wood lies at the stump. Ann goes to the next tree with nothing in her hands; Bob carries the Wood to the box.
15. Ann stops when the box and the ground together hold 60, no more than one tree over. The box fills; she never holds Wood.
16. Queue 10 Chairs. Cid takes the Wood from the box beside him, though it holds no more than its minimum, and makes them all without waiting for a tree. Ann goes back to cutting only once the box is short, and stops as in step 15.
17. Mark two trees: Ann fells both before anything else, each mark goes as its tree falls, and Bob hauls the Wood.
18. Forbid Cid `crafting`, set his `construction` and `supply_build_sites` on, and draw a small foundation on ground with nothing to clear: he carries its Wood from the box in one trip and builds it.
19. Set Ann's `hauling` on, the box's maximum to 400, and mark three trees. She sets an armful down before each next tree and fells it empty-handed. After the last she carries Wood to the box.
20. Forbid Ann `hauling` and `food`, and give her 400 Berry (`where=colonist&slot=pack`), more than she can carry. `storage?at=-16,-28&item=Stick&min=8&max=20`: she cuts a bush, each cut lies beside it as it lands, and Bob carries the Sticks in. She stops at 8, with only the Berry in her pack all along.
