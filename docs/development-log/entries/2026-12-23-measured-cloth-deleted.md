# 2026-12-23 - The measured way of making cloth, deleted

## Summary

Cloth is drawn on slots and nothing else. What measured it is gone, from the loader to the docs: the second half of WOR-1597, "Redraw the shipped garments on slots and delete the measured way". Every shipped outfit is drawn as it was, vertex for vertex. What is solid is still measured: a plate, a cap, a pack, and the straps that hold it.

## Details

### Gone

- From a garment's file: `<piece>` with its `over`, `<hang>`, `<cover>` with `<edgeLine>`, `<ridge>`, and `<nasal>`, and the `<patch>` and `<ring>` decals and the `skin` colour. From `hair.xml`: the `helmet` edge. A file that still has one of these gets the loader's error for an unknown element or colour, so it can't be half read.
- From the figure code: the helmet the head was drawn with, with its own path through the hair, the ears, and the cover; a hang's colour, flare, and marks; the filled and outlined decal; the ranks that ordered layers; and the part order's second case, for a figure whose hangs had no far side.
- `MeasuredPicture.cpp`, `GarmentPictureParts.h`, and `MeasuredGarments.test.h`. What plates, packs, and shells need of the first two is in `GarmentPicture.cpp`.

### `<plate>`

What was left of `<piece>` is `<plate>`: `bone`, `from`, `to`, `standOff`, `color`, and `lod`. The Breastplate's bracers and greaves are the shipped ones. It has a new name because cloth was made of pieces and, since the drawings, a piece is what a drawing is cut into. It takes no decals and no `over`; of two that overlap in one garment, the one written later is outside.

A pack's ring and back line are still marks on its surface, and a shell carries `<line>` alone.

### Checked against before

A scratch program built the mesh of every shipped outfit, and four mixes of plates, a pack, and coats, on five bodies in every clip, at five detail levels, from the game's view and the front, and of every garment alone, with the code before and after. 82,665 records, nearly all of them meshes, and every one the same: vertices, colours, and triangles.

### Tests

The ones that had a measured coat or helmet of their own use the Long Coat and the Helmet, or went with what they tested. The helmet's cover, the patch, and the measured hang had tests of nothing else.

## Related Documentation

- [Garments drawn on slots](../../technical/rendering/garment-slots.md), section 12
- [Skeleton figures](../../technical/rendering/skeleton-figures.md), sections 4.7 and 5.5
- [Garment data](../../public/data/garments.md)

## Next Steps

WOR-1595, "Time fifty dressed colonists and set the garment triangle budget". WOR-1598, "Capes and wide hats from a Lua script".
