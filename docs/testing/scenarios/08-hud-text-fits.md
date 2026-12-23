# Scenario 08: HUD text fits

**Status:** ready  
**Last verified:** 2026-11-20, step 8 not yet driven

Every label in the game's HUD sits inside its box: buttons size to their labels, long names wrap. The colonist list scrolls when the colony outgrows it.

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. Bob's position is in `/api/state?what=colonists`.

1. Look at the top bar: "Day 1", the time, and the day dial sit in a row at its centre beside the speed buttons, the colony's name over the survivor count ("1 survivor" on Quick Start) at the left, and no season or "Sol" anywhere.
2. Look at the bottom bar: BUILD, PRODUCTION, ZONES, ROOMS and SHORT WALLS each sit inside their own button, none touching the next.
3. Spawn a crafting area beside Bob (`/api/dev/spawn?def=CraftingArea&at=<x+5>,<y>&n=1&scatter=0`), select it by the id the spawn answered (`/api/dev/select?entity=<id>`), open its crafting menu and queue Storage Box and Workbench.
4. Expand Tasks on the right: each row's description wraps inside the panel with its position and distance at the right end, nothing past the panel's edge.
5. Click Bob's card: in the panel, his task reads on one or more lines above a thin bar, and DRAFT, GO TO and PRIORITIES each fit their buttons.
6. Build > Wall: the material and thickness cards hold their names.
7. `/api/ui/lint`: no `text-overflow` or `child-outside-parent`.
8. Open the TASKS list and Bob's dossier: the wheel over the world beside them zooms; the wheel over either panel scrolls it and the zoom doesn't change.
9. With Bob still selected, look at the top left: Chunks, Position and Biome sit right of the roster, clear of the panel, and Position changes as the camera pans.
10. Spawn 23 more colonists round Bob (`/api/dev/colonist?at=<x>,<y>&n=1&name=<name>`, each at a point of its own): the list at the left scrolls and ends above Bob's panel, with a bar beside the cards. Close the panel: the list stays the same size.
11. Wheel down over the cards: the list scrolls to the 24th colonist and the zoom doesn't change, there or past the end. Wheel on the world just right of the bar: the camera zooms.
12. Click the lowest card in sight, then double-click it: he is selected, the camera goes to him, and the list doesn't move under the pointer.
13. Scroll the list to the top and select the last colonist in the world (`/api/dev/select?colonist=<id>`): his card scrolls into view.
14. `/api/ui/lint`: `"count":0`.
