# 2026-12-22 - Garments drawn on slots: body, arms, hands, legs, and feet

## Summary

A garment can now be drawn flat, as an SVG a slot, and is wrapped round the posed body it is worn on. This is WOR-1592, "Draw garments on the body, arm, hand, leg, and foot slots", the first of the three slices in [Garments drawn on slots](../../technical/rendering/garment-slots.md). No shipped garment uses it yet: the six shipped outfits build the same meshes as before, vertex for vertex.

## Details

### Files

- `figure/GarmentSlots`: the slots, their templates, and which bones are under each.
- `figure/GarmentCut`: loads a garment's drawings and cuts each on its slot's grid, once for every detail level. What is wrong with a drawing is an asset problem at load.
- `figure/FigureCloth`: puts a cut drawing on a posed body and keeps what faces the viewer; also says which cells and which rows of skin other cloth hides.
- `figure/FigureLoft`: dresses a figure by part (a bone on a side), where it was by bone, so a garment can have one sleeve.
- `figure/FigureMesh`: paints the cloth with the rest of the figure and carries it across joints.

`wrapCloth` knows nothing of bones. It is given a function from a corner of the drawing to a point in space, so the skirts and the hats of the next two slices can use it as it is.

### What the design had wrong

The design was changed where a picture showed it wrong, each time by the smallest thing that put it right. The largest were at the bends:

- A corner's facing was taken across the line between two rows. At the inside of an elbow the next row is folded over, so the row above it was cut short and skin showed. It is now taken inside each row, and the straight line between a row's two corners decides which side is seen.
- The piece of cloth painted again at a joint has to reach as far as anything the part wears, or a jacket's hem leaves a line across the thighs.
- A rounded bone end under cloth that is open further along, such as a shin in a boot, stuck out of it. It goes when cloth runs all the way round at that end.
- Two columns to a side were too few at 4 and 8 pixels a metre. The chest was four-sided, and bare skin showed at the waist. Four are used there now.

### Triangles

The most walking, over the headings and the walk's phases, on the base body:

| Pixels a metre | 4 | 8 | 24 | 48 | 96 |
|---|---|---|---|---|---|
| Drawn shirt and tuxedo jacket, with the shipped Trousers and Shoes | 328 | 430 | 1,983 | 7,225 | 8,626 |
| The same shirt and jacket, with drawn trousers, gloves, and boots | 531 | 758 | 2,605 | 8,477 | 8,931 |
| Drawn striped shirt with one sleeve, with the shipped Trousers and Shoes | 399 | 452 | 2,004 | 7,336 | 8,976 |

## Related Documentation

- [Garments drawn on slots](../../technical/rendering/garment-slots.md)
- [Skeleton figures](../../technical/rendering/skeleton-figures.md), section 5.5

## Next Steps

The hanging slice (the `legs` slot: skirts, tails, and coats) and the head slice, then the shipped garments are drawn again. The cost of a drawn outfit has not been timed.
