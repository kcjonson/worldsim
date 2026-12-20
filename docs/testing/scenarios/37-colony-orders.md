# Scenario 37: Colony orders

**Status:** ready  
**Last verified:** 2026-12-19, wild animals steps 1-6 and 8-12 pass; step 7 not run (WOR-1474); hunting steps 1-11 pass

Colony orders (epic WOR-1469). Spec: [colony-orders.md](../../design/game-systems/world/colony-orders.md),
technical: [colony-orders.md](../../technical/colony-orders.md). Each section is its own pass; later work adds its
sections here.

---

## Wild animals

A wild species (the Red Deer) lives in temperate biomes: herds are put down when a chunk is first placed, and each
animal grazes about on the colonists' ground and can be selected. It doesn't attack, flee, or join the colony.

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081.
Poll `/api/state?what=animals` until it answers 200. Read the colonist's `x`,`y` from `/api/state?what=colonists`.

1. `/api/state?what=animals`: several herds of Red Deer (`def` "RedDeer") across the loaded chunks.
2. Read the far deer's `task`: those away from the colony read "Waiting for the area to settle" and stand still.
3. `/api/dev/spawn?def=RedDeer&at=<colonist x + 5>,<colonist y>&n=3`: ok with three entity ids.
4. Look at the colonist: three brown deer stand a few metres off him, side-on or end-on to their walk.
5. Wait half a minute and read `what=animals`: the three read "Grazing".
6. Read them again a little later: some have `walking` true and their places have moved a few metres.
7. Watch one walk: its legs step.
8. Pause the clock and click one of the three: it gets the selection outline.
9. Read the info panel: "Red Deer", "Status: Wild", "Activity: Grazing", and no buttons.
10. Click empty ground: the selection clears.
11. `/api/dev/spawn?def=RedDeer&at=0,-400`: a 400 refusing the spot (no meshed ground there).
12. Read `what=colonists`: the colonist goes on with his own needs and work, and no deer is listed.

## Hunting

A deer marked to hunt is followed and killed by a colonist who has seen it, and leaves a carcass that storage hauls.

Launch as for Wild animals. Read the colonist's `x`,`y` from `/api/state?what=colonists`.

1. `/api/dev/spawn?def=RedDeer&at=<colonist x + 6>,<colonist y>`: ok with one entity id.
2. `/api/dev/time?speed=3`, then wait a few seconds for the colonist to see it.
3. Read the deer's `x`,`y` from `what=animals` and at once `/api/dev/mark?kind=hunt&at=<its x>,<its y>`: ok, one marked.
4. `/api/state?what=marks`: one `hunt` mark, `def` "RedDeer", its `entity` the deer's id, state `ready`.
5. Read `what=colonists` until one's task reads "Hunting Red Deer": he walks to the deer, following it while he can see it.
6. While his action reads "Hunt", read `what=animals` twice: the deer's place doesn't change and it isn't walking.
7. Wait for the hunt to end (about 20 game minutes): the deer is gone from `what=animals` and `what=marks` is empty.
8. Look where it stood: a carcass lies on the ground there.
9. Place a storage container (`/api/dev/spawn?def=StorageBox&at=<colonist x>,<colonist y + 3>`): a colonist carries the carcass to it.
10. Spawn and mark another deer, and while he hunts it `/api/dev/mark?kind=hunt&at=<its x>,<its y>&clear=1`: he stops, and the deer grazes on.
11. Spawn a deer 60 m from every colonist and mark it: `what=marks` reads it `unseen`, and no one sets out to hunt it.
