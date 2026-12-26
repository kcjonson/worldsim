# Scenario 43: Work priorities

**Status:** ready  
**Last verified:** 2026-12-25, steps 1 to 34, on the round planet (RelWithDebInfo), by dev verbs and `/api/state`, Recreation (steps 28 to 34) partly set by clicks in the table  

The player turns a kind of work off for a colonist, or ranks it 1 to 9, and he follows it. The dev verb `work-priority` sets it here but for Recreation, which is set by clicks, and `what=work-rows` reads how each row is doing; the table a player sets it in is [scenario 44](./44-work-priorities-table.md).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. Work with the time stopped (`/api/dev/time?speed=0`) and let it run at `speed=3` to watch. Keep everyone's needs up (`/api/dev/need`). `what=colonists` gives each one's id and what he is doing (`task`). The crew lands south of the river and the places below are north of it, so in every fresh launch first teleport Bob across: `/api/dev/teleport?colonist=<bob>&to=-23,-29`.

1. `/api/dev/teleport?colonist=<bob>&to=-16,-31`, `/api/dev/spawn?def=StorageBox&at=-16,-28`, `/api/dev/storage?at=-16,-28&item=Wood&min=0&max=40`, and `/api/dev/give?material=Wood&n=20&where=loose&at=-24,-34`. Let time run: Bob hauls the Wood to the box.
2. While he walks to the pile, `/api/dev/work-priority?colonist=<bob>&row=hauling&set=forbid`: he turns away at once and takes no more Wood.
3. `what=work-priorities`: Bob's `set` is `{"hauling":"forbid"}`, and `stock_materials` in his `rows` is `"forbid"` too. Everyone's `shared` says the same, as he is the only colonist.
4. `set=inherit` on the same row: he goes back to hauling.
5. Forbid it again once he has Wood in his hands: he puts that load in the box, and takes no more.
6. `/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=belt&at=<his spot>`, `/api/dev/storage?at=-16,-28&item=Wood&min=40&max=40`: he goes to cut a tree. Once he is chopping, forbid `fell_trees`: he stops with the tree standing. Put `hauling` back with `set=inherit`, then `/api/dev/storage?at=-16,-28&item=Stick&min=20&max=20`: he goes from bush to bush for Sticks. Once he is cutting one with Sticks from another in his pack, forbid `gather_plants`: he stops at once, carries those Sticks to the box, and cuts no more. Put it back with `set=inherit` and `min=0&max=0`.
7. Put Bob's `fell_trees` back with `set=inherit`, and forbid Bob `hauling`. `/api/dev/work-priority?colonist=everyone&row=crafting&set=forbid`, then `/api/dev/colonist?at=-13,-27&name=Cid`: `what=work-priorities` has Cid's `crafting` at `"forbid"`, as Everyone's was set, and his `hauling` on, though Bob's is off and he was the only one there. Then `/api/dev/give?material=Wood&n=10&where=loose&at=-20,-24` and `/api/dev/storage?at=-16,-28&item=Wood&min=0&max=80`: Cid hauls the loose Wood.
8. `/api/dev/kill` Cid. `/api/dev/spawn?def=Workbench&at=-46,-31`, `/api/dev/craft?recipe=Chair&n=5&at=-46,-31`, for Bob `row=hauling&set=inherit`, `row=crafting&set=on`, and `row=stock&set=forbid`, and mark one tree near the box (`/api/dev/mark?kind=chop&at=x,y`). Teleport Bob beside that tree and let time run: he chops it. Mark another, and set `supply` to 1 and `fell_trees` to 9 before teleporting him beside it: he leaves the tree and goes to work on the chairs. (A teleport ends what he was doing; he chooses as he lands, so set the rows before it.)
9. `row=stock&set=inherit`, then `/api/dev/package?def=StorageBox&at=-20,-24&target=-12,-22`. Forbid `construction` while he carries the crate: he still sets it up.
10. `set=0`, `row=nothing`, and `colonist=999` each answer 400 and change nothing.
11. Set `construction`, `fell_trees` and `gather_plants` back with `set=inherit`. With Wood in the first box, no Sticks, and the second box empty: `/api/dev/storage?at=-12,-22&item=Wood&min=5&max=5` and `/api/dev/storage?at=-16,-28&item=Stick&min=3&max=3`. With `hauling` at 1 and `gathering` at 9 he brings the Wood across first, then goes to a bush. Swap the numbers, then raise the Stick minimum and maximum to 5 and the Wood's to 10: he goes to the bush first.

## What each row has open

On a fresh launch. Stop the time to read `what=work-rows`, and let it run between.

