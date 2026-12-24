# 2026-12-23 - A garment by itself: on the ground and in the asset manager

## Summary

A garment lying on the ground is drawn: its front view with nobody in it, in the colours of what it is made of. The asset manager shows the same picture on a garment's page and in its list, with the text of the garment's files beside it, where it showed the garment on a person. This is WOR-1572 "Show a garment by itself from the front: the asset manager's page, its thumbnail, and the ground", and the ground half of WOR-1599 "Garments are real things: worn, carried, stored, and lying on the ground".

## Details

### The picture

`figure/GarmentPicture` wraps a garment on the figure's base body with the code that dresses a colonist, seen from the front, and leaves the body out. It draws both kinds of garment, those on slots and the measured ones shipped today. What only the measured ones need is `MeasuredPicture.cpp`, to be deleted with them.

- Every outline goes first, then the insides of the backs, then the outsides. The insides are much darker, so an open coat or a helmet's face reads as an opening.
- Turning the arms out lifted the shoulders above the collar. Each sleeve is let down until its top is no higher than the trunk beside it.
- It's flat, so it is cut far coarser than a worn garment. A shirt at the default zoom was 1,223 triangles in the proof and is 102. The others are 12 (Backpack) to 293 (Helmet), and 342 for the most costly test garment, an open coat.
- `figure/FigureRings` is the outline code `FigureMesh.cpp` had, moved out so both use it.

### The ground

- `AssetRegistry::garmentTemplate` keeps one template a garment and material, with the figure's detail levels, so two alike share a mesh and are drawn by instance. Before, a garment had no template, and one on the ground logged an error and drew nothing.
- `world-view/LooseItem` gives a loose item its template and its turn. A garment's turn comes from its id, up to 40 degrees either way: enough that a heap doesn't line up, and little enough that a shirt still reads as one.
- `pileLayout` takes the turn, and keys what lies flat at its far edge, so a colonist standing on a coat is drawn over it. The renderer, the click, the outline, and the drop all read that one layout.

### The asset manager

A garment's page has its picture, its facts, its validation issues, and the text of its XML, of each `.svg`, and of each `.lua` in its folder. The figure preview and its controls are the Human page's alone. The `under` attribute of an outfit, which said what a garment was shown over, is gone.

## Related Documentation

- [Garments drawn on slots](../../technical/rendering/garment-slots.md), section 8
- [Drawing garments](../../design/game-systems/colonists/clothing/garment-art.md) and [Garment proofs](../../design/game-systems/colonists/clothing/garment-proofs.md)
- [Scenario 48](../../testing/scenarios/48-garments-are-things.md) and [scenario 06](../../testing/scenarios/06-asset-manager-browse.md)

## Next Steps

WOR-1597 "Redraw the shipped garments on slots and delete the measured way" takes `MeasuredPicture.cpp` with it. WOR-1601 "Colonists put clothes on and take them off" can now leave a garment on the ground.
