# Regressions

Fixed-bug repros that must keep passing. Run these against any branch that touches the
relevant systems. Each check is a minimal, targeted repro — not a full scenario.

See [README.md](./README.md) for the environment setup and dev API reference.

---

## Checklist

### On-water placement refused

- [ ] `foundation?pts=<coords that land over the river>&material=Wood&built=0` answers 400
  (`{"error":"foundation: not on buildable ground"}`) and `?what=construction`
  stays empty (no foundations created).
- [ ] Whole-footprint check: a footprint whose corners are on land but which spans water is also
  refused. Place corners on land, center over the river; same result expected.
- [ ] Same refusal (a 400) applies to `walls?...&built=0` on an off-mesh/over-water placement.
- [ ] A footprint across a narrow stream is refused too. At the Quick Start landing the creek that runs
  into the river north-east of the drop is narrow enough to wade: teleport Bob beside it
  (`teleport?colonist=<id>&to=22,-20`) and let time run a moment, so the ground there is meshed.
  `foundation?pts=13.5,-20.5;18,-20.5;18,-17.5;13.5,-17.5&built=0` lies across it and
  creates nothing, while colonists still walk through that creek
  (`/api/dev/ground?pts=15.5,-19` reads `valid` true, `buildable` and `buildableNow` false).
- [ ] Nothing else is built in that creek either: `walls?pts=15.5,-22;15.5,-16&host=0&close=0` and
  `spawn?def=<a storage container>&at=15.5,-19` answer 400, and a storage container (`place?def=StorageBox`) or a
  Crafting Area (the Production menu) held over the creek shows the invalid (red) ghost and a click places nothing.
  Two metres onto the bank each is accepted. `spawn?def=Flora_Reed&at=15.5,-19` and
  `spawn?def=SmallStone&at=15.5,-19` still succeed: putting those down builds nothing.
- [ ] A Storage Box crafted at a station on the bank within a metre of that creek comes out as a
  crate with no target, set down on the bank and not in the creek, and waits for a [Place] click.
  (`spawn?def=CraftingArea&at=12.5,-17` is a station under a metre from the ford.)

**Why this matters:** a silently accepted placement over water produces a construction site that
can never be completed and may leave the colonist stuck.

---

### Belt stow-on-fell

- [ ] Colonist has an `AxePrimitive` seated in hand (via `give ... &where=colonist&slot=hands`; a crafted one lies by the
  station). After a tree fell:
  - `?what=colonists` -> `colonists[0].hands.Wood >= 1` (carried armful, not 0)
  - `?what=colonists` -> `colonists[0].belt` contains `"AxePrimitive"` (stowed to belt)
  - No log entry matching "Collected 0 ... carry-limited" (the zero-collect bug is fixed)
  - Wood is hauled to storage in subsequent trips.

**Why this matters:** the zero-collect + missing-stow bug caused all felled wood to be lost and
the axe to block hauling.

---

### Wall-trap recovery

- [ ] Blueprint a wall adjacent to a position the colonist can reach, then build it (`built=0`).
  While the colonist is inside or adjacent to the new wall, confirm:
  - Colonist does NOT loop on "Waiting for the area to settle".
  - Colonist recovers to a walkable position and resumes normal action within ~30 real seconds
    at speed 3.

**Why this matters:** colonists could get permanently stuck next to newly-built walls, requiring
a restart to recover.

---

### Harvest reachability

- [ ] Spawn a `Flora_TreeOak` 3-5 meters from Bob on reachable land. Give Bob an `AxePrimitive`.
  Without other tasks queued:
  - Colonist chops the nearby tree (not a distant or unreachable one).
  - No freeze on "Cutting tree" without the action completing.

**Why this matters:** a path-finding tolerance mismatch caused the colonist to freeze on harvest
targets it could see but not reach, especially on large or dense trees.

---

### Tree felled + navmesh reclaim

- [ ] Fell a tree via `give` + harvest. After the tree entity is gone:
  - `foundation?pts=<stump area>&material=Wood&built=0` is **accepted** (no refusal).
  - `?what=construction` shows the new foundation; the ground where the tree stood is now walkable.

**Why this matters:** a felled tree that stays on the navmesh as an obstacle blocks
subsequent placement and colonist pathing to the stump.

---

### Forest landing

- [ ] Fresh launch, `?what=landing`:
  - `biome == "TemperateDeciduousForest"`
  - `waterClass == "River"` or `riverInTile == true`

**Why this matters:** the quick-start world is generated for a specific seed (424242) and should
always land at the same biome and water class. A mismatch indicates a world-gen or seed-loading
regression.

---

### Walking down shows the back of the head

- [ ] Watch Bob while he walks toward the bottom of the screen (poll `?what=colonists` until `y`
  is rising faster than `x` changes, center the camera on him with
  `control?action=camera&x=<x>&y=<y>&zoom=14`, then screenshot):
  - Bob's face shows (eyes, skin), not the all-hair back of the head.
  - Walking toward the top of the screen shows the back of the head.
  - Walking left or right, the eye and nose lead and the hair trails.

**Why this matters:** world +Y draws lower on screen, and the movement-to-facing quantization
(MovementSystem, FacingDirection) once mapped +Y to `Up`, so colonists walked toward the viewer
showing their backs. The side-view SVGs also had their hair on the facing side.

---

### Cleared bush stays drawn