12. Two more colonists (`/api/dev/colonist?at=-20,-28&name=Ann`, `at=-13,-27&name=Cid`), a StorageBox at -16,-28 with `item=Wood&min=20&max=40`, 8 loose Wood at -24,-34, a Workbench at -46,-31 with `/api/dev/craft?recipe=Chair&n=5&at=-46,-31`, and `hauling` and `gathering` forbidden for Cid. Run five game minutes: `supply_workbench`, `stock_materials`, and `woodworking` each have one open, `hauling` is their sum of two, and its `allowed` is 2.
13. As they work, `hoursDone` grows in the row of the one working and every row above it, and his `lastDone` has it. The bench takes the box's Wood to the last, though it is under its minimum, and `woodworking` is never `missing` any while the box holds some. Two hours on with no axe anywhere `fell_trees` is stalled `missing` an `Axe`, and two hours after the fourth chair took the last Wood `woodworking` is `missing` `Wood`.
14. Everyone with no work to do wanders: his card says "Wandering", his `idle` is true, `noWork` says why, and the table's `idle` counts him. Select Bob and click Draft: his card says "Idle", his `idle` is false, `noWork` is `under_control`, and the table's `idle` is one fewer. Click Release.
15. `/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=belt&at=<Bob's spot>`: he goes to fell a tree, and `fell_trees` is no longer stalled.
16. `colonist=everyone&row=fell_trees&set=forbid`, then `/api/dev/mark?kind=chop&box=-150,-150;150,150`: `fell_trees` has as many open as `what=marks` has `ready`, and one more each for the bench and the box, with none allowed. Two hours on it is stalled `nobody_allowed`.

On another fresh launch, set up as in step 12, with 10 Wood in the box and no crafts ordered.

17. Give the box `min=40&max=40`, set `gathering` back to `inherit` for Cid, whose `hauling` stays forbidden, and give him an axe. He leaves all the Wood he cuts at the stump and holds none. `fell_trees` has one open while the box is short by more than what lies about, then none. `stock_materials` has one for what lies there while the box has room, and Ann or Bob carries it in.
18. Give the box `min=0&max=200` and wait until all the Wood is in. Teleport Bob and Ann to the bench and Cid to -16,-2150, and give 10 loose Wood at -15,-2149. Three hours on, `stock_materials` is stalled `unseen`. Teleport Bob to -17,-2150: it turns `unreachable`, as the box is further than he will walk for work.

## A chopper, a hauler, and a crafter

A fresh launch, time stopped. Everyone's needs kept up. Idle, they stroll about where they have been, near enough to see the goods they fetch.

19. Beside Bob, `colonist?at=-30,-27&name=Ann` and `colonist?at=-20,-26&name=Cid`, a `StorageBox` at -16,-28, a `Workbench` at -20,-30, and an axe on Ann's belt. `storage?at=-16,-28&item=Wood&min=60&max=100`. Let time run: Ann goes to cut a tree.
20. While she chops, forbid Ann `hauling`, `crafting`, and `construction`; Bob `food`, `gathering`, `crafting`, `construction`, and `supply`; Cid `food`, `gathering`, `construction`, and `hauling`, then set his `supply_workbenches` on. Ann chops on without starting again.
21. The tree falls and all its Wood lies at the stump. Ann goes to the next tree with nothing in her hands; Bob carries the Wood to the box.
22. Ann stops when the box and the ground together hold 60, no more than one tree over. The box fills; she never holds Wood.
23. Queue 10 Chairs. Cid takes the Wood from the box beside him, though it holds no more than its minimum, and makes them all without waiting for a tree, from each Chair straight to the next one's Wood, also with his Recreation at 45. Ann goes back to cutting only once the box is short, and stops as in step 22.
24. Mark two trees: Ann fells both before anything else, each mark goes as its tree falls, and Bob hauls the Wood.
25. Forbid Cid `crafting`, set his `construction` and `supply_build_sites` on, and draw a small foundation on ground with nothing to clear: he carries its Wood from the box in one trip and builds it.
26. Set Ann's `hauling` on, the box's maximum to 400, and mark three trees. She sets an armful down before each next tree and fells it empty-handed. After the last she carries Wood to the box.
27. Forbid Ann `hauling` and `food`, and give her 400 Berry (`where=colonist&slot=pack`), more than she can carry. `storage?at=-16,-28&item=Stick&min=8&max=20`: she cuts a bush, each cut lies beside it as it lands, and Bob carries the Sticks in. She stops at 8, with only the Berry in her pack all along.

## Recreation

A fresh launch with `colonist?at=-30,-27&name=Ann` and `colonist?at=-20,-26&name=Cid`, time stopped. The table is set by clicks here. Everyone's other needs kept at 100 but where a step says; `need=recreation` sets theirs.

28. Press P. Click Cid's Recreation: a cross. Press Detailed, click Ann's Recreation, then 1. Bob's stays at 5. Close the table.
29. Everyone's Recreation at 63, and let time run: they gather food, then wander. As it falls past 62 Ann goes to enjoy nature, and the other two wander on. Two game hours later she stops, about 9 higher, and wanders.
30. Everyone's at 29: Bob goes too, and Cid doesn't. Cid's at 0: he wanders on, his `idle` in `what=work-rows` true.
31. In the table, set Cid's Recreation to 5: he goes at once. Once he is at it, a cross again: he sees it through, about two game hours, and doesn't go again.
32. Set Bob's to 9 while he is at it: he goes on. Teleport him with his Recreation at 25: he wanders. At 19 he goes.
33. Ann's Recreation at 50 and Energy at 25, and teleport her: she sleeps the whole eight hours, and goes to enjoy nature once she wakes.
34. Bob and Cid forbidden `crafting` and `hauling`. A `Workbench` at -32,-30, 20 loose Wood at -28,-24, and three Chairs ordered, Ann (hers still at 1) beside it with her Recreation at 62.4: she passes 62 on the way and leaves no chair half made. Between two chairs she goes straight for the next one's Wood and never sets off elsewhere. With all three made she goes and stays.
