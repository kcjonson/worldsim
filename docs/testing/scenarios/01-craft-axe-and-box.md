# Scenario 01: Craft axe and storage container

**Status:** ready  
**Last verified:** 2026-11-30, steps 1 to 4, 6, 7, and 11 to 16; 2026-12-22, steps 8 to 10 as rewritten, on a Storage Box packaged by the dev `package` verb and not one crafted in steps 1 to 7; 2026-12-27 (Debug), step 9, on such a box

Verifies the full gather-and-craft loop: a colonist harvests raw materials from nearby world
entities (no freebies) and produces both a `Recipe_AxePrimitive` and a `StorageBox` at a
`CraftingArea`.

---

## Preconditions

Fresh launch. Bob starts with no axe, no inventory. Full launch and environment setup in
[../README.md](../README.md).

---

## Setup

Find Bob's position (needed for placing things near him):

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=colonists"
# -> colonists[0].x, colonists[0].y  (note these as BX, BY)
```

Pick a spot CX,CY a few metres from Bob for the `CraftingArea`, with open ground 4 m south of it
(CX,CY+4) where the storage container will be placed. Check both, and that no tree stands over them; if either
check fails, try another spot (in the forest many are refused):

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/ground?pts=<CX>,<CY>;<CX>,<CY+4>"
# -> both points: valid true, buildableNow true
curl.exe "http://127.0.0.1:<PORT>/api/dev/flora?rect=<CX-2>,<CY-2>,<CX+2>,<CY+6>"
# -> trees 0
curl.exe "http://127.0.0.1:<PORT>/api/dev/spawn?def=CraftingArea&at=<CX>,<CY>&n=1&scatter=0"
```

Spawn harvestable resources near Bob. Keep scatter low so they land on valid land:

```
# Woody bushes -> Sticks (no tool required)
curl.exe "http://127.0.0.1:<PORT>/api/dev/spawn?def=Flora_WoodyBush&at=<BX+3>,<BY+3>&n=4&scatter=2"

# Reeds -> PlantFiber (no tool required)
curl.exe "http://127.0.0.1:<PORT>/api/dev/spawn?def=Flora_Reed&at=<BX-3>,<BY+3>&n=3&scatter=2"

# Small stones (loose items, picked up directly)
curl.exe "http://127.0.0.1:<PORT>/api/dev/spawn?def=SmallStone&at=<BX+2>,<BY-2>&n=4&scatter=1"
```

Queue both recipes at the crafting station (axe first, then storage container):

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/craft?recipe=Recipe_AxePrimitive&n=1&at=<CX>,<CY>"
curl.exe "http://127.0.0.1:<PORT>/api/dev/craft?recipe=StorageBox&n=1&at=<CX>,<CY>"
```

Accelerate time:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/time?speed=3"
```

---

## Steps

1. Confirm both recipes appear in the station job queue immediately after queueing:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=stations"
# -> stations[0].jobs should list Recipe_AxePrimitive and StorageBox
```

2. As Bob harvests, poll the station store to watch it fill to each recipe's BOM:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=stations"
# -> stations[0].store fills toward:
#    Recipe_AxePrimitive BOM: SmallStone=2, Stick=1, PlantFiber=1
#    StorageBox BOM: Stick=8, PlantFiber=3
```

3. Watch for colonist to pick up SmallStone (loose item) and harvest WoodyBush and Reed. The
   station store should fill to the **exact** BOM quantities — no excess. Bob is the one doing
   the work; materials are not given for free.

4. Once the axe is crafted and the storage container's inputs are wanted, poll `what=stations` between trips: at least once `store.Stick` (or `store.PlantFiber`) rises by more than 1 in one jump, because Bob cuts several bushes or reeds before walking to the station; no jump takes it past the BOM (8 Stick, 3 PlantFiber).

5. Keep Bob's needs up every ~2 real minutes:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Hunger&value=95"
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Thirst&value=95"
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<BOB_ID>&need=Energy&value=95"
```

6. Poll the colonist until his action has been the axe's craft and is over (6 game hours, 36 s at speed 3, once its inputs are in). An axe lies on the ground beside the Crafting Area and Bob has none: a crafted tool is nobody's until somebody's work needs it.

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=colonists"
# -> colonists[0]: no AxePrimitive in inventory, hands, or belt
```

