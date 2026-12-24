# Scenario 45: Colonists weave cloth

**Status:** ready  
**Last verified:** 2026-12-22 (RelWithDebInfo): steps 1 to 10 and 12, step 6 also at turns 30 and 300; step 11 on 2026-12-23

A colonist makes a Loom at a Workbench, sets it up where the player places it, and weaves Reed Cloth at it: fetches the Plant Fiber out of storage, weaves standing at the Loom's front, and puts the cloth away, with nobody telling him to. Spec: [Clothing](../../design/game-systems/colonists/clothing/garments.md#making-clothes) (WOR-1608, A loom that weaves cloth).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Then `curl.exe "http://127.0.0.1:<PORT>/api/dev/reveal?on=1"` and `time?speed=0`. The crew lands east of the river and the bench is west of it, so teleport Bob across: `teleport?colonist=<bob>&to=-23,-29`.

WX,WY is open ground, (-24, -27) at the Quick Start landing. A spawn is `/api/dev/spawn?def=<def>&at=<x>,<y>&n=1&scatter=0&turn=<degrees>`; a gift is `/api/dev/give?material=<item>&n=<count>&where=<loose|storage>&at=<x>,<y>`. Pixel positions come from `/api/ui/tree` times `layoutScale` from `/api/state?what=uiscale`.

---

## Steps

1. Spawn a Workbench at WX,WY and give 4 Wood, 4 Stick, and 6 Plant Fiber loose at WX-2,WY+1.
2. Click the Workbench, then Open Crafting Menu, then Loom: its work time reads "2 hours" and its needs read 4 Wood, 4 Stick, and 6 Plant Fiber. `/api/ui/lint` reads `"count":0`. Add it to the queue and close the dialog.
3. `time?speed=3`: Bob brings the materials, crafts at the bench, and a Loom on a pallet stands beside it. `what=placement` lists a `Loom` with no `useAreas`.
4. Click the packaged Loom, click Place, and click open ground 3 m south of the bench: Bob carries it there and sets it up. `what=placement` lists it with `useAreas`.
5. Stop time (`time?speed=0`; the camera does not move while paused) and look at it at zoom 8 (`/api/control?action=camera&x=<x>&y=<y>&zoom=8`): a timber frame with cream threads running from the back, a crossbar over them, tan cloth at the front with a shuttle on it, and a beam under the breast beam between the front posts. At zoom 3 and zoom 1 it still reads as a frame holding cloth.
6. Spawn a Loom at turns 45, 90, 135, 180, 225, and 270 on open ground: no part of any of them shows through or over a part in front of it.
7. Spawn a StorageBox 4 m east of the Loom of step 4 and give 8 Plant Fiber into it (`where=storage`).
8. Click that Loom, then Open Crafting Menu: Reed Cloth is the one recipe, its work time "1 hour", its need 4 Plant Fiber. Add 2 to the queue and close the dialog.
9. `time?speed=1`: Bob takes 4 Plant Fiber from the box to the Loom, then stands at the middle of its front, facing it, his hands on the cloth.
10. `time?speed=3`, and give no more orders: `what=storage` ends with `ReedCloth` 2 and no `PlantFiber`, and the Loom's queue is empty.
11. Press P: Tailoring is a row under Crafting, and Loom one under Supply, Workbenches. Tick Show all work: Clothing is one under Stock, not listed before, as no garment has been hauled. `what=work-rows` has hours done in `tailoring` and `supply_loom`. Escape.
12. `give?material=ReedCloth&n=5&where=loose` on open ground: a heap of tied bolts of tan cloth, the colour of the cloth on the Loom.
13. Exit the game (`curl.exe "http://127.0.0.1:<PORT>/api/control?action=exit"`).

---

## Pass / fail

**Pass:** the Loom is made, placed, and worked like any station, and two bolts end up in the Storage Box with no order past the one at the Loom.

**Fail:** a bolt left on the ground or kept in Bob's hands while the box has room; fiber hauled past the 4 a bolt takes; Bob weaving from the side or the back; a part of the Loom drawn through another at any turn.
