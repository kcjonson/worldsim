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

---

## Single order from the selection panel

A selected tree, bush, or rock shows one order button, its kind's name while unmarked and "Cancel <kind>" while the
player's mark is on it. A marked thing shows a round badge above its top with its kind's icon (axe, hand, pick): a plate
in the kind's colour while the mark can be worked, a dark plate with a coloured rim while it waits; the pointer over a
waiting badge reads why.

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081.

1. Click a tree near the colonist: the info panel names it and shows one button, "Chop".
2. Press Chop: the button reads "Cancel chop", and a round badge with an axe sits above the tree's top, readable as an axe at this zoom.
3. Read `/api/state?what=marks`: one mark, kind "chop", on that tree.
4. Zoom out and back in: the badge keeps its size on the screen and stays above the tree.
5. If the colonist holds no axe, point at the badge: its plate is dark with a tan rim and axe, and it reads "Needs: Axe".
6. Press Cancel chop: the button reads "Chop" again and the badge goes.
7. Read `what=marks`: no marks.
8. Click a berry bush: its button reads "Harvest"; a rock's reads "Mine".
9. Keep a marked tree selected and give the colonist an axe (`/api/dev/give?material=AxePrimitive&n=1&where=colonist`): its badge turns to the tan plate, and once the tree falls the panel shows no Chop button.
