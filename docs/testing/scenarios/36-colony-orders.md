# Scenario 36: Colony orders

**Status:** ready  
**Last verified:** 2026-12-19, wild animals steps 1-5 pass, step 4 without the clear-on-empty-ground click (WOR-1474)

Colony orders (epic WOR-1469). Spec: [colony-orders.md](../../design/game-systems/world/colony-orders.md),
technical: [colony-orders.md](../../technical/colony-orders.md). Each section is its own pass; later work adds its
sections here.

---

## Wild animals

A wild species (the Red Deer) lives in temperate biomes: herds are put down when a chunk is first placed, a herd
always stands in sight of a new colony's landing, and each animal grazes about and can be selected. It doesn't attack,
flee, or join the colony.

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081.
Poll `/api/state?what=animals` until it answers 200.

1. `/api/state?what=animals` lists Red Deer (`def` "RedDeer"), a hundred or more across the loaded chunks, and a few
   (the landing herd) within about 25 m of the colonist in `what=colonists`.
2. The view at the landing shows a few deer near the colonist: brown, side-on or end-on to their walk, about
   two-thirds a colonist's height, legs stepping while they walk.
3. Wait half a minute: the nearby deer's `task` is "Grazing", some have `walking` true, and their places have moved a
   few metres. Deer far from the colony read "Waiting for the area to settle" and stand still.
4. Pause the clock and click a nearby deer: it gets the selection outline, and the info panel reads "Red Deer" with
   "Status: Wild" and "Activity: Grazing", and no buttons. Clicking empty ground clears it.
5. `/api/dev/spawn?def=RedDeer&at=<x>,<y>&n=3` a few metres from the colonist: ok with three entity ids, and three deer
   stand there and start grazing. The same at a spot 400 m out (no ground near the colony): a 400 that says no spot
   takes a RedDeer.
6. The colonist goes on with his own needs and work; no deer appears in the colonist list or the colony count.
