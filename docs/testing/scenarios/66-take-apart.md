# Scenario 66: Take placed items apart

**Status:** draft  
**Last verified:** (not run yet)

Deconstruct breaks a placed item down and returns half of what it was made of; an item made of nothing is removed at once. Spec: [rotatable-placed-items.md](../../design/game-systems/world/rotatable-placed-items.md#placing-an-item).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on 127.0.0.1:8081, or the port given with `--http-port`. Verbs are `/api/dev/`; views are `/api/state?what=`. Bob is the one colonist. The panel's buttons have ids: `entity_action_take_apart`, `entity_action_cancel_take_apart`, `entity_action_move`. To turn a world point into a window pixel: [the camera view](../README.md#the-camera-view).

---

## Setup

1. `reveal?on=1`. On open ground near Bob, 4 m apart, `spawn?def=<def>&at=<x>,<y>&n=1&scatter=0` a `StorageBox`, a `Workbench`, a `CraftingArea`, and two `SleepingSpot`s.
2. `give?material=Wood&n=5&where=storage&at=<the box>`: the box's panel lists 5 Wood.

---

## Steps

1. Select the box: Move, then Deconstruct. Press Deconstruct: a toast says it is marked, and the panel reads "Waiting to be taken apart", Returns "4 Stick, 1 Plant Fiber", and Cancel in place of Configure and Move.
2. Press Cancel before Bob reaches it: the panel is as it was, with the 5 Wood still inside.
3. Press Deconstruct again and run at speed 3: as Bob starts, the 5 Wood is put down beside it and Cancel is gone; when he finishes, the box is gone and 4 Stick and 1 Plant Fiber lie there.
4. Order a Shelf at the Workbench and let Bob bring its materials and work at it a while. Press Deconstruct on the Workbench: he stops crafting and nobody brings more to it. All the Shelf's materials are put down as the work begins, then 3 Wood, 2 Stick, and 2 Plant Fiber come back when it ends.
5. Spawn another `StorageBox`. `time?speed=0`, then Deconstruct, Cancel, Deconstruct: each shows at once and Bob does not move. `time?speed=1`: he takes it apart.
6. `time?speed=0`. Select the Crafting Area: its button reads Remove. Press it: it is gone at once. Do the same with one Sleeping Spot, then place a new Sleeping Spot from the Production menu on the same ground: it is accepted.
7. `time?speed=1`, `need?colonist=<BOB>&need=Energy&value=5`, and wait until Bob sleeps on a spot. Press Remove on it: the spot goes, he gets up, and his Energy is no lower than it was.
8. Spawn a `StorageBox`, give it to Bob on its panel, press Move, and press Esc. On its crate press Deconstruct: he takes it apart where the crate lies.
9. Spawn a `StorageBox`, press Move, and pick a spot 15 m off. While Bob carries the crate, its panel has no Deconstruct.
10. Select a `TestPartsBox` (`spawn?def=TestPartsBox`): no recipe makes it, and its panel has no Deconstruct.
11. `ui/lint` reads `"count":0`. `/api/control?action=exit`.

---

## Pass / fail

**Pass:** an order waits for Bob and can be taken back until he starts; everything inside comes out, then half of what the item was made of; items made of nothing go at once, in a pause too.

**Fail:** anything an item held is missing afterwards, a cancel changes the item, somebody crafts at or fills an ordered item, or a removed spot still blocks its ground.