7. Poll placement until a `StorageBox` appears with no `useAreas` (a crate, not yet set up): the crafted storage container beside the Crafting Area. Off its patch: the crate's x,y is more than 1 m from CX,CY. A "Crafted" toast says it is crated and needs placing.

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=placement"
# -> items[] has an entry with def=StorageBox and no useAreas
```

8. Keep time running for a few in-game minutes, reading `what=placement` now and then: the StorageBox keeps the same x,y and still has no `useAreas`, so Bob never sets it up. Look at it: you can tell it is a Storage Box, the same chest with its lid and clasp it will be when set up, standing on a low plank pallet with a short post at each corner. Nothing covers it. Zoomed out to the default view it still reads as the chest.
9. Click the crated storage container (its pallet's middle is 0.375 m north of its x,y): one gold outline traces the Storage Box on the pallet, and the panel reads Storage Box, "Packaged (ready to place)", with a Place button and no bar, Current, Calling for, Configure, or Move. A click on a corner of the pallet selects it too; a click on the floor beside the pallet does not.
10. Click Place and click at `<CX>,<CY+4>`: a see-through Storage Box waits there, and Bob carries the crate over and sets it up. Watch the carry: the pallet and chest on the ground are gone the moment he has them, the gold outline goes with them, and there is never a second one but the see-through box, which stays at the spot until he has set it up. The Storage Box on its pallet turns with him, held before his chest, and you can tell it is the Storage Box the whole way. Walking toward you its front faces you with his head and shoulders over it; at a diagonal it shows its front and an end, turned the way he walks; from the side it is ahead of him; and walking away he is drawn over it and it shows past him. A click on the chest in his arms selects Bob. Set up, it stands on its own: a wooden chest under a lid with a clasp, no pallet.
11. Read the ids of the storage container set up at step 10 and of the Crafting Area from `what=placement`, and `kill?colonist=<id>` each (the verb takes any entity id; its toasts read "Storage Box removed" and "Crafting Area removed"): neither is listed any more, so Bob hauls nothing back to the storage container and the next craft can only go to the new patch.
12. Find a point on a creek or river bank as close to the water as a Crafting Area is accepted, about 2 m (`ground?pts=` reads `buildableNow` true and `toWaterM` about 2), KX,KY, and `spawn?def=CraftingArea&at=<KX>,<KY>&n=1&scatter=0`: placed. A 400 naming "Not buildable ground" means move the point a little further from the water and try again.
13. `teleport?colonist=<BOB_ID>&to=<a point 2 m from KX,KY on the side away from the water>`: Bob stands beside the patch and can see it (tasks are discovery-gated).
14. `give?material=Stick&n=8&where=loose&at=<KX>,<KY>` and the same for `PlantFiber` with `n=3`: piles by the patch.
15. `craft?recipe=StorageBox&n=1&at=<KX>,<KY>`: Bob crafts it, and a StorageBox with no `useAreas` appears in `what=placement`.
16. `ground?pts=<its x>,<its y>` reads `inWater` false and `buildableNow` true: the crate is on the bank, not in the water or a ford.

---

## Expected state

```
# Station jobs listed both recipes during the run
GET /api/state?what=stations
  -> stations[0].jobs contained both Recipe_AxePrimitive and StorageBox

# The axe made from gathered materials is on the ground, not on Bob
GET /api/state?what=colonists
  -> colonists[0] has no AxePrimitive

# Storage container exists as a storage entity, set up where the player placed it
GET /api/state?what=storage
  -> storages[].some(s => s.defName == "StorageBox")
```

---

## Pass / fail

**Pass:** the axe appears on the ground beside the Crafting Area; the storage container comes out crated, stays crated until placed, and
then a `StorageBox` entry appears in `?what=storage`. The axe and that first storage container are produced by
gathering: no materials for them are given via `give` (only the creek-bank storage container of steps 11 to 16
is). The creek-bank crate lands on the bank.

**Fail:** if Bob freezes without harvesting (check `/api/state?what=colonists` for `action`
field); or if after ~5 real minutes at speed 3 neither recipe completes.

---

## Notes

The station store fills to BOM-exact quantities for the job at the head of its queue, and never past
them: deposits are metered to what that job still needs, and the colonist keeps any surplus. A store
holding more than the current job's BOM is a failure.
