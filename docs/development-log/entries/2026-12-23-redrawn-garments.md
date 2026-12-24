# 2026-12-23 - The shipped garments, redrawn

## Summary

The Underclothes, Trousers, Shirt, Padded Jacket, Long Coat, Shoes, Boots, Helmet, and the Breastplate's chest are flat drawings on slots now, front and back, in place of measurements. This is the first half of WOR-1597, "Redraw the shipped garments on slots and delete the measured way". The Backpack, the shoulder plates, and the arm and shin plates are still measured, so the measured code stays for now.

## Details

### The drawings

Each garment keeps its name, slots, colours, and character.

- Shirt: a collar, a button line, a chest pocket, and cuffs, with a yoke and pleat behind.
- Trousers: a belt with a buckle, a fly, front pockets, and back pockets.
- Padded Jacket: rows of quilting round the body and the sleeves, a flap over the front, a high collar, and ribbed hem and cuffs.
- Long Coat: notched lapels, a belt, buttons, pocket flaps, a skirt that opens below the thigh, and a vent behind.
- Underclothes: hems and a drawstring. Shoes: laces and soles. Boots: a darker cuff, bands, and soles.
- Helmet: a wide face opening with an edge and a nose bar, and a ridge over the top.
- Breastplate: a neck edge, a line down the middle, and bands at the waist.

What is under about 4 cm has a `data-lod` of 48 or more, so the default zoom doesn't draw it.

### What the engine needed

Three small changes, each because a shipped garment showed it:

- Outlines painted together are joined where they meet, and corners that miss 0.6 of a square pixel between them are dropped. The Coat outfit went from 3,319 triangles at the default zoom to about 2,700.
- A measured plate goes over the drawn cloth of what is worn under it, and over its own garment's drawing. A coat's body is lit down to its hem with the skirt, where it had a band of shade above the hips.
- Over a seated lap the hem of a skirt draws in to three quarters of its width. It was as wide at the knees as at the hips, a flat board with square corners.

### Triangles

The most over standing, walking, sitting, and sleeping, at four moments and eight headings, on the base body:

| Pixels a metre | 4 | 8 | 24 | 48 | 96 |
|---|---|---|---|---|---|
| Settler, before | 138 | 148 | 1,755 | 8,522 | 11,378 |
| Settler | 274 | 466 | 1,897 | 7,158 | 8,208 |
| Coat, before | 156 | 166 | 1,863 | 8,141 | 10,698 |
| Coat | 430 | 648 | 2,672 | 9,232 | 10,214 |
| Jacket, before | 150 | 160 | 1,897 | 9,560 | 12,664 |
| Jacket | 338 | 526 | 2,021 | 8,305 | 9,160 |
| Guard, before | 182 | 192 | 1,875 | 7,719 | 10,269 |
| Guard | 384 | 639 | 2,395 | 9,661 | 10,700 |
| Traveller, before | 163 | 173 | 1,875 | 9,209 | 12,283 |
| Traveller | 307 | 498 | 2,128 | 8,040 | 9,007 |

The target was about 1,540 at 24 for a dressed figure. The body with nothing on takes about 1,570 on average, so drawings can't reach it. The two farthest levels cost two to four times what they did.

### Tests

The tests that need a measured coat or helmet have one of their own, in `figure/MeasuredGarments.test.h`. The step down to a coarser level for a figure too fine for one mesh is tested in `FigureDrawing.test.cpp` alone; `FigureMesh.test.cpp` had a second copy, and drawn clothes no longer come near that size.

## Related Documentation

- [Garments drawn on slots](../../technical/rendering/garment-slots.md)
- [Garment data](../../public/data/garments.md)
- [Drawing garments](../../design/game-systems/colonists/clothing/garment-art.md)

## Next Steps

The second half of WOR-1597: delete the measured way, once the pack and the plates have a drawn or scripted form. WOR-1595, "Time fifty dressed colonists and set the garment triangle budget". Nothing here has been timed.
