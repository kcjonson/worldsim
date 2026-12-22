# 2026-12-22 - Skeleton colonists, stage 7: carrying, and a crate that shows its item

## Summary

A colonist hauling with both arms holds what he hauls against his chest, where before his arms were empty and the thing was drawn nowhere. Crafted furniture waiting to be placed is seen as itself, standing on a low pallet, on the ground and in his arms alike. This is stage 7 of `docs/technical/rendering/skeleton-figures.md` (PR #795).

## Details

### Two clips

`clips.xml` has `carry`, the walk's legs under holding arms, and `hold`, for a colonist who stands with his arms full. Both say `hands="holding"`, and the loader requires the two together. Holding arms are drawn at their true reach, as pinned ones are.

### What shows

A packaged item he lifted (`Inventory::carryingPackagedEntity`), and an armful: the same two-hand good in both hands, Wood or a Carcass, drawn as the pile it is on the ground. What is in one hand, on the belt, or in the pack is not drawn. No sim data was added.

### Between two runs of his mesh

The thing is not in the figure's mesh. It takes part in the part order as a part with no triangles, which cuts the mesh into what is under it and what is over it, and its own records are drawn between the two. The figure key holds only the thing's box, so a mesh is built for a size of thing and never for a kind.

The order rules for it (`orderCarried`) are against the whole trunk. They hold with no loop for every body tried, and in the tired and hurt postures.

### The crate shows its item

The first crate built was a closed box with a top and sides that turned with its carrier. It was rejected, since it hid what was in it. The Packaging Crate is now a pallet with a short post at each corner, and the item stands on it drawn from its own parts: at its placed size when it fits between the posts, else at the largest scale that does. The Storage Box and the Wooden Chair are at their own size; the Shelf, the Workbench, and the Straw Bed are smaller.

A smaller item is a parts template of its own (`AssetRegistry::scaledPartsTemplate`), its parts resolved again at the smaller size so its outlines keep their width. They are all made while the game loads.

One path (`PackagedLayout`) draws the crate on the ground, in a carrier's arms, and set down beside him, and answers the click and the outline. The two flat pictures and the `PackagingCrateFront` def are deleted.

### Out of his arms

What a colonist has is never left undrawn. If he lies down or sits with his arms full, or his def has no carrying clips, it stands on the ground by him, and he still has it in the sim. A click on what he carries selects him.

### Strip layouts kept

A carried crate asks for its layouts at the carrier's turn, and the registry let each go the frame after he left that turn, so walking a curve worked them out again and again. The layouts of turns drawn in the last 600 frames are kept.

## Known defects

- A crate squares to the view as it is set down: the sim keeps no turn for a packaged thing.
- A shrunk item grows when it is installed.
- The pallet is one size, wide for the Wooden Chair and the Shelf, which read weakest at the default zoom.
- A thing set down beside a sleeper is placed with no check for a wall or furniture there.
- His legs jump a step between walk and carry, since each clip keeps its own phase.
- The hands are mostly hidden under the load.
- `/api/dev/kill` on a colonist carrying a crate leaves it marked as carried and drawn by nobody. This is older than the stage.

A haul to a construction site, and a sleeper in a bed still holding a crate, were not seen in the game.

## Related Documentation

- `docs/technical/rendering/skeleton-figures.md` (4.9, 4.11, 5.8, 5.11, 5.14, section 8)
- `docs/technical/rendering/rotatable-placed-items.md` (packaged items drawn as strips)
- `docs/technical/rendering/entity-selection-silhouette.md` (the packaged hit test and outline)
- `docs/testing/scenarios/01-craft-axe-and-box.md` (the crate steps)

## Next Steps

Stage 8, the asset manager's figure preview. Whether the pallet should follow the item's size is open question 9 of the design.
