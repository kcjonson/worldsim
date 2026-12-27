# Scenario 02: Stock a storage container with wood

**Status:** ready  
**Last verified:** 2026-12-25, steps 40 to 48 on the round planet. 2026-12-23, steps 42 to 48; steps 32 to 41 (WOR-1568), the Shelf of step 40 42 m off. 2026-12-14, regression pass over the finished behavior migration (WOR-1406). 2026-12-11, steps 12 to 22, the axe of step 18 dropped 20 m west of the Shelf where east was water. 2026-12-03, steps 15 to 27, with Bob's axe in his hand and no Storage Box placed; steps 18 to 22 were run at speed 3, before step 17. Steps 1 to 14 rely on the 2026-11-02 run; steps 28 to 31 were rewritten 2026-12-05 and are unverified. Steps 49 to 51 (WOR-1854) are unverified.

Verifies that a colonist with an axe chops trees, hauls wood, and stocks a `StorageBox` to a
target quantity via a storage rule.

---

## Preconditions

Colonist has an `AxePrimitive`. Give it to him:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=hands"
```

`slot=hands` seats the axe in hand. The default (`slot=pack`) leaves
it in the backpack: Bob still chops with it, but there's nothing in hand to stow on a fell, so the
belt stays empty.

---

## Setup

Find Bob's position:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=colonists"
# -> colonists[0].x, colonists[0].y  (note as BX, BY)
```

Spawn a `StorageBox` on valid land:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/spawn?def=StorageBox&at=<BX+8>,<BY>&n=1&scatter=0"
```

Note the storage container's position, then add a storage rule targeting 200 Wood:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/storage?at=<BX+8>,<BY>&item=Wood&priority=High&min=200&max=0"
```

