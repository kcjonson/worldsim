# Scenario 37: Colony orders

**Status:** ready  
**Last verified:** 2026-12-19, wild animals steps 1-6 and 8-12 pass; step 7 not run (WOR-1474)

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

## The asset-drawn mark

An Oak marked to be chopped wears a small "cut" sign on its trunk. Same launch as above.

1. `/api/dev/mark?kind=chop&box=<colonist x - 40>,<colonist y - 40>;<colonist x + 40>,<colonist y + 40>`: ok with a count.
2. `/api/state?what=marks`: Flora_TreeOak entries among them; note one's `x`,`y`.
3. `/api/control?action=camera&x=<that x>&y=<that y>&zoom=8`: every marked oak in view has a tilted wooden plank with a red slash on its trunk; trees outside the box have none.
4. `/api/dev/mark?clear=1`: the signs are gone from every tree.
5. Asset manager, select Flora_TreeOak, pick Chop above the preview: each variant wears the sign; Unmarked: none do.