- [ ] On a fresh Quick Start, give Bob an `AxePrimitive` and blueprint
  `foundation?pts=-14.5,17;-11.5,17;-11.5,20.8;-14.5,20.8&material=Wood&built=0` (generated berry
  bushes stand in it, near (-13.4, 17.9), (-11.7, 18.5), and (-14, 20.2), which Bob harvests to clear it). Once `?what=construction` shows the phase
  past `Clearing`, screenshot at `control?action=camera&x=-13&y=19&zoom=24`:
  - No bush is drawn.
  - After `give?material=Wood&n=23&where=site` and the build, the foundation is bare: no bush and
    no grass tuft grows on it (tall tufts stand on its north edge before it is built), and the
    tuft just south of its bottom right corner is still there.

**Why this matters:** bushes and other flora under 1 m are drawn from a per-chunk baked mesh, and
grass tufts from per-chunk instance buckets, not from the placement index each frame. The clear
removed the bush from the index (so nav, vision and the site all saw it gone) and the mesh kept
drawing it, on top of the finished foundation; the grass was never removed at all. A foundation
is built on bare ground. Systems: `ConstructionSystem::bareSites`,
`PlacementExecutor::staticEdits` and `BakedChunkRenderer` for the bushes, `PlacementExecutor::readRemovals` and
`GroundcoverRenderer` for the grass.

---

### Removed entities come back when their chunk reloads

- [ ] On a fresh Quick Start (nothing built, since anything built holds its chunk loaded), read `flora?rect=-36,15,-16,35`: `trees` is 20 (the landing cleared
  what stood within 4.5 m of the drop at (-26, 25); the log's "Landing: cleared" line counts it). Send every colonist and the camera away (`teleport?colonist=<id>&to=3000,4` for each,
  `control?action=camera&x=3000&y=4&zoom=3`) until the same flora read gives `measuredAreaM2` 0: the chunk
  has unloaded. Bring the camera back (`camera&x=-26&y=25&zoom=3`), then the colonists:
  - `trees` reads 20 again, no more, with the same count per def.
  - `ground?pts=-26,25;-29.5,25;-22.5,25;-26,21.5;-26,28.5` (the cleared circle) reads `valid` true at each.
- [ ] The same trip for a cleared site. On a fresh Quick Start, give Bob an `AxePrimitive`,
  teleport him beside the site (`teleport?colonist=<id>&to=-10,19`), and blueprint the foundation above, with no material. As soon as `?what=construction` shows the phase
  past `Clearing`, `time?speed=0`, go to `control?action=camera&x=-13&y=19&zoom=24`, click the window's
  centre (half of `window` in `?what=camera`), and press Cancel on the foundation's panel
  (`entity_action_demolish_foundation`): no foundation is listed, so nothing holds the chunk.
  `time?speed=1` and make the same trip, reading `flora?rect=-19,13,-7,23` until `measuredAreaM2` is 0.
  Back at the site, no bush has returned.

**Why this matters:** a chunk's placed entities are rolled from the world seed each time it loads,
and nothing recorded what had been removed, so felled trees, harvested-out nodes, picked-up stones,
the landing clearing and a cleared build site all came back once the colony walked away and
returned, and partly harvested nodes refilled. A tree back inside ground already meshed read as
clear ground (`ground` gave `valid` true at its trunk, and a colonist could be spawned inside it).
Systems: `PlacementExecutor` (its removal record and
`computeChunkEntities`), `AsyncChunkProcessor`.

---

### A storage container holds only what its definition lists

- [ ] `spawn?def=Shelf&at=<x>,<y>&n=1&scatter=0`, then `what=storage`: the Shelf's `rules` is one
  entry, `item` "*" and `category` "Tool". Its dialog (click it, Configure) has a row for
  Tools, one for Waste with its box unticked, and no other.
- [ ] `give?material=Wood&n=4&where=loose&at=<3 m from the Shelf>` and
  `give?material=Berry&n=6&where=loose&at=<3 m from the Shelf, 1 m from the wood>`, and let time
  run: the Shelf's `inventory` stays empty. `spawn?def=StorageBox` 4 m from the Shelf: its `rules`
  is three "*" entries, for "RawMaterial", "Food", and "Clothing", its dialog has Raw Materials,
  Food, and Clothing, and Waste unticked, and no other category, and within seconds its `inventory` reads Wood 4 and Berry 6 (less any berries a
  colonist ate or took for its pack on the way) while the Shelf's is still empty.
- [ ] `storage?at=<the Shelf>&item=Wood` and `storage?at=<the Storage Box>&item=AxePrimitive` both
  answer 400 and change no rule. `give?material=Wood&n=1&where=storage&at=<the Shelf>` answers 400
  in the same words and the Shelf's `inventory` stays empty.

**Why this matters:** the loader read the accepted categories from an element the definitions
don't write, so every storage container listed none and held every category: colonists stored
wood on the Shelf, and the storage dialog offered every item for every container.
Systems: `AssetRegistry` (the storage capability), `StorageConfiguration::createDefault`,
`PlacementSystem::spawnEntity`, `StorageConfigDialogModel`.

---

## Adding a new regression

When a bug is fixed, add a minimal repro here before closing the ticket:

1. Name it after the bug (not the fix).
2. Write the minimal API sequence that reproduces the original failure.
3. State what the **correct** outcome looks like (what the assertion checks).
4. Note which systems are involved so the checklist can be filtered by area.