`min=200` is how far Bob cuts trees for the storage container. `max=0` sets no limit, so past 200 he stops
cutting but still carries any wood he knows of lying loose (a fell's leftover heap) into the storage container,
until it is full. The verb leaves the storage container's default "all raw materials" rule in place, as the storage
dialog does when a named rule is added.

The natural forest has trees. Optionally spawn a few `Flora_TreeOak` nearby if the nearest
natural trees are far away — but **do not cram many into a small area**, since that can trigger
harvest-tolerance issues (see [known-open caveats](../README.md#known-open-caveats)):

```
# Optional: extra trees, scattered
curl.exe "http://127.0.0.1:<PORT>/api/dev/spawn?def=Flora_TreeOak&at=<BX+15>,<BY>&n=3&scatter=8"
```

Accelerate time:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/time?speed=3"
```

---

## Steps

1. Confirm the storage rule is registered:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=storage"
# -> storages[0].rules has an entry with item == "Wood", min == 200, and the "*" rules a Storage Box starts with, one each for RawMaterial, Food, and Clothing
```

2. Watch Bob chop a tree. After a fell, poll colonist state:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=colonists"
# -> colonists[0].hands should show Wood (armful)
# -> colonists[0].belt should show AxePrimitive (stowed on fell)
# -> colonists[0].cargoKg > 0
```

3. While Bob chops a tree, spawn Ann next to that tree (`/api/dev/colonist?at=<tree x+1>,<tree y>&name=Ann`), give her an axe (`/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=hands&at=<tree x+1>,<tree y>`), and read `what=colonists` a few times while both cut: each one's `task.reason` reads "Cutting ... for Wood", and her `task.workTarget`, the tree she cuts, is never his. `at=` picks the colonist nearest that point, so read the colonist's current position from `what=colonists` just before the call (colonists wander within seconds).

4. Open the Tasks panel while both cut: the "Cut for Wood" row reads "Working - Bob, Ann" (one name while only one of them cuts), and its detail goes on "needs N, M on the way": M appears as soon as a cutter starts toward his tree (a cut counts its expected wood as on the way from the moment he picks it), and N is the storage container's minimum less what it holds less M.

5. Open Ann's details (click her card, then the eye icon in the small left panel) and its TASKS tab: the placeholder "No known work nearby." shows only when the list is empty, never above rows. Known work lists the "Cut for Wood" row (the one her current task, shown under Currently, serves), and each of its rows matches the Tasks panel's row of the same name in status and detail, changing when the panel's does (except Available and Unassigned, which go by distance: from the camera on the panel, from Ann on the tab). It lists no row the panel doesn't (they refresh on separate 0.2 s timers, so a row can show on one a moment before the other; a mismatch that lasts is the failure).

6. Look at the stump after the fell: the remainder is one compact heap of logs lying bare, no crate under it. At speed 3 the heap and the Haul row are gone within seconds, so set speed 1 first (`/api/dev/time?speed=1`) or use a dev-dropped heap (step 9's `give` with `where=loose`).

7. Click the heap: one gold outline goes around the whole heap and the panel shows Wood, `Quantity: N` and `Mass: <N x 2.5> kg`.

8. Keep it selected while Bob hauls: the quantity drops each trip, and the panel closes when the heap is gone.

9. Drop a different item on a wood heap, `/api/dev/give?material=SmallStone&n=5&where=loose&at=<heap x>,<heap y>`: the stones land beside the heap, clear of it, not on top.

10. Spawn a second storage container 1 m from the stocked one (`/api/dev/spawn?def=StorageBox&at=<BX+9>,<BY>&n=1&scatter=0`), give Bob wood in hand (`/api/dev/give?material=Wood&n=10&where=colonist&slot=hands`), then click the new storage container, press its **Move** button, and click a spot a few meters away. When Bob lifts the crated storage container he puts the wood in the stocked storage container (`what=storage` Wood rises by 10) and no heap appears where he picked it up.

11. Poll the storage container inventory as Bob hauls armfuls:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=storage"
# -> storages[0].inventory.Wood climbs with each deposit trip
```

12. Keep Bob's needs up every ~2 real minutes:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Hunger&value=95"
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Thirst&value=95"
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Energy&value=95"
```

13. Poll until storage container reaches or exceeds 200 Wood:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=storage"
# -> storages[0].inventory.Wood >= 200
```

14. Remove the second storage container of step 10 (`/api/dev/kill?colonist=<its id>`, from `what=storage`), which takes any raw material and would draw the sticks. Add a stick rule with a cap to the storage container (`/api/dev/storage?at=<BX+8>,<BY>&item=Stick&min=0&max=5`) and drop 20 sticks 3 m from it (`/api/dev/give?material=Stick&n=20&where=loose&at=<BX+11>,<BY>`): a colonist carries sticks in, `what=storage` shows the storage container's `Stick` reach 5 and stay there, and the heap keeps the other 15. (Sticks, not berries: colonists eat berries out of the storage container and the heap, so those counts drift.) A rule for an axe (`item=AxePrimitive`) answers 400: a Storage Box holds raw materials, food, and clothing.

15. Spawn a Shelf, which holds tools, 4 m from the storage container (`/api/dev/spawn?def=Shelf&at=<BX+8>,<BY+4>&n=1&scatter=0`): `what=storage` lists the Shelf with an empty `inventory`.

16. Name axes on the Shelf (`/api/dev/storage?at=<BX+8>,<BY+4>&item=AxePrimitive&min=1&max=0`): its `rules` in `what=storage` include `AxePrimitive`, min 1.

17. Set normal speed (`/api/dev/time?speed=1`): the call answers ok. At speed 3 the walks of the next steps are over before they can be read.

18. Drop an axe 20 m from the Shelf (`/api/dev/give?material=AxePrimitive&n=1&where=loose&at=<BX+28>,<BY+4>`): the call answers `"added":1` and an axe lies on the ground there.

19. Teleport Bob, his own axe in `hands` or on `belt`, beside it (`/api/dev/teleport?colonist=<BOB_ID>&to=<BX+27>,<BY+4>`): once he has set down what he carries (about 10 s) his task reads "Hauling Primitive Axe to storage" and he picks the axe up.

20. Read `what=storage` once his task is no longer the haul, about 10 s later: the Shelf's `inventory.AxePrimitive` is 1.

21. Read `what=colonists`: Bob carries the one axe he had, in `hands` or on `belt`.

22. Read the log (`curl.exe -m 3 http://127.0.0.1:<PORT>/stream/logs`): it reads "Deposited 1 of 1 x AxePrimitive into storage" and has no `Deposit failed` line.

23. Drop a second axe at the same spot (`/api/dev/give?material=AxePrimitive&n=1&where=loose&at=<BX+28>,<BY+4>`): the call answers `"added":1`.

24. Teleport Bob beside it again (`/api/dev/teleport?colonist=<BOB_ID>&to=<BX+27>,<BY+4>`): his task reads the haul again, and once he has picked the axe up `what=colonists` shows two on him (`inventory.AxePrimitive` 2 with his own in a hand, 1 with it on his belt).

25. While he walks to the Shelf, cap its rule at what it holds (`/api/dev/storage?at=<BX+8>,<BY+4>&item=AxePrimitive&min=1&max=1`): with something else to haul he sets it down where he stands; with nothing else he walks on, the Shelf refuses it (the log reads "Deposited 0 of 1 x AxePrimitive into storage"), and he sets it down there. Either way the log reads "set down 1 x AxePrimitive whose delivery ended" and a loose axe lies at that spot.

26. Read `what=colonists`: Bob carries only the axe he had, in `hands` or on `belt`.

27. Read `what=storage` 10 s later: the Shelf's `inventory.AxePrimitive` is still 1.

28. Raise Bob's Hunger, Thirst, and Energy to 95 as in step 12: each call answers ok.

29. Drop 200 Wood 2 m from Bob, so a colonist knows loose wood (`/api/dev/give?material=Wood&n=200&where=loose&at=<Bob x+2>,<Bob y>`, his position from `what=colonists`): the call answers `"added":200` and log heaps lie there.

30. Open the Tasks panel: within a few seconds the storage container's "Haul Wood" row is listed (short of no minimum, it lists only while a colonist knows loose Wood or carries some toward the storage container).

31. Fill the storage container (`/api/dev/give?material=Wood&n=2000&where=storage&at=<BX+8>,<BY>`): the loose heaps stay, and the row "Haul Wood, Stick, Raw Materials, Food, Clothing" reads "Working - Bob" or "Unassigned - known to Bob" while he knows loose stones there is still room for. With none it leaves the panel.

## Two fellers and one axe

On a fresh launch, no axe on anybody. `<PORT>` as above, needs kept up as in step 12. Pick a clear spot `<SX>,<SY>` about 8 m from Bob for the storage container.

32. Pause. Spawn Ann beside Bob (`/api/dev/colonist?at=<Bob x+2>,<Bob y>&name=Ann`), a `StorageBox` at `<SX>,<SY>` with `/api/dev/storage?at=<SX>,<SY>&item=Wood&min=400&max=0`, and a `Shelf` at `<SX+4>,<SY>` with an axe on it (`/api/dev/give?material=AxePrimitive&n=1&where=storage&at=<SX+4>,<SY>`).
33. Resume at `speed=3`: one of them goes to the Shelf, his task "Cutting ... for Wood" from the first step, takes the axe, fells a tree, and brings the Wood in.
34. Watch five trees fall: `what=colonists` has the axe on the same one all along, and the other never cuts, whatever the first is doing and when he sleeps too.
35. Pause and forbid the one with it `fell_trees` (`/api/dev/work-priority?colonist=<id>&row=fell_trees&set=forbid`). Resume: he keeps the axe and nobody fells, and after two game hours the work table's Fell trees reads "Missing Axe", its hover "Not allowed" for him and "Has no Axe" for the other. Trees near them marked with `/api/dev/mark?kind=chop&box=<x0>,<y0>;<x1>,<y1>` read `needs_tool` in `what=marks`, though he has the axe; forbid the other `fell_trees` too and they read `ready`, as the axe isn't what's wrong. Set hers back to `on`.
36. Put another axe on the Shelf as in step 32: the other takes it and fells. Set the first's `fell_trees` to `on`: both fell, each with his own axe.

## Whose axe a crafted one is

On a fresh launch with no axe.

37. Pause. Spawn Ann and Cid beside Bob. Forbid Cid `gathering` and `construction`, and Ann `crafting`; `kill?colonist=<Bob's id>`. Spawn a `CraftingArea` and a `StorageBox` a few metres off, the box with `item=Wood&min=60&max=0`, and give 2 SmallStone, 1 Stick, and 1 PlantFiber with `where=loose` beside the Crafting Area.
38. Order one axe (`/api/dev/craft?recipe=Recipe_AxePrimitive&n=1&at=<CX>,<CY>`) and resume at `speed=3`: Cid makes it, and it lies on the ground by the Crafting Area with none on him.
39. Ann picks it up, her task "Cutting ... for Wood", and fells. Cid never has it. (`what=colonists` lists what is in a hand under `inventory` too: one axe there and in `hands` is one axe.)

## An axe in his load

On a fresh launch with no axe.

40. Pause. A `Shelf` 60 m from Bob with `/api/dev/storage?at=<Shelf>&item=AxePrimitive&min=1&max=0`, and an axe loose beside him (`/api/dev/give?material=AxePrimitive&n=1&where=loose&at=<x+2>,<y>`). Resume: he picks it up, his task "Hauling" it to the Shelf.
41. On the way, mark a tree he has seen (`/api/dev/mark?kind=chop&at=<x>,<y>`): he turns to the tree with that axe, which never leaves him, fells it, and keeps the axe. The Shelf's rule stays short of one.

## A short container nobody can fill

On a fresh launch with no axe, needs kept up. The rows are the Tasks panel's.

42. Pause. Spawn Ann beside Bob, forbid her `hauling` and him `gathering`, and spawn a `StorageBox` 5 m off. Open the Tasks panel and run two seconds: the box has a row ("Unassigned - known to Bob") only if Bob has seen something loose.
43. Give it `item=Wood&min=60&max=100` and `item=MushroomStew&min=4&max=10` and run two seconds: its row "Haul Wood, Mushroom Stew, Raw Materials, Food, Clothing" reads "Waiting (no known source) - needs 4 Mushroom Stew", dimmed; while Bob still brings in something he had picked up, "Working - Bob; needs 4 Mushroom Stew: no known source". "Cut for Wood" reads "Blocked: needs a tool - Axe; needs 60": there are trees.
44. Teleport Ann 60 m off, drop 64 loose Wood by her (`give?material=Wood&n=64&where=loose&at=...`), and run three seconds: the box's row reads "Working - Bob; needs 60 Wood: nobody allowed has seen it; needs 4 Mushroom Stew: no known source" while Bob brings in something else ("Waiting (nobody allowed has seen it) - needs 60 Wood; needs 4 Mushroom Stew: no known source" when he knows of nothing for it), and the "Cut for Wood" row is gone, as the Wood there is would do. Nothing in the panel says where it is.
45. Forbid Bob `hauling` too: "Waiting (nobody allowed)". Set it back to `on`: as before.
46. Teleport Bob to the Wood: the row reads "Working - Bob; needs 4 Mushroom Stew: no known source", and there is no "Cut for Wood" row. Once the box holds 60 neither row speaks of Wood; the box's is back to the Mushroom Stew, as in step 43.
47. Give the box `item=MushroomStew&min=0&max=10`: its row no longer speaks of Mushroom Stew, and once Bob has brought in the last loose thing he has seen that it takes (Wood, or any other raw material, food, or clothing), it has no row.
48. Set that minimum back to 4 and wall the box in on all four sides, 0.7 m from its middle (`walls?pts=...&host=0&close=1&built=1`), run two seconds: its row reads "Blocked: nowhere to stand - needs 4 Mushroom Stew".

## A category's total

On a fresh launch, paused, with no axe on anybody: a `StorageBox` 5 m off, and `/api/dev/spawn?def=Flora_WoodyBush&at=<BX+3>,<BY+3>&n=8&scatter=3`. The storage container: `item=SmallStone&takes=0`, `item=PlantFiber&takes=0`, and `item=*&category=RawMaterial&min=10&max=12`, then 4 `Wood` in it (`/api/dev/give?material=Wood&n=4&where=storage&at=<BX>,<BY>`).

49. Select the storage container and open Tasks: its panel reads "Raw Materials 4 / 10" under Calling for, one line for them all.
50. Resume: Bob makes six cuts at the bushes, one stick each, and no more once the storage container holds 10 raw materials, 4 Wood and 6 `Stick`. The line under Calling for is gone.
51. Drop 10 `Stick` beside the storage container: he brings in 2, it stays at 12 raw materials in all, and the other 8 sticks stay on the ground.

---

## Expected state

```
# Storage container inventory reaches target
GET /api/state?what=storage
  -> storages[0].inventory.Wood >= 200

# Colonist used axe (stow-on-fell: axe on belt after a chop)
GET /api/state?what=colonists
  -> colonists[0].belt contains "AxePrimitive"  (at some point during the run)
```

---

## Pass / fail

**Pass:** storage container inventory reaches ~200 Wood (verified to 205 in testing) via Bob chopping trees
and hauling armfuls. The axe was stowed to belt after at least one fell.

**Fail:** Bob stops acting; storage container inventory does not increase over several real minutes at speed 3;
an axe that goes from one colonist to another; a crafted axe that stays on a crafter who may not fell; or the axe never appears in `belt` (indicating stow-on-fell is broken — cross-check against the
belt-stow regression in [../regressions.md](../regressions.md)).

---

## Notes

Wood is a two-hand bulk item (stack 40, 2.5 kg). An armful is weight-limited by Bob's strength;
expect several trips to reach 200. Each fell produces a loose ground stack at the stump (one
pile, drawn as 1 to 5 logs by how full it is; a second drop on the same spot tops it up);
subsequent haul trips deplete it before Bob moves to the next tree.

A fell is 3 game hours for an untrained feller (durability 1800 at 10 work a game minute), 18 real
seconds at speed 3. 200 Wood is about ten trees, so 30 game hours of cutting before the walks and
hauls: expect several real minutes at speed 3 and a game day or more on the clock.
