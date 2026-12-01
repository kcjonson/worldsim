# Scenario 01: Craft axe and storage container

**Status:** ready  
**Last verified:** 2026-11-13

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

Spawn a `CraftingArea` a few meters from Bob on valid land (not over the river):

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/spawn?def=CraftingArea&at=<BX+5>,<BY>&n=1&scatter=0"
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
curl.exe "http://127.0.0.1:<PORT>/api/dev/craft?recipe=Recipe_AxePrimitive&n=1&at=<BX+5>,<BY>"
curl.exe "http://127.0.0.1:<PORT>/api/dev/craft?recipe=StorageBox&n=1&at=<BX+5>,<BY>"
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

6. Poll colonist inventory until the axe appears:

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=colonists"
# -> colonists[0].inventory.AxePrimitive >= 1
```

7. Poll storage until a `StorageBox` appears (the crafted storage container is a container entity):

```
curl.exe "http://127.0.0.1:<PORT>/api/state?what=storage"
# -> at least one entry with defName=StorageBox
```

8. Before Bob installs the new storage container, look at the crate beside the station (time paused, or `/api/dev/package?def=StorageBox&at=<x>,<y>&target=<x+4>,<y>` for a crate that waits): an open wooden crate seen from the front, the Storage Box's lid showing inside it behind two pale slats across the crate's front, and at its target a see-through Storage Box where it will be installed. Once Bob has installed it, the storage container stands on its own: a wooden chest under a lid with a clasp, no crate.
9. Click the crated storage container: one gold outline traces the crate, not separate outlines for crate and storage container.

---

## Expected state

```
# Station jobs listed both recipes during the run
GET /api/state?what=stations
  -> stations[0].jobs contained both Recipe_AxePrimitive and StorageBox

# Colonist produced the axe from gathered materials
GET /api/state?what=colonists
  -> colonists[0].inventory.AxePrimitive >= 1

# Storage container exists as a storage entity
GET /api/state?what=storage
  -> storages[].some(s => s.defName == "StorageBox")
```

---

## Pass / fail

**Pass:** axe appears in Bob's inventory; a `StorageBox` entry appears in `?what=storage`. Both
produced by gathering — no materials were given via `give`.

**Fail:** if Bob freezes without harvesting (check `/api/state?what=colonists` for `action`
field); or if after ~5 real minutes at speed 3 neither recipe completes.

---

## Notes

The station store fills to BOM-exact quantities for the job at the head of its queue, and never past
them: deposits are metered to what that job still needs, and the colonist keeps any surplus. A store
holding more than the current job's BOM is a failure.

Crafted `StorageBox` currently lands on the crafting station (cosmetic). The storage container is still
functional. See [../README.md#known-open-caveats](../README.md#known-open-caveats).
