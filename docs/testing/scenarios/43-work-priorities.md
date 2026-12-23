# Scenario 43: Work priorities

**Status:** ready  
**Last verified:** 2026-12-23 (RelWithDebInfo), by dev verbs and `/api/state`: steps 1 to 11, then 12 to 18 as they read now

The player turns a kind of work off for a colonist, or ranks it 1 to 9, and he follows it. The dev verb `work-priority` sets it here, and `what=work-rows` reads how each row is doing; the table a player sets it in is [scenario 44](./44-work-priorities-table.md).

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

What each row has open, on a fresh launch. Stop the time to read `what=work-rows`, and let it run between.

12. Two more colonists (`/api/dev/colonist?at=-20,-28&name=Ann`, `at=-13,-27&name=Cid`), a StorageBox at -16,-28 with `item=Wood&min=20&max=40`, 8 loose Wood at -24,-34, a Workbench at -46,-28 with `/api/dev/craft?recipe=Chair&n=5&at=-46,-28`, and `hauling` and `gathering` forbidden for Cid. Run five game minutes: `supply_workbench`, `stock_materials`, and `woodworking` each have one open, `hauling` is their sum of two, and its `allowed` is 2.
13. As they work, `hoursDone` grows in the row of the one working and every row above it, and his `lastDone` has it. The bench takes the box's Wood to the last, though it is under its minimum, and `woodworking` is never `missing` any while the box holds some. Two hours on with nobody holding an axe `fell_trees` is stalled `missing` an `Axe`, and two hours after the fourth chair took the last Wood `woodworking` is `missing` `Wood`.
14. Everyone with no work to do wanders: his card says "Wandering", his `idle` is true, `noWork` says why, and the table's `idle` counts him. Select Bob and click Draft: his card says "Idle", his `idle` is false, `noWork` is `under_control`, and the table's `idle` is one fewer. Click Draft again.
15. `/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=belt&at=<Bob's spot>`: he goes to fell a tree, and `fell_trees` is no longer stalled.
16. `colonist=everyone&row=fell_trees&set=forbid`, then `/api/dev/mark?kind=chop&box=-150,-150;150,150`: `fell_trees` has as many open as `what=marks` has `ready`, and one more each for the bench and the box, with none allowed. Two hours on it is stalled `nobody_allowed`.

On another fresh launch, set up as in step 12, with 10 Wood in the box and no crafts ordered.

17. Give the box `min=40&max=40`, set `gathering` back to `inherit` for Cid, whose `hauling` stays forbidden, and give him an axe. While he brings his Wood in ("Delivering Wood"), `fell_trees` has one open and what he holds opens nothing under `hauling`; only Wood left lying by the stump does, while the box has room for it.
18. Give the box `min=0&max=200` and wait until all the Wood is in. Teleport Bob and Ann to the bench and Cid to 30,10, and give 10 loose Wood at 31,11. Three hours on, `stock_materials` is stalled `unseen`. Teleport Bob to 29,10: it turns `unreachable`, as the box is further than he will walk for work.
